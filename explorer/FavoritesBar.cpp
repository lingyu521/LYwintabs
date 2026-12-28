#include "ExplorerExtension.h"
#include "InstallScope.h"
#include "ExplorerInstallInfo.h"
#include "ExplorerLanguage.h"
#include "ExplorerMenu.h"
#include "ExplorerPerformance.h"
#include "ExplorerIcons.h"
#include "ExplorerPreferences.h"
#include "ExplorerViewport.h"
#include "AddressBookmarkButton.h"
#include "BookmarkManager.h"
#include "Favorites.h"
#include "FolderTabs.h"
#include "Resource.h"
#include "RuntimeLog.h"
#include "WindowsTheme.h"

#include <commctrl.h>
#include <ole2.h>
#include <gdiplus.h>
#include <exdisp.h>
#include <roapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlguid.h>
#include <uiribbon.h>
#include <uiribbonkeydef.h>
#include <uxtheme.h>
#include <wrl/client.h>
#include <windowsx.h>
#include <winrt/Windows.UI.ViewManagement.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cwchar>
#include <cstdlib>
#include <memory>
#include <new>
#include <optional>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t AttachingProperty[] = L"LYwintabs.FavoritesBar.Attaching";
constexpr wchar_t StartupKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t StartupValue[] = L"LYwintabs";
constexpr wchar_t LauncherName[] = L"LYwintabs.Launcher.exe";
constexpr UINT_PTR RefreshTimer = 1;
constexpr UINT OpenHiddenSettings = WM_APP + 0x470;
constexpr UINT RefreshViewLayout = WM_APP + 0x471;
constexpr WORD AddCommand = 1;
constexpr WORD MoreCommand = 2;
constexpr WORD SettingsCommand = 3;
constexpr WORD TransferCommand = 4;
constexpr WORD FirstFavorite = 100;
constexpr int SettingsInset = 31;
constexpr int BookmarkIconSize = 16;
constexpr int BookmarkInset = 10;
constexpr int BookmarkIconGap = 6;
constexpr int BookmarkChevronSpace = 16;
constexpr UINT LayoutFlags = SWP_NOACTIVATE | SWP_NOZORDER;
enum FavoriteAction : UINT { Open = 1, Edit, Remove, OpenInTab };

// Windows 10 replaces the entire file-view window when navigating. One hook per
// Explorer UI thread lets each attached bar subclass its new view before it is shown.
thread_local HHOOK viewCreationHook = nullptr;
thread_local unsigned viewCreationUsers = 0;

struct ExplorerSettings {
    DWORD appearance;
    bool startup;
    bool canSetStartup;
    bool useTabs;
    const Favorites* store;
    bool offerBookmarkAdd;
    bool syncWindowsDark;
    UiLanguage language;
    bool bookmarksChanged = false;
    bool inExplorer = false;
};

std::wstring StartupCommand(HMODULE dll)
{
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(dll, path, ARRAYSIZE(path));
    if (!length || length >= ARRAYSIZE(path)) return {};
    std::wstring launcher(path, length);
    const auto separators = launcher.find_last_of(L"\\/");
    if (separators == std::wstring::npos) return {};
    launcher.replace(separators + 1, std::wstring::npos, LauncherName);
    const DWORD attributes = GetFileAttributesW(launcher.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) return {};
    return L"\"" + launcher + L"\"";
}

LSTATUS ReadStartupCommand(wchar_t (&value)[MAX_PATH + 3])
{
    DWORD bytes = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, StartupKey, StartupValue, RRF_RT_REG_SZ, nullptr, value, &bytes);
}

bool SaveStartupSetting(const std::wstring& command, bool enabled)
{
    wchar_t existing[MAX_PATH + 3]{};
    const LSTATUS read = ReadStartupCommand(existing);
    if (read == ERROR_SUCCESS && lstrcmpiW(command.c_str(), existing) != 0) return false;
    if (read != ERROR_FILE_NOT_FOUND && read != ERROR_SUCCESS) return false;
    if (!enabled) return read == ERROR_FILE_NOT_FOUND ||
        RegDeleteKeyValueW(HKEY_CURRENT_USER, StartupKey, StartupValue) == ERROR_SUCCESS;
    return RegSetKeyValueW(HKEY_CURRENT_USER, StartupKey, StartupValue, REG_SZ, command.c_str(),
        static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool RequestTransferWindow(const std::wstring& path, bool activate)
{
    const UINT message = activate ? RegisterWindowMessageW(ActivateTransferMessage) : 0;
    if (activate && !message) return false;
    struct Request {
        const std::wstring& path;
        UINT message;
        std::wstring image;
        bool posted = false;
    } request{path, message, std::wstring(32768, L'\0')};

    EnumWindows([](HWND window, LPARAM context) -> BOOL {
        if (!GetPropW(window, TransferPanelProperty)) return TRUE;
        auto& target = *reinterpret_cast<Request*>(context);
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        const std::unique_ptr<void, decltype(&CloseHandle)> process(
            OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid), CloseHandle);
        DWORD length = static_cast<DWORD>(target.image.size());
        if (!process || !QueryFullProcessImageNameW(process.get(), 0, target.image.data(), &length) ||
            CompareStringOrdinal(target.path.c_str(), -1, target.image.c_str(), -1, TRUE) != CSTR_EQUAL) return TRUE;

        if (target.message) AllowSetForegroundWindow(pid);
        target.posted = !target.message || PostMessageW(window, target.message, 0, 0) != FALSE;
        return !target.posted;
    }, reinterpret_cast<LPARAM>(&request));
    return request.posted;
}

// One request per loaded build, not per window. AttachFavoritesBar pins this
// image before Start. The worker owns no HWND, bar pointer or apartment object.
enum class TransferWork { Idle, Probing, Starting };
std::atomic<TransferWork> transferWork{TransferWork::Idle};

bool TransferRegistrationMatches(HKEY scope, const std::wstring& image, bool background)
{
    return !ExplorerInstallPending(scope) && SameInstallPath(image, RegisteredExplorerPlugin(scope)) &&
        (!background || !lstrcmpiW(ReadInstallString(scope, ExplorerCommandKey, L"ExplorerCommandHandler").c_str(),
            ExplorerClassId));
}

bool LaunchTransfer(HKEY scope, bool background)
{
    HMODULE dll = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(ExplorerClassId), &dll)) return false;
    const auto image = ModuleImagePath(dll);
    if (!TransferRegistrationMatches(scope, image, background)) return true; // Retired or paused.
    const auto helper = CodeBeside(image, TransferRelativePath);
    if (helper.empty()) return false;
    if (RequestTransferWindow(helper, !background)) return true;

    // Serialize background creates through transferWork. Recheck both scopes
    // after the potentially slow process scan, while handoff treats us as busy.
    static ULONGLONG nextBackgroundStart = 0;
    std::wstring command;
    if (background) {
        if (GetTickCount64() < nextBackgroundStart) return true;
        command = L"\"" + helper + L"\" --background";
        transferWork = TransferWork::Starting;
    }
    if (!TransferRegistrationMatches(scope, image, background)) return true;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(helper.c_str(), command.empty() ? nullptr : command.data(), nullptr, nullptr,
            FALSE, 0, nullptr, nullptr, &startup, &process)) return false;
    if (background) nextBackgroundStart = GetTickCount64() + 1000;
    else AllowSetForegroundWindow(process.dwProcessId);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

void CALLBACK ProbeTransfer(PTP_CALLBACK_INSTANCE, void* context) noexcept
{
    try {
        LaunchTransfer(static_cast<HKEY>(context), true);
    } catch (...) {
        // A best-effort startup must not propagate exceptions into Explorer.
    }
    transferWork = TransferWork::Idle;
}

void QueueTransferProbe(HKEY scope) noexcept
{
    auto idle = TransferWork::Idle;
    if (!transferWork.compare_exchange_strong(idle, TransferWork::Probing)) return;
    if (!TrySubmitThreadpoolCallback(ProbeTransfer, scope, nullptr)) transferWork = TransferWork::Idle;
}

UINT AppearanceChangedMessage()
{
    static const UINT message = RegisterWindowMessageW(L"LYwintabs.Explorer.AppearanceChanged");
    return message;
}

UINT BookmarksChangedMessage()
{
    static const UINT message = RegisterWindowMessageW(L"LYwintabs.Explorer.BookmarksChanged");
    return message;
}

bool ClassIs(HWND window, const wchar_t* expected)
{
    wchar_t name[64]{};
    return GetClassNameW(window, name, ARRAYSIZE(name)) && !lstrcmpW(name, expected);
}

void BroadcastToOtherBars(HWND source, UINT message)
{
    if (!message) return;
    struct Notification { HWND source; UINT message; } notification{source, message};
    EnumWindows([](HWND root, LPARAM context) -> BOOL {
        const auto& notice = *reinterpret_cast<const Notification*>(context);
        if (root != notice.source && ClassIs(root, L"CabinetWClass")) {
            if (const auto bar = static_cast<HWND>(GetPropW(root, BarProperty))) {
                PostMessageW(bar, notice.message, 0, 0);
            }
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&notification));
}

RECT RectIn(HWND window, HWND parent)
{
    RECT rect{};
    GetWindowRect(window, &rect);
    MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&rect), 2);
    return rect;
}

bool MoveTo(HWND window, const RECT& rect, HWND insertAfter = nullptr, UINT flags = LayoutFlags)
{
    return SetWindowPos(window, insertAfter, rect.left, rect.top, rect.right - rect.left,
        rect.bottom - rect.top, flags) != FALSE;
}

bool ExplorerProcess()
{
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (!length || length == ARRAYSIZE(path)) return false;
    const std::wstring_view image(path, length);
    const auto name = image.substr(image.find_last_of(L"\\/") + 1);
    return CompareStringOrdinal(name.data(), static_cast<int>(name.size()), L"explorer.exe", -1, TRUE) == CSTR_EQUAL;
}

HWND ActiveView(HWND root)
{
    if (IsIconic(root)) return nullptr;
    HWND result = nullptr;
    EnumChildWindows(root, [](HWND child, LPARAM output) -> BOOL {
        if (!IsWindowVisible(child) || GetWindowThreadProcessId(child, nullptr) != GetCurrentThreadId() ||
            !ClassIs(child, L"SHELLDLL_DefView")) return TRUE;
        *reinterpret_cast<HWND*>(output) = child;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&result));
    return result;
}

struct ExplorerView {
    ComPtr<IWebBrowser2> automation;
    ComPtr<IShellBrowser> browser;
    ComPtr<IShellView> shellView;
};

bool QueryRibbon(IServiceProvider* services, IUIFramework** framework)
{
    return services && SUCCEEDED(services->QueryService(__uuidof(IUIFramework), __uuidof(IUIFramework),
        reinterpret_cast<void**>(framework))) && *framework;
}

ComPtr<IPropertyStore> RibbonProperties(const ExplorerView& explorer)
{
    for (IUnknown* candidate : {static_cast<IUnknown*>(explorer.browser.Get()),
            static_cast<IUnknown*>(explorer.automation.Get()), static_cast<IUnknown*>(explorer.shellView.Get())}) {
        if (!candidate) continue;
        ComPtr<IServiceProvider> services;
        ComPtr<IUIFramework> framework;
        candidate->QueryInterface(IID_PPV_ARGS(services.GetAddressOf()));
        if (!QueryRibbon(services.Get(), framework.ReleaseAndGetAddressOf())) {
            ComPtr<IServiceProvider> topLevel;
            if (services) services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(topLevel.GetAddressOf()));
            if (QueryRibbon(topLevel.Get(), framework.ReleaseAndGetAddressOf())) {
                services = std::move(topLevel);
            } else {
                ComPtr<IObjectWithSite> site;
                if (FAILED(candidate->QueryInterface(IID_PPV_ARGS(site.GetAddressOf()))) ||
                    FAILED(site->GetSite(IID_PPV_ARGS(services.ReleaseAndGetAddressOf()))) ||
                    !QueryRibbon(services.Get(), framework.ReleaseAndGetAddressOf())) continue;
            }
        }
        ComPtr<IUIRibbon> ribbon;
        ComPtr<IPropertyStore> properties;
        if (SUCCEEDED(framework->GetView(0, IID_PPV_ARGS(ribbon.GetAddressOf()))) &&
            SUCCEEDED(ribbon.As(&properties))) return properties;
    }
    return {};
}

bool ReadQuickAccessDock(IPropertyStore& ribbon, ULONG& dock)
{
    PROPVARIANT current{};
    const HRESULT read = ribbon.GetValue(UI_PKEY_QuickAccessToolbarDock, &current);
    const bool valid = SUCCEEDED(read) && current.vt == VT_UI4 &&
        (current.ulVal == UI_CONTROLDOCK_TOP || current.ulVal == UI_CONTROLDOCK_BOTTOM);
    if (valid) dock = current.ulVal;
    PropVariantClear(&current);
    return valid;
}

bool WriteQuickAccessDock(IPropertyStore& ribbon, ULONG dock)
{
    PROPVARIANT docking{};
    docking.vt = VT_UI4;
    docking.ulVal = dock;
    return SUCCEEDED(ribbon.SetValue(UI_PKEY_QuickAccessToolbarDock, docking)) && SUCCEEDED(ribbon.Commit());
}

class QuickAccessDock {
public:
    bool Apply(ComPtr<IPropertyStore> ribbon, bool showRow)
    {
        if (ribbon_) ribbon = ribbon_;
        if (!ribbon) return false;
        ULONG current = 0;
        if (!ReadQuickAccessDock(*ribbon.Get(), current)) return false;
        const ULONG desired = showRow ? UI_CONTROLDOCK_BOTTOM : UI_CONTROLDOCK_TOP;
        if (ribbon_ && applied_ != current) ribbon_.Reset();
        if (current == desired) return true;
        if (!ribbon_) original_ = current;
        ribbon_ = std::move(ribbon);
        applied_ = desired;
        return WriteQuickAccessDock(*ribbon_.Get(), desired);
    }

    bool Restore()
    {
        if (!ribbon_) return true;
        ULONG current = 0;
        if (!ReadQuickAccessDock(*ribbon_.Get(), current)) return false;
        // The native toolbar can be repositioned independently while the plugin is open.
        if (current == applied_ && current != original_ && !WriteQuickAccessDock(*ribbon_.Get(), original_)) return false;
        ribbon_.Reset();
        return true;
    }

private:
    ComPtr<IPropertyStore> ribbon_;
    ULONG original_ = 0;
    ULONG applied_ = 0;
};

ExplorerView FindExplorerView(HWND root, HWND view)
{
    ComPtr<IShellWindows> windows;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER,
            IID_PPV_ARGS(windows.GetAddressOf()))) || !windows) return {};
    long count = 0;
    if (FAILED(windows->get_Count(&count))) return {};
    for (long index = 0; index < count; ++index) {
        VARIANT item{};
        item.vt = VT_I4;
        item.lVal = index;
        ComPtr<IDispatch> dispatch;
        ExplorerView candidate;
        if (FAILED(windows->Item(item, dispatch.GetAddressOf())) || !dispatch ||
            FAILED(dispatch.As(&candidate.automation))) continue;
        SHANDLE_PTR browserWindow = 0;
        if (FAILED(candidate.automation->get_HWND(&browserWindow)) ||
            GetAncestor(reinterpret_cast<HWND>(browserWindow), GA_ROOT) != root) continue;
        ComPtr<IServiceProvider> provider;
        if (FAILED(dispatch.As(&provider)) ||
            FAILED(provider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(candidate.browser.GetAddressOf()))) || !candidate.browser ||
            FAILED(candidate.browser->QueryActiveShellView(candidate.shellView.GetAddressOf())) || !candidate.shellView) continue;
        HWND candidateWindow = nullptr;
        if (SUCCEEDED(candidate.shellView->GetWindow(&candidateWindow)) && candidateWindow == view) return candidate;
    }
    return {};
}

HRESULT ReadCurrentFavorite(IShellView& view, Favorite& item)
{
    FolderId folder;
    HRESULT hr = ReadCurrentFolder(view, folder);
    if (FAILED(hr)) return hr;

    PWSTR path = nullptr;
    hr = SHGetNameFromIDList(folder.get(), SIGDN_FILESYSPATH, &path);
    const std::unique_ptr<wchar_t, ShellMemory> pathText(path);
    if (FAILED(hr)) return hr;
    if (!pathText) return E_FAIL;
    item.path = pathText.get();

    PWSTR name = nullptr;
    hr = SHGetNameFromIDList(folder.get(), SIGDN_NORMALDISPLAY, &name);
    const std::unique_ptr<wchar_t, ShellMemory> nameText(name);
    item.name = SUCCEEDED(hr) && nameText && *nameText ? nameText.get() : item.path;
    return S_OK;
}

struct WinRtApartment {
    HRESULT hr = RoInitialize(RO_INIT_SINGLETHREADED);
    ~WinRtApartment() { if (SUCCEEDED(hr)) RoUninitialize(); }
};

bool UsesDarkAppColors()
{
    HIGHCONTRASTW contrast{sizeof(HIGHCONTRASTW)};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, contrast.cbSize, &contrast, 0) &&
        (contrast.dwFlags & HCF_HIGHCONTRASTON)) return false;
    if (const auto dark = ReadWindowsAppsDarkMode()) return *dark;
    try {
        using namespace winrt::Windows::UI::ViewManagement;
        const auto color = UISettings().GetColorValue(UIColorType::Foreground);
        return (5 * color.G + 2 * color.R + color.B) > 8 * 128;
    } catch (const winrt::hresult_error&) {
        return false;
    }
}

struct BookmarkPalette {
    COLORREF surface;
    COLORREF divider;
    COLORREF chip;
    COLORREF folderChip;
    COLORREF hover;
    COLORREF pressed;
    COLORREF text;
    COLORREF folderIcon;
    COLORREF arrow;
    bool highContrast = false;
};

BookmarkPalette BookmarkColors(bool dark, bool topBars)
{
    HIGHCONTRASTW contrast{sizeof(contrast)};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, contrast.cbSize, &contrast, 0) &&
        (contrast.dwFlags & HCF_HIGHCONTRASTON)) {
        const COLORREF window = GetSysColor(COLOR_WINDOW);
        const COLORREF text = GetSysColor(COLOR_WINDOWTEXT);
        const COLORREF highlight = GetSysColor(COLOR_HIGHLIGHT);
        return {window, text, window, window, highlight, highlight, text, text, text, true};
    }
    if (topBars) {
        if (dark) return {RGB(44, 47, 53), RGB(63, 68, 76), RGB(44, 47, 53), RGB(44, 47, 53),
            RGB(57, 63, 72), RGB(67, 74, 85), RGB(224, 228, 235), RGB(178, 197, 224), RGB(186, 193, 204)};
        return {RGB(252, 253, 255), RGB(218, 224, 232), RGB(252, 253, 255), RGB(252, 253, 255),
            RGB(232, 239, 249), RGB(219, 230, 244), RGB(41, 50, 65), RGB(68, 93, 130), RGB(93, 108, 129)};
    }
    if (dark) return {RGB(58, 58, 58), RGB(77, 77, 77), RGB(58, 58, 58), RGB(68, 68, 68),
        RGB(78, 78, 78), RGB(88, 88, 88), RGB(224, 224, 224), RGB(201, 201, 201), RGB(201, 201, 201)};
    return {RGB(255, 255, 255), RGB(229, 229, 229), RGB(255, 255, 255), RGB(241, 241, 241),
        RGB(234, 234, 234), RGB(221, 221, 221), RGB(66, 66, 66), RGB(80, 80, 80), RGB(88, 88, 88)};
}

void DrawBookmarkFolder(HDC dc, int x, int y, int size, COLORREF color)
{
    using namespace Gdiplus;
    Graphics graphics(dc);
    graphics.SetSmoothingMode(SmoothingModeAntiAlias);
    const REAL scale = static_cast<REAL>(size) / 24.0f;
    Matrix transform(scale, 0, 0, scale, static_cast<REAL>(x), static_cast<REAL>(y));
    graphics.SetTransform(&transform);

    // Lucide folder-open (assets/folder-open.svg), with the SVG arcs converted to cubic curves.
    GraphicsPath glyph;
    glyph.AddLine(6.0f, 14.0f, 7.5f, 11.1f);
    glyph.AddBezier(7.5f, 11.1f, 7.83f, 10.44f, 8.50f, 10.02f, 9.24f, 10.0f);
    glyph.AddLine(9.24f, 10.0f, 20.0f, 10.0f);
    glyph.AddBezier(20.0f, 10.0f, 20.62f, 10.0f, 21.20f, 10.28f, 21.58f, 10.77f);
    glyph.AddBezier(21.58f, 10.77f, 21.96f, 11.26f, 22.09f, 11.90f, 21.94f, 12.5f);
    glyph.AddLine(21.94f, 12.5f, 20.4f, 18.5f);
    glyph.AddBezier(20.4f, 18.5f, 20.17f, 19.39f, 19.37f, 20.01f, 18.45f, 20.0f);
    glyph.AddLine(18.45f, 20.0f, 4.0f, 20.0f);
    glyph.AddBezier(4.0f, 20.0f, 2.90f, 20.0f, 2.0f, 19.10f, 2.0f, 18.0f);
    glyph.AddLine(2.0f, 18.0f, 2.0f, 5.0f);
    glyph.AddBezier(2.0f, 5.0f, 2.0f, 3.90f, 2.90f, 3.0f, 4.0f, 3.0f);
    glyph.AddLine(4.0f, 3.0f, 7.9f, 3.0f);
    glyph.AddBezier(7.9f, 3.0f, 8.58f, 2.99f, 9.22f, 3.33f, 9.59f, 3.9f);
    glyph.AddLine(9.59f, 3.9f, 10.4f, 5.1f);
    glyph.AddBezier(10.4f, 5.1f, 10.77f, 5.66f, 11.40f, 6.0f, 12.07f, 6.0f);
    glyph.AddLine(12.07f, 6.0f, 18.0f, 6.0f);
    glyph.AddBezier(18.0f, 6.0f, 19.10f, 6.0f, 20.0f, 6.90f, 20.0f, 8.0f);
    glyph.AddLine(20.0f, 8.0f, 20.0f, 10.0f);
    Pen stroke(Color(GetRValue(color), GetGValue(color), GetBValue(color)), 2.0f);
    stroke.SetStartCap(LineCapRound);
    stroke.SetEndCap(LineCapRound);
    stroke.SetLineJoin(LineJoinRound);
    graphics.DrawPath(&stroke, &glyph);
}

std::wstring ButtonLabel(std::wstring_view name)
{
    std::wstring label;
    for (wchar_t character : name) {
        label += character;
        if (character == L'&') label += character;
    }
    return label;
}

using BookmarkChildren = std::unordered_map<std::wstring_view, std::vector<const Favorite*>>;
using BookmarkMenu = std::unique_ptr<std::remove_pointer_t<HMENU>, decltype(&DestroyMenu)>;

void AppendBookmarkMenu(HMENU menu, const BookmarkChildren& children, std::wstring_view folder,
    size_t first, std::vector<std::wstring>& targets)
{
    const auto group = children.find(folder);
    if (group != children.end()) {
        for (size_t index = first; index < group->second.size(); ++index) {
            const auto& item = *group->second[index];
            auto label = ButtonLabel(item.name);
            BookmarkMenu submenu(item.IsFolder() ? CreatePopupMenu() : nullptr, DestroyMenu);
            if (item.IsFolder()) {
                if (!submenu) continue;
                AppendBookmarkMenu(submenu.get(), children, item.id, 0, targets);
            }
            MENUITEMINFOW entry{sizeof(entry)};
            entry.fMask = MIIM_STRING | MIIM_DATA | (submenu ? MIIM_SUBMENU : MIIM_ID);
            entry.dwTypeData = label.data();
            entry.dwItemData = targets.size() + 1;
            entry.wID = static_cast<UINT>(entry.dwItemData);
            entry.hSubMenu = submenu.get();
            if (InsertMenuItemW(menu, static_cast<UINT>(GetMenuItemCount(menu)), TRUE, &entry)) {
                submenu.release();
                targets.push_back(item.id);
            }
        }
    }
    if (GetMenuItemCount(menu) == 0) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, ExplorerText(L"（空文件夹）"));
}

bool ContainsMenu(HMENU root, HMENU candidate)
{
    if (root == candidate) return true;
    const int count = GetMenuItemCount(root);
    for (int index = 0; index < count; ++index) {
        if (const HMENU child = GetSubMenu(root, index); child && ContainsMenu(child, candidate)) return true;
    }
    return false;
}

constexpr wchar_t AboutEmail[] = L"mailto:270350257@qq.com";
constexpr wchar_t AboutProtocol[] = L"https://github.com/localsend/protocol";
constexpr wchar_t AboutNoticeLink[] = L"third-party-notices";

HRESULT CALLBACK AboutNotification(HWND dialog, UINT notification, WPARAM, LPARAM detail, LONG_PTR context)
{
    if (notification != TDN_HYPERLINK_CLICKED || !detail) return S_OK;
    const std::wstring_view link(reinterpret_cast<const wchar_t*>(detail));
    const wchar_t* error = nullptr;
    if (link == AboutNoticeLink) {
        const auto& argument = *reinterpret_cast<const std::wstring*>(context);
        wchar_t editor[MAX_PATH + 16]{};
        const UINT length = GetSystemDirectoryW(editor, MAX_PATH);
        if (length && length < MAX_PATH && !argument.empty()) {
            wcscat_s(editor, L"\\notepad.exe");
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(dialog, L"open", editor, argument.c_str(), nullptr, SW_SHOWNORMAL)) > 32) {
                return S_OK;
            }
        }
        error = L"无法打开安装目录中的第三方许可声明。";
    } else if (link == AboutEmail || link == AboutProtocol) {
        const bool email = link == AboutEmail;
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(dialog, L"open", email ? AboutEmail : AboutProtocol,
                nullptr, nullptr, SW_SHOWNORMAL)) > 32) return S_OK;
        error = email ? L"无法打开默认邮件程序。" : L"无法打开 LocalSend 协议规范。";
    }
    if (error) MessageBoxW(dialog, ExplorerText(error), ExplorerText(L"关于 LYwintabs"), MB_ICONWARNING);
    return S_OK;
}

void ShowAbout(HWND owner, bool inExplorer)
{
    wchar_t title[96]{};
    swprintf_s(title, L"LYwintabs %ls", ExplorerVersion);
    const UiLanguage language = ReadUiLanguage();
    const auto description = ExplorerText(
        L"Windows 文件资源管理器插件\nWindows 10 标签与书签栏，Windows 11 横向书签栏", language);
    const bool english = language == UiLanguage::English;
    const wchar_t* author = english ? L"\n\nAuthor  Lingyu Wang (王凌宇)\nEmail  " : L"\n\n作者  王凌宇\n邮箱  ";
    const wchar_t* credits = english
        ? L"LYwintabs is released under Apache-2.0.\n"
          L"LAN file transfer uses the C# implementation from LYIsland by the same author and draws on the public LocalSend v2 protocol.\n\n"
          L"Icons  Lucide (ISC), Feather (MIT), Microsoft Fluent UI System Icons (MIT)\n"
          L"Runtimes  .NET, ASP.NET Core and .NET Windows Desktop (MIT), plus the Microsoft Visual C++ Runtime\n"
          L"Installer tool  Inno Setup (Inno Setup License)"
        : L"LYwintabs 以 Apache-2.0 发布。\n"
          L"局域网互传沿用同作者 LYIsland 的 C# 实现，参考 LocalSend v2 公开协议。\n\n"
          L"图标  Lucide（ISC）、Feather（MIT）、Microsoft Fluent UI System Icons（MIT）\n"
          L"运行库  .NET、ASP.NET Core 和 .NET Windows Desktop（MIT），以及 Microsoft Visual C++ 运行库\n"
          L"安装工具  Inno Setup（Inno Setup License）";
    TASKDIALOGCONFIG dialog{sizeof(dialog)};
    dialog.hwndParent = owner;
    dialog.dwFlags = TDF_ENABLE_HYPERLINKS | TDF_POSITION_RELATIVE_TO_WINDOW;
    HMODULE plugin = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            BarProperty, &plugin)) {
        if (const HICON appIcon = LoadIconW(plugin, MAKEINTRESOURCEW(IDI_LYWINTABS))) {
            dialog.dwFlags |= TDF_USE_HICON_MAIN;
            dialog.hMainIcon = appIcon;
        }
    }
    dialog.dwCommonButtons = TDCBF_OK_BUTTON;
    dialog.pszWindowTitle = ExplorerText(L"关于 LYwintabs", language);
    dialog.pszMainInstruction = title;
    const auto versions = ExplorerInstallInfo::Describe(ModuleImagePath(plugin),
        ExplorerInstallInfo::Read(HKEY_CURRENT_USER), ExplorerInstallInfo::Read(HKEY_LOCAL_MACHINE), inExplorer, english);
    const auto content = versions + L"\n\n" + description + author +
        L"<a href=\"" + AboutEmail + L"\">270350257@qq.com</a>";
    const auto details = std::wstring(credits) + L"\n\n<a href=\"" + AboutProtocol + L"\">" +
        ExplorerText(L"LocalSend 协议规范", language) + L"</a>\n<a href=\"" + AboutNoticeLink + L"\">" +
        ExplorerText(L"查看完整第三方许可声明", language) + L"</a>";
    std::wstring noticePath(32768, L'\0');
    const DWORD moduleLength = plugin ? GetModuleFileNameW(plugin, noticePath.data(),
        static_cast<DWORD>(noticePath.size())) : 0;
    noticePath.resize(moduleLength < noticePath.size() ? moduleLength : 0);
    const auto separator = noticePath.find_last_of(L"\\/");
    if (separator == std::wstring::npos) noticePath.clear();
    else noticePath.replace(separator + 1, std::wstring::npos, L"THIRD-PARTY-NOTICES.md");
    const DWORD attributes = noticePath.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(noticePath.c_str());
    const auto noticeArgument = attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY)
        ? L"\"" + noticePath + L"\"" : std::wstring{};
    dialog.pszContent = content.c_str();
    dialog.pszExpandedInformation = details.c_str();
    dialog.pszCollapsedControlText = ExplorerText(L"开源引用与第三方许可", language);
    dialog.pszExpandedControlText = ExplorerText(L"收起开源声明", language);
    dialog.pfCallback = AboutNotification;
    dialog.lpCallbackData = reinterpret_cast<LONG_PTR>(&noticeArgument);
    if (const HMODULE controls = GetModuleHandleW(L"comctl32.dll")) {
        // Common Controls 5 cannot load a DLL with a static TaskDialogIndirect import.
        auto entry = GetProcAddress(controls, "TaskDialogIndirect");
        if (!entry) entry = GetProcAddress(controls, MAKEINTRESOURCEA(345));
        if (entry && SUCCEEDED(std::bit_cast<decltype(&TaskDialogIndirect)>(entry)(&dialog, nullptr, nullptr, nullptr))) return;
    }
    const auto text = std::wstring(title) + L"\n\n" + versions + L"\n\n" + description + author + L"270350257@qq.com\n\n" + credits +
        L"\n\n" + AboutProtocol + L"\n" + (noticePath.empty() ? L"THIRD-PARTY-NOTICES.md" : noticePath.c_str());
    MessageBoxW(owner, text.c_str(), dialog.pszWindowTitle, MB_OK | MB_ICONINFORMATION);
}

bool OpenDiagnostics(HWND dialog)
{
    const auto module = reinterpret_cast<HMODULE>(GetWindowLongPtrW(dialog, GWLP_HINSTANCE));
    std::wstring helper(32768, L'\0');
    const DWORD length = GetModuleFileNameW(module, helper.data(), static_cast<DWORD>(helper.size()));
    if (!length || length >= helper.size()) return false;
    helper.resize(length);
    const auto separator = helper.find_last_of(L"\\/");
    if (separator == std::wstring::npos) return false;
    helper.replace(separator + 1, std::wstring::npos, TransferRelativePath);
    std::wstring command = L"\"" + helper + L"\" --diagnostics";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
        &startup, &process)) return false;
    AllowSetForegroundWindow(process.dwProcessId);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

INT_PTR CALLBACK AppearanceDialog(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        const auto& settings = *reinterpret_cast<const ExplorerSettings*>(lParam);
        LocalizeExplorerDialog(dialog, settings.language);
        const HWND language = GetDlgItem(dialog, IDC_UI_LANGUAGE);
        ComboBox_AddString(language, L"简体中文");
        ComboBox_AddString(language, L"English");
        ComboBox_SetCurSel(language, static_cast<int>(settings.language));
        const HWND theme = GetDlgItem(dialog, IDC_EXPLORER_THEME);
        ComboBox_AddString(theme, ExplorerText(L"跟随 Windows"));
        ComboBox_AddString(theme, ExplorerText(L"深色（同步 Windows）"));
        ComboBox_SetCurSel(theme, settings.syncWindowsDark ? 1 : 0);
        for (const int control : {IDC_TAB_DENSITY, IDC_FAVORITES_DENSITY}) {
            const HWND combo = GetDlgItem(dialog, control);
            ComboBox_AddString(combo, ExplorerText(L"紧凑"));
            ComboBox_AddString(combo, ExplorerText(L"加高"));
            const DWORD compact = control == IDC_TAB_DENSITY ? CompactTabs : CompactFavorites;
            ComboBox_SetCurSel(combo, (settings.appearance & compact) ? 0 : 1);
        }
        CheckDlgButton(dialog, IDC_SHOW_FOLDER_TITLE,
            (settings.appearance & HideFolderTitle) ? BST_UNCHECKED : BST_CHECKED);
        CheckDlgButton(dialog, IDC_HIDE_QUICK_ACCESS_TOOLBAR,
            settings.useTabs && !(settings.appearance & ShowQuickAccessToolbar) ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dialog, IDC_SHOW_BOOKMARKS_BAR,
            (settings.appearance & HideBookmarks) ? BST_UNCHECKED : BST_CHECKED);
        CheckDlgButton(dialog, IDC_START_WITH_WINDOWS, settings.startup ? BST_CHECKED : BST_UNCHECKED);
        EnableWindow(GetDlgItem(dialog, IDC_TAB_DENSITY), settings.useTabs);
        EnableWindow(GetDlgItem(dialog, IDC_SHOW_FOLDER_TITLE), settings.useTabs);
        EnableWindow(GetDlgItem(dialog, IDC_HIDE_QUICK_ACCESS_TOOLBAR), settings.useTabs);
        EnableWindow(GetDlgItem(dialog, IDC_START_WITH_WINDOWS), settings.canSetStartup);
        if (!settings.inExplorer) ShowWindow(GetDlgItem(dialog, IDC_PAUSE_WINDOW), SW_HIDE);
        if (!settings.offerBookmarkAdd) ShowWindow(GetDlgItem(dialog, IDC_ADD_BOOKMARK_FROM_SETTINGS), SW_HIDE);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    auto& settings = *reinterpret_cast<ExplorerSettings*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (LOWORD(wParam) == IDCANCEL) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    if (LOWORD(wParam) == IDC_ADD_BOOKMARK_FROM_SETTINGS && settings.offerBookmarkAdd) {
        EndDialog(dialog, IDC_ADD_BOOKMARK_FROM_SETTINGS);
        return TRUE;
    }
    if (LOWORD(wParam) == IDC_OPEN_BOOKMARK_MANAGER) {
        const auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(dialog, GWLP_HINSTANCE));
        settings.bookmarksChanged |= ShowBookmarkManager(dialog, instance, *settings.store);
        return TRUE;
    }
    if (LOWORD(wParam) == IDC_PAUSE_WINDOW && settings.inExplorer) {
        const auto question = ExplorerText(L"仅在当前窗口暂时停用 LYwintabs？\n\n将移除插件栏，保留当前文件夹。其他窗口、书签和互传不受影响。Windows 10 的插件标签和关闭记录会清空。\n\n重新打开窗口，或右键点击文件区空白处，选择「LYwintabs 收藏栏」即可恢复。");
        if (MessageBoxW(dialog, question, L"LYwintabs", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES)
            EndDialog(dialog, IDC_PAUSE_WINDOW);
        return TRUE;
    }
    if (LOWORD(wParam) == IDC_ABOUT) {
        try { ShowAbout(dialog, settings.inExplorer); } catch (...) { MessageBeep(MB_ICONWARNING); }
        return TRUE;
    }
    if (LOWORD(wParam) == IDC_EXPORT_DIAGNOSTICS) {
        try { if (OpenDiagnostics(dialog)) return TRUE; } catch (...) {}
        MessageBoxW(dialog, ExplorerText(L"无法打开诊断日志窗口。"), L"LYwintabs", MB_OK | MB_ICONWARNING);
        return TRUE;
    }
    if (LOWORD(wParam) != IDOK) return FALSE;
    const int language = ComboBox_GetCurSel(GetDlgItem(dialog, IDC_UI_LANGUAGE));
    if (language == 0 || language == 1) settings.language = static_cast<UiLanguage>(language);
    const int theme = ComboBox_GetCurSel(GetDlgItem(dialog, IDC_EXPLORER_THEME));
    if (theme != CB_ERR) settings.syncWindowsDark = theme == 1;
    settings.appearance &= ~(CompactFavorites | HideBookmarks);
    if (ComboBox_GetCurSel(GetDlgItem(dialog, IDC_FAVORITES_DENSITY)) == 0) settings.appearance |= CompactFavorites;
    if (IsDlgButtonChecked(dialog, IDC_SHOW_BOOKMARKS_BAR) != BST_CHECKED) settings.appearance |= HideBookmarks;
    if (settings.useTabs) {
        settings.appearance &= ~(CompactTabs | HideFolderTitle | ShowQuickAccessToolbar);
        if (ComboBox_GetCurSel(GetDlgItem(dialog, IDC_TAB_DENSITY)) == 0) settings.appearance |= CompactTabs;
        if (IsDlgButtonChecked(dialog, IDC_SHOW_FOLDER_TITLE) != BST_CHECKED) settings.appearance |= HideFolderTitle;
        if (IsDlgButtonChecked(dialog, IDC_HIDE_QUICK_ACCESS_TOOLBAR) != BST_CHECKED) settings.appearance |= ShowQuickAccessToolbar;
    }
    settings.startup = IsDlgButtonChecked(dialog, IDC_START_WITH_WINDOWS) == BST_CHECKED;
    EndDialog(dialog, IDOK);
    return TRUE;
}

struct SettingsChanges {
    INT_PTR action;
    DWORD appearance;
    bool colorsChanged;
    bool bookmarksChanged;
    bool languageChanged = false;
};

SettingsChanges ShowSettingsDialog(HMODULE dll, HWND owner, const Favorites& store, DWORD appearance,
    bool useTabs, bool offerBookmarkAdd)
{
    const auto command = StartupCommand(dll);
    const bool shared = SameInstallPath(ModuleImagePath(dll), RegisteredExplorerPlugin(HKEY_LOCAL_MACHINE));
    wchar_t previousCommand[MAX_PATH + 3]{};
    const LSTATUS read = ReadStartupCommand(previousCommand);
    const bool startup = shared ? SharedStartupEnabled() :
        !command.empty() && read == ERROR_SUCCESS && lstrcmpiW(command.c_str(), previousCommand) == 0;
    const bool syncWindowsDark = HasWindowsThemeRestorePoint();
    const UiLanguage language = ReadUiLanguage();
    ExplorerSettings selected{appearance, startup, shared || (!command.empty() && (startup || read == ERROR_FILE_NOT_FOUND)),
        useTabs, &store, offerBookmarkAdd, syncWindowsDark, language, false, owner != nullptr};
    const auto result = DialogBoxParamW(dll, MAKEINTRESOURCEW(IDD_EXPLORER_SETTINGS), owner, AppearanceDialog,
        reinterpret_cast<LPARAM>(&selected));
    SettingsChanges changes{result, appearance, false, selected.bookmarksChanged};
    if (result != IDOK) return changes;

    if (selected.language != language) {
        changes.languageChanged = SaveUiLanguage(selected.language);
        if (!changes.languageChanged)
            MessageBoxW(owner, ExplorerText(L"无法保存界面语言。"), L"LYwintabs", MB_ICONWARNING);
    }
    if (selected.syncWindowsDark != syncWindowsDark) {
        const auto error = SetWindowsDarkMode(selected.syncWindowsDark);
        changes.colorsChanged = true;
        if (error != ERROR_SUCCESS) {
            const auto message = std::wstring(ExplorerText(L"无法更新 Windows 配色。错误代码 ")) + std::to_wstring(error) + L"。";
            MessageBoxW(owner, message.c_str(), L"LYwintabs", MB_ICONWARNING);
        }
    }
    if (selected.canSetStartup && selected.startup != startup &&
        !(shared ? SaveSharedStartup(selected.startup) : SaveStartupSetting(command, selected.startup))) {
        MessageBoxW(owner, ExplorerText(L"无法保存开机启动设置。"), L"LYwintabs", MB_ICONWARNING);
    }
    if (selected.appearance != appearance) {
        if (RegSetKeyValueW(HKEY_CURRENT_USER, AppearanceKey, AppearanceValue, REG_DWORD,
                &selected.appearance, sizeof(selected.appearance)) == ERROR_SUCCESS)
            changes.appearance = selected.appearance;
        else
            MessageBoxW(owner, ExplorerText(L"无法保存设置。"), L"LYwintabs", MB_ICONWARNING);
    }
    if (changes.colorsChanged || changes.appearance != appearance || changes.languageChanged)
        BroadcastToOtherBars(owner, AppearanceChangedMessage());
    return changes;
}

class FavoritesBar {
public:
    FavoritesBar(HWND root, bool useTabs) noexcept : root_(root), useTabs_(useTabs) {}
    ~FavoritesBar()
    {
        if (barFont_) DeleteObject(barFont_);
        if (bookmarkGraphics_) Gdiplus::GdiplusShutdown(bookmarkGraphics_);
    }

    ULONG AddRef() noexcept { return ++references_; }
    ULONG Release() noexcept
    {
        const ULONG remaining = --references_;
        if (!remaining) delete this;
        return remaining;
    }

    HRESULT Start(HMODULE dll)
    {
        const auto image = ModuleImagePath(dll);
        if (SameInstallPath(image, RegisteredExplorerPlugin(HKEY_LOCAL_MACHINE))) sharedPlugin_ = image;
        const HRESULT hr = store_.Initialize();
        if (FAILED(hr)) return hr;
        {
            const WinRtApartment apartment;
            if (FAILED(apartment.hr)) return apartment.hr;
            dark_ = UsesDarkAppColors();
            // A damaged or temporarily locked bookmark file must not disable the tab host.
            LoadBookmarks(items_);
        }
        const Gdiplus::GdiplusStartupInput graphics;
        if (Gdiplus::GdiplusStartup(&bookmarkGraphics_, &graphics, nullptr) != Gdiplus::Ok) bookmarkGraphics_ = 0;
        bar_ = CreateWindowExW(0, L"Static", L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
            0, 0, 0, 0, root_, nullptr, nullptr, nullptr);
        if (!bar_) return E_FAIL;
        if (!SetWindowSubclass(bar_, BarProc, 1, reinterpret_cast<DWORD_PTR>(this))) {
            DestroyWindow(std::exchange(bar_, nullptr));
            return E_FAIL;
        }
        AddRef(); // The bar window owns a reference until WM_NCDESTROY.
        if (!SetPropW(root_, BarProperty, bar_) || !SetTimer(bar_, RefreshTimer, 125, nullptr)) return E_FAIL;
        if (!SetWindowSubclass(root_, FrameProc, 1, reinterpret_cast<DWORD_PTR>(this))) return E_FAIL;
        if (useTabs_ && !CreateTabStrip()) return E_FAIL;
        ApplyAppearance(ReadAppearance());
        settings_ = CreateButton(SettingsCommand, ExplorerText(L"设置"));
        addBookmark_ = CreateButton(AddCommand, ExplorerText(L"添加书签"));
        transfer_ = CreateButton(TransferCommand, ExplorerText(L"局域网互传"));
        more_ = CreateButton(MoreCommand, useTabs_ ? L"»" : ExplorerText(L"更多…"));
        if (!settings_ || !addBookmark_ || !more_ || !transfer_) return E_FAIL;
        tooltip_ = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP,
            0, 0, 0, 0, bar_, nullptr, nullptr, nullptr);
        UpdateUtilityLabels(TTM_ADDTOOLW);
        Refresh(true);
        // Win11 retains the settings message target even with no rows to reserve.
        const bool hiddenHost = !useTabs_ && (appearance_ & HideBookmarks) && view_;
        if (!bar_ || !(topBandsHeight_ || viewSlot_.applied || hiddenHost)) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
        WatchViewCreation();
        QueueTransferProbe(InstallScope());
        return S_OK;
    }

    void Close() { if (bar_) DestroyWindow(bar_); }

private:
    bool Detach()
    {
        GUITHREADINFO gui{sizeof(gui)};
        constexpr DWORD busy = GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE | GUI_INMOVESIZE;
        if (detaching_ || transferWork == TransferWork::Starting || !IsWindowEnabled(root_) ||
            (GetGUIThreadInfo(GetCurrentThreadId(), &gui) && (gui.flags & busy))) return false;
        detaching_ = true;
        if (quickAccess_.Restore() && SetNativeCaptionHidden(false) && RestoreTopBands() && DestroyWindow(bar_)) return true;
        detaching_ = false;
        return false;
    }

    bool PauseHere()
    {
        if (!bar_ || GetPropW(root_, BarProperty) != bar_ || !SetPropW(root_, SuppressedProperty, root_))
            return false;
        if (Detach()) return true;
        RemovePropW(root_, SuppressedProperty);
        return false;
    }

    bool CreateTabStrip()
    {
        tabHost_ = CreateWindowExW(0, L"Static", L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
            0, 0, 0, 0, bar_, nullptr, nullptr, nullptr);
        if (!tabHost_ || !SetWindowSubclass(tabHost_, TabsProc, 1, reinterpret_cast<DWORD_PTR>(this)) ||
            !tabs_.Initialize(tabHost_, root_, dark_)) return false;
        tabSettings_ = CreateWindowExW(0, L"Button", ExplorerText(L"设置"), WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, tabHost_, nullptr, nullptr, nullptr);
        return tabSettings_ != nullptr;
    }

    static LRESULT CALLBACK FrameProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
        UINT_PTR, DWORD_PTR context)
    {
        if (message == WM_CONTEXTMENU) return ExplorerMenu::ForwardNativeContextMenu(window, wParam, lParam);
        const ComPtr<FavoritesBar> bar(reinterpret_cast<FavoritesBar*>(context));
        if (message == WM_NCDESTROY) RemoveWindowSubclass(window, FrameProc, 1);
        const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
        if (message == WM_SETTEXT) bar->nextTabObservation_ = 0;
        if (message == WM_SETTEXT && bar->watchedFolder_) {
            bar->nextTransferFolderCheck_ = std::min(bar->nextTransferFolderCheck_, GetTickCount64() + 375);
        }
        if (message == WM_THEMECHANGED || message == WM_SETTINGCHANGE || message == WM_SYSCOLORCHANGE ||
            message == WM_DWMCOLORIZATIONCOLORCHANGED) {
            bar->RefreshWindowsColors();
        }
        if ((message == WM_DPICHANGED || message == WM_DISPLAYCHANGE || message == WM_SETTINGCHANGE ||
                (bar->useTabs_ && (message == WM_WINDOWPOSCHANGED || message == WM_SHOWWINDOW))) &&
            !bar->detaching_) {
            bar->QueueLayout();
        }
        return result;
    }

    void ApplyAppearance(DWORD appearance)
    {
        if ((appearance_ ^ appearance) & ShowQuickAccessToolbar) {
            quickAccessAttempts_ = 0;
            nextQuickAccessAttempt_ = 0;
        }
        appearance_ = appearance;
        tabs_.SetLayoutOptions((appearance_ & HideBookmarks) ? SettingsInset : 0, TabTopPadding());
        tabsHeight_ = 0;
        buttonsDirty_ = true;
    }

    void UpdateUtilityLabels(UINT tooltipMessage)
    {
        const UiLanguage language = ReadUiLanguage();
        const std::pair<HWND, const wchar_t*> commands[] = {
            {transfer_, L"局域网互传"}, {settings_, L"设置"}, {addBookmark_, L"添加书签"}, {tabSettings_, L"设置"},
        };
        for (const auto& [button, key] : commands) {
            if (!button) continue;
            const auto label = ExplorerText(key, language);
            SetWindowTextW(button, label);
            if (!tooltip_) continue;
            TOOLINFOW tool{sizeof(tool)};
            tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
            tool.hwnd = GetParent(button);
            tool.uId = reinterpret_cast<UINT_PTR>(button);
            tool.lpszText = const_cast<wchar_t*>(label);
            SendMessageW(tooltip_, tooltipMessage, 0, reinterpret_cast<LPARAM>(&tool));
        }
    }

    void ApplyLanguage()
    {
        UpdateUtilityLabels(TTM_UPDATETIPTEXTW);
        if (more_ && !useTabs_) SetWindowTextW(more_, ExplorerText(L"更多…"));
        addressStar_.UpdateLanguage();
        buttonsDirty_ = true;
    }

    int TabTopPadding() const { return (appearance_ & CompactTabs) ? 3 : 5; }

    bool SetNativeCaptionHidden(bool hidden)
    {
        if (captionHidden_ == hidden) return true;
        constexpr DWORD flags = WTNCA_NODRAWCAPTION | WTNCA_NODRAWICON;
        if (!IsWindow(root_) || FAILED(SetWindowThemeNonClientAttributes(root_, flags, hidden ? flags : 0))) return false;
        captionHidden_ = hidden;
        RedrawWindow(root_, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_NOCHILDREN);
        return true;
    }

    void OpenSettings()
    {
        HMODULE dll = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                BarProperty, &dll)) return;
        const auto changes = ShowSettingsDialog(dll, root_, store_, appearance_, useTabs_, !addressStar_.IsVisible());
        if (changes.bookmarksChanged) BookmarksEdited();
        if (!bar_) return;
        if (changes.action == IDC_PAUSE_WINDOW) {
            if (!PauseHere())
                MessageBoxW(root_, ExplorerText(L"当前窗口正忙，请稍后重试。"), L"LYwintabs", MB_OK | MB_ICONWARNING);
            return;
        }
        if (changes.action == IDC_ADD_BOOKMARK_FROM_SETTINGS) AddCurrentFavorite();
        if (changes.colorsChanged) RefreshWindowsColors();
        if (changes.languageChanged) ApplyLanguage();
        if (changes.appearance != appearance_) ApplyAppearance(changes.appearance);
        if (changes.languageChanged || buttonsDirty_) Refresh();
    }

    void PaintSettings(const DRAWITEMSTRUCT& item) const
    {
        RECT bounds = item.rcItem;
        const bool pressed = (item.itemState & ODS_SELECTED) != 0;
        const auto brush = reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        const auto palette = tabs_.Colors();
        SetDCBrushColor(item.hDC, pressed ? palette.pressed : palette.surface);
        FillRect(item.hDC, &bounds, brush);
        const COLORREF color = pressed && palette.highContrast ? GetSysColor(COLOR_HIGHLIGHTTEXT) : palette.text;
        if (!bookmarkGraphics_ || !DrawExplorerIcon(item.hDC, bounds, Scale(18), ExplorerIcon::Settings, color)) {
            const auto previousFont = SelectObject(item.hDC, BarFont());
            SetBkMode(item.hDC, TRANSPARENT);
            SetTextColor(item.hDC, color);
            DrawTextW(item.hDC, ExplorerText(L"设置"), -1, &bounds, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (previousFont) SelectObject(item.hDC, previousFont);
        }
        if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
            InflateRect(&bounds, -Scale(1), -Scale(1));
            DrawFocusRect(item.hDC, &bounds);
        }
    }

    void PaintSurface(HWND window, bool bookmarkBar = false) const
    {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(window, &paint);
        const auto palette = BookmarkColors(dark_, useTabs_);
        const auto brush = reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        const COLORREF surface = bookmarkBar ? palette.surface : tabs_.Colors().surface;
        SetDCBrushColor(dc, surface);
        FillRect(dc, &paint.rcPaint, brush);
        if (!bookmarkBar) tabs_.DrawActiveTabCorners(dc);
        if (bookmarkBar && !(appearance_ & HideBookmarks)) {
            RECT divider{};
            GetClientRect(window, &divider);
            const int inset = Scale((appearance_ & CompactFavorites) ? 6 : 10);
            if (bookmarkDividerX_ > 0 && divider.bottom - buttonsTop_ > 2 * inset) {
                const RECT separator{bookmarkDividerX_, buttonsTop_ + inset,
                    bookmarkDividerX_ + Scale(1), divider.bottom - inset};
                SetDCBrushColor(dc, palette.highContrast ? palette.text :
                    dark_ ? RGB(78, 84, 96) : RGB(187, 197, 210));
                FillRect(dc, &separator, brush);
            }
            divider.top = divider.bottom - Scale(1);
            SetDCBrushColor(dc, palette.divider);
            FillRect(dc, &divider, brush);
        }
        EndPaint(window, &paint);
    }

    static LRESULT CALLBACK TabsProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
        UINT_PTR, DWORD_PTR context)
    {
        const ComPtr<FavoritesBar> bar(reinterpret_cast<FavoritesBar*>(context));
        if (message == WM_NCDESTROY) {
            if (bar->tabHost_ == window) {
                bar->tabHost_ = nullptr;
                bar->tabSettings_ = nullptr;
            }
            RemoveWindowSubclass(window, TabsProc, 1);
        }
        try {
            if (message == WM_ERASEBKGND) return 1;
            if (message == WM_PAINT) {
                bar->PaintSurface(window);
                return 0;
            }
            if (message == WM_DRAWITEM && lParam) {
                const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
                if (item.hwndItem == bar->tabSettings_) {
                    bar->PaintSettings(item);
                    return TRUE;
                }
                if (bar->tabs_.Draw(item)) return TRUE;
            }
            if (message == WM_COMMAND && HIWORD(wParam) == BN_CLICKED && lParam) {
                const HWND control = reinterpret_cast<HWND>(lParam);
                if (control == bar->tabSettings_) {
                    bar->OpenSettings();
                    return 0;
                }
                if (bar->tabs_.Command(control)) return 0;
            }
            if (message == WM_CONTEXTMENU && bar->tabs_.ContextMenu(reinterpret_cast<HWND>(wParam), lParam)) return 0;
            if (message == WM_NOTIFY && lParam && bar->tabs_.Notify(*reinterpret_cast<NMHDR*>(lParam))) return 0;
        } catch (...) {
            return 0;
        }
        return DefSubclassProc(window, message, wParam, lParam);
    }

    static LRESULT CALLBACK BarProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
        UINT_PTR, DWORD_PTR context)
    {
        const ComPtr<FavoritesBar> bar(reinterpret_cast<FavoritesBar*>(context));
        if (message == WM_NCDESTROY) {
            bar->detaching_ = true;
            KillTimer(window, RefreshTimer);
            bar->StopWatchingViewCreation();
            bar->FinishBookmarkDrag(false);
            if (GetPropW(bar->root_, BarProperty) == window) RemovePropW(bar->root_, BarProperty);
            RemoveWindowSubclass(bar->root_, FrameProc, 1);
            bar->SetNativeCaptionHidden(false);
            bar->addressStar_.Close();
            bar->quickAccess_.Restore();
            bar->bar_ = nullptr;
            bar->RestoreTopBands();
            bar->DetachView();
            bar->DetachPendingView();
            RemoveWindowSubclass(window, BarProc, 1);
            const auto result = DefSubclassProc(window, message, wParam, lParam);
            bar->Release();
            return result;
        }
        try {
            static const UINT detach = RegisterWindowMessageW(DetachMessageName);
            if (detach && message == detach && !wParam && !lParam) return bar->Detach();
            if (message == WM_ERASEBKGND) return 1;
            if (message == WM_PAINT) {
                bar->PaintSurface(window, true);
                return 0;
            }
            if (message == WM_DRAWITEM && lParam) {
                const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
                if (item.CtlType == ODT_BUTTON) {
                    bar->PaintButton(item);
                    return TRUE;
                }
            }
            if ((message == WM_TIMER && wParam == RefreshTimer) || message == RefreshViewLayout) {
                if (message == RefreshViewLayout) bar->layoutQueued_ = false;
                // Refresh may return before Observe when Explorer replaces its view.
                if (bar->useTabs_) bar->tabs_.ExpireNavigation();
                if (bar->DeferMenuRefresh()) return 0;
                if (!bar->sharedPlugin_.empty() && GetTickCount64() >= bar->nextRegistrationCheck_) {
                    bar->nextRegistrationCheck_ = GetTickCount64() + 1000;
                    if (ExplorerInstallPending(HKEY_LOCAL_MACHINE) ||
                        !SameInstallPath(bar->sharedPlugin_, RegisteredExplorerPlugin(HKEY_LOCAL_MACHINE))) {
                        bar->Detach();
                        return 0;
                    }
                }
                if (message == WM_TIMER && !bar->refreshing_ && bar->nextBookmarkRetry_ &&
                    GetTickCount64() >= bar->nextBookmarkRetry_) {
                    // Queue only once, even if a hidden bar cannot lay out yet.
                    bar->nextBookmarkRetry_ = 0;
                    bar->ReloadBookmarks();
                }
                const auto started = GetTickCount64();
                bar->Refresh();
                bar->refreshTiming_.Report("bar_refresh_ms", started);
                return 0;
            }
            if (message == WM_DPICHANGED_AFTERPARENT) bar->QueueLayout();
            if (message == WM_SYSCOLORCHANGE) {
                InvalidateRect(window, nullptr, FALSE);
                InvalidateRect(bar->transfer_, nullptr, FALSE);
                for (const HWND button : bar->buttons_) InvalidateRect(button, nullptr, FALSE);
            }
            if (message >= 0xc000 && message == AppearanceChangedMessage()) {
                bar->ApplyAppearance(ReadAppearance());
                bar->ApplyLanguage();
                bar->RefreshWindowsColors();
                bar->Refresh();
                return 0;
            }
            if (message >= 0xc000 && message == BookmarksChangedMessage()) {
                bar->ReloadBookmarks();
                return 0;
            }
            if (message == OpenHiddenSettings && !bar->useTabs_ && (bar->appearance_ & HideBookmarks)) {
                bar->OpenSettings();
                return 1;
            }
            if (message == WM_COMMAND && HIWORD(wParam) == BN_CLICKED) {
                bar->OnCommand(LOWORD(wParam), reinterpret_cast<HWND>(lParam));
                return 0;
            }
            if (message == WM_NCHITTEST && bar->OnBookmarkStrip({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)})) {
                return HTCLIENT;
            }
            if (message == WM_RBUTTONUP) {
                POINT pointer{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ClientToScreen(window, &pointer);
                if (bar->OnBookmarkStrip(pointer)) {
                    bar->ShowBookmarkBarMenu(pointer);
                    return 0;
                }
            }
            if (message == WM_MENURBUTTONUP && bar->BookmarkPopupRightClick(
                    reinterpret_cast<HMENU>(lParam), static_cast<UINT>(wParam))) return 0;
            if (message == WM_CONTEXTMENU) {
                const HWND source = reinterpret_cast<HWND>(wParam);
                if (bar->OnContextMenu(source, lParam)) return 0;
            }
        } catch (...) {
            // A Shell extension must never propagate C++ exceptions into Explorer.
            return 0;
        }
        return DefSubclassProc(window, message, wParam, lParam);
    }

    using ViewSlot = ExplorerViewport::ViewSlot;

    static LRESULT CALLBACK ViewCreationProc(int code, WPARAM wParam, LPARAM lParam)
    {
        if (code == HC_ACTION && lParam) {
            const auto& message = *reinterpret_cast<const CWPSTRUCT*>(lParam);
            const bool contextInput = message.message == WM_CONTEXTMENU || message.message == WM_RBUTTONUP;
            const bool showing = message.message == WM_WINDOWPOSCHANGING && message.lParam &&
                (reinterpret_cast<const WINDOWPOS*>(message.lParam)->flags & SWP_SHOWWINDOW);
            if (contextInput || ((message.message == WM_CREATE || showing) && ClassIs(message.hwnd, L"SHELLDLL_DefView"))) {
                const HWND root = GetAncestor(message.hwnd, GA_ROOT);
                const HWND bar = static_cast<HWND>(GetPropW(root, BarProperty));
                DWORD_PTR context = 0;
                if (bar && GetWindowSubclass(bar, BarProc, 1, &context)) {
                    const ComPtr<FavoritesBar> owner(reinterpret_cast<FavoritesBar*>(context));
                    if (contextInput) owner->ObserveFileViewContext(message);
                    else if (!showing || !owner->useTabs_) {
                        owner->WatchNewView(message.hwnd);
                        if (message.message == WM_CREATE && owner->pendingView_ == message.hwnd)
                            owner->firstPaint_.Begin(message.hwnd, GetTickCount64());
                    }
                }
            }
        }
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }

    void WatchViewCreation()
    {
        if (!viewCreationHook)
            viewCreationHook = SetWindowsHookExW(WH_CALLWNDPROC, ViewCreationProc, nullptr, GetCurrentThreadId());
        if (viewCreationHook) {
            ++viewCreationUsers;
            watchingViewCreation_ = true;
        }
    }

    void ObserveFileViewContext(const CWPSTRUCT& message) noexcept
    {
        if (detaching_) return;
        const HWND source = message.message == WM_CONTEXTMENU ? reinterpret_cast<HWND>(message.wParam) : nullptr;
        for (const HWND view : {view_, pendingView_}) {
            if (view && (message.hwnd == view || IsChild(view, message.hwnd) ||
                         (source && (source == view || IsChild(view, source))))) {
                fileViewContext_.Observe(message.message, GetTickCount64());
                return;
            }
        }
    }

    bool DeferMenuRefresh() const noexcept
    {
        return activeBookmarkPopup_ || fileViewContext_.DefersRefresh(GetTickCount64()) || ExplorerMenu::Active();
    }

    void StopWatchingViewCreation()
    {
        if (std::exchange(watchingViewCreation_, false) && --viewCreationUsers == 0)
            UnhookWindowsHookEx(std::exchange(viewCreationHook, nullptr));
    }

    static LRESULT CALLBACK ViewProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
        UINT_PTR, DWORD_PTR context)
    {
        if (message == WM_CONTEXTMENU) return ExplorerMenu::ForwardNativeContextMenu(window, wParam, lParam);
        if (message == WM_PAINT) {
            auto* owner = reinterpret_cast<FavoritesBar*>(context);
            if (owner->firstPaint_.Pending(window)) {
                const auto elapsed = owner->firstPaint_.Painted(window, GetTickCount64(), IsWindowVisible(window) != FALSE);
                if (elapsed) ExplorerMenu::QueueTrace("view_first_paint_ms", elapsed);
            }
        }
        if (message != WM_NCDESTROY && message != WM_WINDOWPOSCHANGING && message != WM_WINDOWPOSCHANGED)
            return DefSubclassProc(window, message, wParam, lParam);
        const ComPtr<FavoritesBar> bar(reinterpret_cast<FavoritesBar*>(context));
        if (message == WM_NCDESTROY) {
            bar->firstPaint_.Cancel(window);
            if (bar->view_ == window) {
                bar->view_ = nullptr;
                bar->lastTransferView_ = nullptr;
                bar->watchedShellView_.Reset();
                bar->viewSlot_ = {};
                bar->tabs_.SetBrowser(nullptr);
            }
            if (bar->pendingView_ == window) {
                bar->pendingView_ = nullptr;
                bar->pendingSlot_ = {};
            }
            RemoveWindowSubclass(window, ViewProc, 1);
        }
        const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
        if (!bar->detaching_ && !bar->movingView_) {
            if (message == WM_WINDOWPOSCHANGING && lParam)
                bar->ReserveBeforePlacement(window, *reinterpret_cast<WINDOWPOS*>(lParam));
            if (message == WM_WINDOWPOSCHANGED && lParam) {
                const auto flags = reinterpret_cast<const WINDOWPOS*>(lParam)->flags;
                if (flags & SWP_HIDEWINDOW) bar->firstPaint_.Cancel(window);
                if ((flags & (SWP_SHOWWINDOW | SWP_HIDEWINDOW)) ||
                    (flags & (SWP_NOMOVE | SWP_NOSIZE)) != (SWP_NOMOVE | SWP_NOSIZE)) {
                    if (!bar->useTabs_ && !(flags & SWP_HIDEWINDOW))
                        bar->KeepFileViewBelowBar(window);
                    bar->QueueLayout();
                }
            }
        }
        return result;
    }

    void WatchNewView(HWND window)
    {
        nextViewScan_ = 0;
        if (!bar_ || detaching_ || !reservedHeight_ || window == view_ || window == pendingView_ ||
            !ClassIs(window, L"SHELLDLL_DefView") || GetAncestor(window, GA_ROOT) != root_ ||
            GetWindowThreadProcessId(window, nullptr) != GetCurrentThreadId()) return;
        DetachPendingView();
        if (SetWindowSubclass(window, ViewProc, 1, reinterpret_cast<DWORD_PTR>(this))) pendingView_ = window;
    }

    void QueueLayout()
    {
        if (bar_ && !layoutQueued_) layoutQueued_ = PostMessageW(bar_, RefreshViewLayout, 0, 0) != FALSE;
    }

    LONG VisibleViewBottom(HWND parent, const RECT& view) const
    {
        LONG bottom = view.bottom;
        // Explorer can clip the view at an ancestor's client edge or a native status bar.
        for (HWND container = parent; container; container = GetAncestor(container, GA_PARENT)) {
            RECT client{};
            if (GetClientRect(container, &client)) {
                MapWindowPoints(container, parent, reinterpret_cast<POINT*>(&client), 2);
                bottom = std::min(bottom, client.bottom);
            }
            for (HWND status = nullptr; (status = FindWindowExW(container, status, STATUSCLASSNAMEW, nullptr));) {
                if (IsWindowVisible(status))
                    bottom = ExplorerViewport::LimitAtStatusBar(view, RectIn(status, parent), bottom);
            }
            if (container == root_) break;
        }
        return bottom;
    }

    bool PositionFileView(HWND window, const RECT& bounds)
    {
        movingView_ = true;
        const bool moved = MoveTo(window, bounds, nullptr, LayoutFlags | SWP_NOSENDCHANGING);
        movingView_ = false;
        return moved;
    }

    void KeepFileViewBelowBar(HWND window)
    {
        if (!reservedHeight_ || !bar_ || window != view_ || !IsWindowVisible(window) || !IsWindowVisible(bar_)) return;
        const HWND parent = GetParent(window);
        const RECT current = RectIn(window, parent);
        const RECT bookmarks = RectIn(bar_, parent);
        const RECT native = ExplorerViewport::NativeBounds(current, viewSlot_);
        const LONG bottom = VisibleViewBottom(parent, native);
        if (!CanReserve(native, reservedHeight_, bottom)) return;

        // A native placement using SWP_NOSENDCHANGING bypasses the pre-placement callback.
        RECT reserved = ExplorerViewport::ReservedBounds(native, reservedHeight_, bottom);
        if (reserved.left < bookmarks.right && reserved.right > bookmarks.left)
            reserved.top = std::max<LONG>(reserved.top, bookmarks.bottom);
        if (reserved.bottom <= reserved.top || EqualRect(&reserved, &current)) return;
        if (PositionFileView(window, reserved) && window == view_) viewSlot_ = {native, reserved, true};
    }

    void ReserveBeforePlacement(HWND window, WINDOWPOS& position)
    {
        if (!reservedHeight_ || (position.flags & SWP_HIDEWINDOW)) return;
        auto* slot = window == view_ ? &viewSlot_ : (window == pendingView_ ? &pendingSlot_ : nullptr);
        if (!slot) return;
        const bool moves = !(position.flags & SWP_NOMOVE);
        const bool sizes = !(position.flags & SWP_NOSIZE);
        if (!moves && !sizes && slot->applied) return;

        const HWND parent = GetParent(window);
        const RECT current = RectIn(window, parent);
        RECT native = ExplorerViewport::ProposedBounds(current, position, *slot);
        const LONG bottom = VisibleViewBottom(parent, native);
        // Do not cache a bottom-edge overrun from adding a new height to the inset origin.
        if (!moves && sizes && slot->applied && native.bottom > slot->native.bottom && native.bottom > bottom)
            native.bottom = std::max(bottom, slot->native.bottom);
        if (!CanReserve(native, reservedHeight_, bottom)) return;

        const RECT reserved = ExplorerViewport::ReservedBounds(native, reservedHeight_, bottom);
        ExplorerViewport::ApplyBounds(current, reserved, position);
        *slot = {native, reserved, true};
    }

    void DetachView()
    {
        watchedShellView_.Reset();
        const HWND view = std::exchange(view_, nullptr);
        if (!view) return;
        firstPaint_.Cancel(view);
        tabs_.SetBrowser(nullptr);
        RemoveWindowSubclass(view, ViewProc, 1);
        RestoreViewSize(view, viewSlot_);
    }

    void DetachPendingView()
    {
        const HWND view = std::exchange(pendingView_, nullptr);
        if (!view) return;
        firstPaint_.Cancel(view);
        RemoveWindowSubclass(view, ViewProc, 1);
        RestoreViewSize(view, pendingSlot_);
    }

    static void RestoreViewSize(HWND view, ViewSlot& slot)
    {
        const auto previous = std::exchange(slot, {});
        if (!previous.applied) return;
        const RECT current = RectIn(view, GetParent(view));
        if (EqualRect(&current, &previous.reserved)) MoveTo(view, previous.native);
    }

    int Scale(int dip) const { return MulDiv(dip, dpi_, 96); }

    void RefreshShell()
    {
        const HWND view = view_;
        const auto now = GetTickCount64();
        const bool ribbon = useTabs_ && quickAccessAttempts_ < QuickAccessMaxAttempts && now >= nextQuickAccessAttempt_;
        const bool needBrowser = useTabs_ && !tabs_.HasBrowser();
        const bool sample = now >= nextTransferFolderCheck_;
        // A single ShellWindows walk serves tabs, ribbon and same-HWND navigation.
        // Do not keep enumerating at layout frequency when Shell is unavailable.
        if (now >= nextShellLookup_ && (needBrowser || ribbon || (sample && !watchedShellView_))) {
            if (ribbon) {
                ++quickAccessAttempts_;
                nextQuickAccessAttempt_ = now + 600;
            }
            const auto explorer = FindExplorerView(root_, view);
            if (view != view_ || !bar_ || detaching_) return;
            if (!explorer.shellView) {
                nextShellLookup_ = GetTickCount64() + shellRetryDelay_;
                shellRetryDelay_ = std::min<DWORD>(shellRetryDelay_ * 2, 4000);
            } else {
                shellRetryDelay_ = 500;
                watchedShellView_ = explorer.shellView;
                if (needBrowser) tabs_.SetBrowser(explorer.browser.Get());
                if (ribbon && quickAccess_.Apply(RibbonProperties(explorer), (appearance_ & ShowQuickAccessToolbar) != 0))
                    quickAccessAttempts_ = QuickAccessMaxAttempts;
            }
        }
        if (view != view_ || !bar_ || detaching_) return;
        // Track pending navigation at full speed. Stable tab views can reuse
        // their identity between title changes and a slower fallback sample.
        if (useTabs_ && tabs_.HasBrowser() &&
                (now >= nextTabObservation_ || tabs_.NeedsImmediateObservation())) {
            nextTabObservation_ = now + 500;
            tabs_.Observe();
        }
        if (!sample || !watchedShellView_ || view != view_ || !bar_ || detaching_) return;

        // View replacement already requested a probe. A slower PIDL comparison
        // covers navigation inside a reused view, including identical captions.
        const auto shell = watchedShellView_;
        FolderId current;
        const HRESULT read = ReadCurrentFolder(*shell.Get(), current);
        if (view != view_ || !bar_ || detaching_) return;
        nextTransferFolderCheck_ = GetTickCount64() + 3000;
        if (FAILED(read)) {
            watchedShellView_.Reset();
            return;
        }
        const bool changed = watchedFolder_ && !SameFolderIdentity(current.get(), watchedFolder_.get());
        if (view != view_ || !bar_ || detaching_ || shell.Get() != watchedShellView_.Get()) return;
        if (changed) QueueTransferProbe(InstallScope());
        watchedFolder_ = std::move(current);
    }

    struct NativeBand {
        HWND window = nullptr;
        LONG placedTop = 0;
        int inset = 0;
        LONG placedBottom = 0;
    };

    static LRESULT CALLBACK NativeBandProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
        UINT_PTR index, DWORD_PTR context)
    {
        if (message != WM_NCDESTROY && message != WM_WINDOWPOSCHANGING && message != WM_WINDOWPOSCHANGED)
            return DefSubclassProc(window, message, wParam, lParam);
        const ComPtr<FavoritesBar> bar(reinterpret_cast<FavoritesBar*>(context));
        auto& band = bar->topBands_[index];
        if (message == WM_NCDESTROY) {
            band = {};
            RemoveWindowSubclass(window, NativeBandProc, index);
            bar->QueueLayout();
        }
        const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
        if (!bar->topBandsHeight_ || bar->movingTopBands_ || bar->detaching_ || band.window != window) return result;
        if (message == WM_WINDOWPOSCHANGING && lParam) {
            auto& position = *reinterpret_cast<WINDOWPOS*>(lParam);
            if (!(position.flags & SWP_HIDEWINDOW)) {
                const bool moves = !(position.flags & SWP_NOMOVE);
                const bool sizes = !(position.flags & SWP_NOSIZE);
                if (moves) {
                    if (index == 0 && position.y != band.placedTop) bar->nativeRibbonTop_ = position.y;
                    if (const auto top = bar->NativeBandTop(index)) {
                        position.y = *top + bar->topBandsHeight_;
                        band.placedTop = position.y;
                        band.inset = bar->topBandsHeight_;
                    }
                }
                if (index == 2 && (moves || sizes)) {
                    const RECT current = RectIn(window, bar->root_);
                    const LONG left = moves ? position.x : current.left;
                    const LONG top = moves ? position.y : current.top;
                    const LONG width = sizes ? position.cx : current.right - current.left;
                    RECT client{};
                    if (GetClientRect(bar->root_, &client)) {
                        const RECT body{left, top, left + width, client.bottom + bar->nativeBodyBottomGap_};
                        band.placedBottom = std::max(top, bar->VisibleViewBottom(bar->root_, body));
                        ExplorerViewport::ApplyBounds(current, {left, top, left + width, band.placedBottom}, position);
                    }
                }
            }
        }
        if (message == WM_WINDOWPOSCHANGED) bar->QueueLayout();
        return result;
    }

    std::optional<LONG> NativeBandTop(size_t index) const
    {
        LONG top = nativeRibbonTop_;
        for (size_t previous = 0; previous < index; ++previous) {
            if (!topBands_[previous].window) return std::nullopt;
            const RECT rect = RectIn(topBands_[previous].window, root_);
            top += rect.bottom - rect.top;
        }
        return top;
    }

    bool FindTopBands()
    {
        HWND ribbon = nullptr;
        while ((ribbon = FindWindowExW(root_, ribbon, L"UIRibbonCommandBarDock", nullptr))) {
            const RECT rect = RectIn(ribbon, root_);
            // Explorer also creates collapsed docks along the other sides of the window.
            if ((GetWindowLongPtrW(ribbon, GWL_STYLE) & WS_VISIBLE) && !IsRectEmpty(&rect)) break;
        }
        HWND address = nullptr;
        while ((address = FindWindowExW(root_, address, L"WorkerW", nullptr)) &&
            (!(GetWindowLongPtrW(address, GWL_STYLE) & WS_VISIBLE) ||
                !FindWindowExW(address, nullptr, L"ReBarWindow32", nullptr))) {}
        const HWND body = FindWindowExW(root_, nullptr, L"ShellTabWindowClass", nullptr);
        const std::array windows{ribbon, address, body};
        if (windows[0] && windows[1] && windows[2] && windows[0] == topBands_[0].window &&
            windows[1] == topBands_[1].window && windows[2] == topBands_[2].window) return true;
        if (!RestoreTopBands() || !ribbon || !address || !body) return false;

        const RECT ribbonRect = RectIn(ribbon, root_);
        const RECT addressRect = RectIn(address, root_);
        const RECT bodyRect = RectIn(body, root_);
        // At fractional DPI adjacent native child rectangles can round differently.
        const int rounding = std::max(1, Scale(1));
        if (IsRectEmpty(&ribbonRect) || IsRectEmpty(&addressRect) || IsRectEmpty(&bodyRect) ||
            std::abs(ribbonRect.bottom - addressRect.top) > rounding ||
            std::abs(addressRect.bottom - bodyRect.top) > rounding) return false;
        RECT client{};
        if (!GetClientRect(root_, &client)) return false;
        nativeRibbonTop_ = ribbonRect.top;
        nativeBodyBottomGap_ = bodyRect.bottom - client.bottom;
        for (size_t index = 0; index < windows.size(); ++index) {
            if (!SetWindowSubclass(windows[index], NativeBandProc, index, reinterpret_cast<DWORD_PTR>(this))) {
                RestoreTopBands();
                return false;
            }
            topBands_[index].window = windows[index];
        }
        return true;
    }

    bool PositionTopBands(int height, int tabsHeight, RECT& bounds)
    {
        if (!FindTopBands()) return false;
        RECT client{};
        if (!GetClientRect(root_, &client)) return false;
        const RECT ribbon = RectIn(topBands_[0].window, root_);
        bounds = {ribbon.left, nativeRibbonTop_, ribbon.right, nativeRibbonTop_ + height};
        const auto bodyTop = NativeBandTop(2);
        if (!bodyTop) return false;
        RECT body = RectIn(topBands_[2].window, root_);
        body.top = *bodyTop;
        body.bottom = client.bottom + nativeBodyBottomGap_;
        const LONG bodyBottom = VisibleViewBottom(root_, body);
        if (bounds.right - bounds.left < Scale(160) || bodyBottom - *bodyTop < height + Scale(52) ||
            !LayoutTabStrip(bounds.right - bounds.left, tabsHeight)) return false;

        LONG top = bounds.bottom;
        std::array<RECT, 3> desired{};
        for (size_t index = 0; index < topBands_.size(); ++index) {
            const RECT current = RectIn(topBands_[index].window, root_);
            const LONG bottom = index == 2 ? bodyBottom : top + current.bottom - current.top;
            desired[index] = {current.left, top, current.right, bottom};
            top = bottom;
        }
        movingTopBands_ = true;
        // Open space from the bottom upward before showing the new bars.
        for (size_t count = topBands_.size(); count > 0; --count) {
            const size_t index = count - 1;
            auto& band = topBands_[index];
            const RECT current = RectIn(band.window, root_);
            if (!EqualRect(&current, &desired[index]) &&
                !MoveTo(band.window, desired[index], nullptr, LayoutFlags | SWP_NOSENDCHANGING)) {
                movingTopBands_ = false;
                return false;
            }
            band.placedTop = desired[index].top;
            band.inset = height;
            band.placedBottom = desired[index].bottom;
        }
        movingTopBands_ = false;
        topBandsHeight_ = height;
        return true;
    }

    bool RestoreTopBands()
    {
        movingTopBands_ = true;
        bool restored = true;
        for (size_t index = 0; index < topBands_.size(); ++index) {
            auto& band = topBands_[index];
            if (!band.window) continue;
            RECT rect = RectIn(band.window, root_);
            if (band.inset && rect.top == band.placedTop) {
                rect.top -= band.inset;
                if (index != 2) rect.bottom -= band.inset;
                else if (rect.bottom == band.placedBottom) {
                    RECT client{};
                    if (GetClientRect(root_, &client))
                        rect.bottom = std::max(rect.top, client.bottom + nativeBodyBottomGap_);
                }
                restored = MoveTo(band.window, rect, nullptr, LayoutFlags | SWP_NOSENDCHANGING) && restored;
            }
            RemoveWindowSubclass(band.window, NativeBandProc, index);
            band = {};
        }
        movingTopBands_ = false;
        topBandsHeight_ = 0;
        return restored;
    }

    void Refresh(bool initial = false)
    {
        if (detaching_ || refreshing_ || (!initial && DeferMenuRefresh())) return;
        refreshing_ = true;
        struct ResetRefreshing {
            bool& flag;
            ~ResetRefreshing() { flag = false; }
        } resetRefreshing{refreshing_};
        if (GetAncestor(root_, GA_ROOT) != root_) {
            Close();
            return;
        }
        // During normal layout the subclass already tracks the visible view.
        // Still rescan periodically if Shell bypasses the creation/show hook.
        const auto tick = GetTickCount64();
        HWND active = view_;
        if (!view_ || pendingView_ || tick >= nextViewScan_ || !IsWindowVisible(view_) ||
            IsIconic(root_) || GetAncestor(view_, GA_ROOT) != root_) {
            active = ActiveView(root_);
            nextViewScan_ = tick + 1000;
        }
        if (active != view_) {
            DetachView();
            if (active && SetWindowSubclass(active, ViewProc, 1, reinterpret_cast<DWORD_PTR>(this))) {
                view_ = active;
                nextShellLookup_ = 0;
                nextTabObservation_ = 0;
                shellRetryDelay_ = 500;
                nextTransferFolderCheck_ = tick + 500;
                if (active != lastTransferView_) {
                    lastTransferView_ = active;
                    watchedFolder_.reset();
                    if (!initial) QueueTransferProbe(InstallScope());
                }
                if (active == pendingView_) {
                    pendingView_ = nullptr;
                    viewSlot_ = std::exchange(pendingSlot_, {});
                }
            }
        }
        if (!view_ || !bar_) {
            if ((pendingView_ || topBandsHeight_) && bar_ && !IsIconic(root_)) return;
            if (!useTabs_ && bar_ && reservedHeight_ && !IsIconic(root_)) {
                const auto now = GetTickCount64();
                if (!viewMissingSince_) viewMissingSince_ = now;
                if (now - viewMissingSince_ < 300) return;
            }
            FinishBookmarkDrag(false);
            addressStar_.Close();
            if (bar_ && IsWindowVisible(bar_)) ShowWindow(bar_, SW_HIDE);
            SetNativeCaptionHidden(false);
            return;
        }
        viewMissingSince_ = 0;

        const UINT dpi = GetDpiForWindow(root_);
        if (dpi && dpi != dpi_) {
            dpi_ = dpi;
            buttonsDirty_ = true;
        }
        UpdateBarFont();
        const int favoritesHeight = (appearance_ & HideBookmarks) ? 0 :
            ((appearance_ & CompactFavorites) ? 26 : 42);
        int inlineTabsHeight = useTabs_ ? Scale((appearance_ & CompactTabs) ? 27 : 37) : 0;
        int height = inlineTabsHeight + Scale(favoritesHeight);
        RECT bounds{};
        if (!bar_ || !view_) return;
        if (useTabs_) SetNativeCaptionHidden((appearance_ & HideFolderTitle) != 0);
        const bool topBands = useTabs_ && PositionTopBands(height, inlineTabsHeight, bounds);
        if (topBands) {
            reservedHeight_ = 0;
            RestoreViewSize(view_, viewSlot_);
            DetachPendingView();
        } else {
            if (useTabs_) RestoreTopBands();
            const RECT view = RectIn(view_, GetParent(view_));
            if (inlineTabsHeight && !LayoutTabStrip(view.right - view.left, inlineTabsHeight)) {
                height -= inlineTabsHeight;
                inlineTabsHeight = 0;
                if (tabHost_) ShowWindow(tabHost_, SW_HIDE);
            }
            if (!ReserveViewSlot(height, bounds)) return;
        }
        addressStar_.Refresh(root_, bar_, AddCommand, dark_, bookmarkGraphics_ != 0);
        const int width = bounds.right - bounds.left;
        const RECT old = RectIn(bar_, root_);
        // Native tab activation can raise a new child even with identical bounds.
        if (!height) {
            if (IsWindowVisible(bar_)) ShowWindow(bar_, SW_HIDE);
        } else if (!IsWindowVisible(bar_) || !EqualRect(&old, &bounds)) {
            MoveTo(bar_, bounds, HWND_TOP, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        } else if (useTabs_ ? GetTopWindow(root_) != bar_ : HasCoveringSibling(old)) {
            SetWindowPos(bar_, HWND_TOP, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
        }
        if (buttonsDirty_ || width != buttonsWidth_ || inlineTabsHeight != buttonsTop_) {
            // A notification sent from a child window during layout must survive this pass.
            buttonsDirty_ = false;
            if (favoritesHeight) {
                LayoutButtons(width, inlineTabsHeight, height);
            } else {
                FinishBookmarkDrag(false);
                ShowWindow(more_, SW_HIDE);
                ShowWindow(transfer_, SW_HIDE);
                ShowWindow(settings_, SW_HIDE);
                ShowWindow(addBookmark_, SW_HIDE);
                bookmarkDividerX_ = 0;
                for (const HWND button : buttons_) ShowWindow(button, SW_HIDE);
            }
            buttonsWidth_ = width;
            buttonsTop_ = inlineTabsHeight;
            InvalidateRect(bar_, nullptr, FALSE);
        }
        if (bar_ && view_ && !detaching_) RefreshShell();
    }

    bool LayoutTabStrip(int width, int height)
    {
        if (!tabHost_ || width <= 0 || height <= 0) return false;
        const RECT bounds{0, 0, width, height};
        const RECT current = RectIn(tabHost_, bar_);
        if (!(GetWindowLongPtrW(tabHost_, GWL_STYLE) & WS_VISIBLE) || !EqualRect(&current, &bounds)) {
            if (!MoveTo(tabHost_, bounds, nullptr, LayoutFlags | SWP_SHOWWINDOW)) return false;
        }
        if (tabsWidth_ != width || tabsHeight_ != height || tabsDpi_ != dpi_) {
            if (appearance_ & HideBookmarks) {
                const int settingsTop = std::min(Scale(TabTopPadding()), std::max(0, height - Scale(17)));
                MoveTo(tabSettings_, {Scale(3), settingsTop, Scale(SettingsInset - 2), height},
                    nullptr, LayoutFlags | SWP_SHOWWINDOW);
            } else {
                ShowWindow(tabSettings_, SW_HIDE);
            }
            tabs_.Layout(width, height, dpi_);
            tabsWidth_ = width;
            tabsHeight_ = height;
            tabsDpi_ = dpi_;
        }
        return true;
    }

    void RefreshWindowsColors()
    {
        const WinRtApartment apartment;
        if (SUCCEEDED(apartment.hr)) dark_ = UsesDarkAppColors();
        tabs_.SetColors(dark_);
        if (bar_) RedrawWindow(bar_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }

    bool CanReserve(const RECT& slot, int height, LONG bottom) const
    {
        return bottom > slot.top && bottom - slot.top >= height * 2 && slot.right - slot.left >= Scale(160);
    }

    bool HasCoveringSibling(const RECT& bounds) const
    {
        for (HWND sibling = GetWindow(bar_, GW_HWNDPREV); sibling; sibling = GetWindow(sibling, GW_HWNDPREV)) {
            if (!IsWindowVisible(sibling)) continue;
            const RECT siblingRect = RectIn(sibling, root_);
            RECT overlap{};
            if (IntersectRect(&overlap, &bounds, &siblingRect)) return true;
        }
        return false;
    }

    bool ReserveViewSlot(int height, RECT& bounds)
    {
        const HWND parent = GetParent(view_);
        const RECT current = RectIn(view_, parent);
        auto& slot = viewSlot_;
        const RECT native = ExplorerViewport::NativeBounds(current, slot);
        const LONG bottom = height ? VisibleViewBottom(parent, native) : native.bottom;
        if (height && !CanReserve(native, height, bottom)) {
            reservedHeight_ = 0;
            DetachPendingView();
            DetachView();
            ShowWindow(bar_, SW_HIDE);
            return false;
        }
        const RECT adjusted = ExplorerViewport::ReservedBounds(native, height, bottom);
        const HWND view = view_;
        if (!EqualRect(&current, &adjusted) && !PositionFileView(view, adjusted)) return false;
        if (!bar_ || view_ != view) return false;
        slot = {native, adjusted, height != 0};
        reservedHeight_ = height;

        bounds = {native.left, native.top, native.right, adjusted.top};
        MapWindowPoints(parent, root_, reinterpret_cast<POINT*>(&bounds), 2);
        return true;
    }

    HWND CreateButton(WORD id, const wchar_t* label) const
    {
        const HWND button = CreateWindowExW(0, L"Button", label, WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, bar_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), nullptr, nullptr);
        if (button) SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(BarFont()), FALSE);
        return button;
    }

    struct BookmarkDrag {
        HWND source;
        POINT start;
        bool dragging = false;
        HWND target = nullptr;
        BookmarkDrop drop = BookmarkDrop::Before;
    };

    static LRESULT CALLBACK BookmarkButtonProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
        UINT_PTR subclassId, DWORD_PTR context)
    {
        const ComPtr<FavoritesBar> bar(reinterpret_cast<FavoritesBar*>(context));
        try {
            if (message == WM_MOUSEMOVE && !(wParam & MK_LBUTTON) && bar->hoveredBookmark_ != window) {
                TRACKMOUSEEVENT leave{sizeof(leave), TME_LEAVE, window, 0};
                if (TrackMouseEvent(&leave)) bar->SetHoveredBookmark(window);
            } else if ((message == WM_MOUSELEAVE || message == WM_NCDESTROY) && bar->hoveredBookmark_ == window) {
                bar->SetHoveredBookmark(nullptr);
            }
            if (message == WM_LBUTTONDOWN) {
                if (!bar->BookmarkForButton(window)) return 0;
                POINT pointer{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ClientToScreen(window, &pointer);
                bar->bookmarkDrag_ = BookmarkDrag{window, pointer};
            } else if (bar->bookmarkDrag_ && bar->bookmarkDrag_->source == window) {
                if (message == WM_MOUSEMOVE && (wParam & MK_LBUTTON) && GetCapture() == window &&
                    bar->UpdateBookmarkDrag(window, lParam)) return 0;
                if (message == WM_LBUTTONUP) {
                    if (bar->bookmarkDrag_->dragging) {
                        bar->UpdateBookmarkDrag(window, lParam);
                        if (bar->bookmarkDrag_ && bar->bookmarkDrag_->source == window) bar->FinishBookmarkDrag(true);
                        return 0;
                    }
                    bar->bookmarkDrag_.reset();
                }
                if (message == WM_KEYDOWN && wParam == VK_ESCAPE) {
                    bar->FinishBookmarkDrag(false);
                    return 0;
                }
                if (message == WM_CANCELMODE || message == WM_CAPTURECHANGED || message == WM_NCDESTROY) {
                    bar->FinishBookmarkDrag(false);
                }
            }
        } catch (...) {
            bar->FinishBookmarkDrag(false);
        }
        if (message == WM_NCDESTROY) RemoveWindowSubclass(window, BookmarkButtonProc, subclassId);
        return DefSubclassProc(window, message, wParam, lParam);
    }

    void SetHoveredBookmark(HWND window)
    {
        const HWND previous = std::exchange(hoveredBookmark_, window);
        if (previous) InvalidateRect(previous, nullptr, FALSE);
        if (window) InvalidateRect(window, nullptr, FALSE);
    }

    bool OnBookmarkStrip(POINT pointer) const
    {
        if (!bar_ || !IsWindowVisible(bar_) || (appearance_ & HideBookmarks)) return false;
        RECT bounds{};
        if (!GetWindowRect(bar_, &bounds)) return false;
        bounds.top += buttonsTop_;
        bounds.left += bookmarkDividerX_ + Scale(1);
        return PtInRect(&bounds, pointer) != FALSE;
    }

    const Favorite* BookmarkForButton(HWND button) const
    {
        if (!bookmarksReady_ || !button || !bar_ || detaching_) return nullptr;
        const int id = GetDlgCtrlID(button);
        if (id < FirstFavorite) return nullptr;
        const auto index = static_cast<size_t>(id - FirstFavorite);
        if (index >= buttons_.size() || buttons_[index] != button || index >= rootItems_.size()) return nullptr;
        const size_t row = rootItems_[index];
        return row < items_.size() && items_[row].parentId.empty() ? &items_[row] : nullptr;
    }

    bool UpdateBookmarkDrag(HWND window, LPARAM position)
    {
        POINT pointer{GET_X_LPARAM(position), GET_Y_LPARAM(position)};
        ClientToScreen(window, &pointer);
        if (!bookmarkDrag_ || bookmarkDrag_->source != window) return false;
        if (!bookmarkDrag_->dragging) {
            const auto start = bookmarkDrag_->start;
            if (std::abs(pointer.x - start.x) < std::max(1, GetSystemMetricsForDpi(SM_CXDRAG, dpi_)) &&
                std::abs(pointer.y - start.y) < std::max(1, GetSystemMetricsForDpi(SM_CYDRAG, dpi_))) return false;
            bookmarkDrag_->dragging = true;
            SetHoveredBookmark(nullptr);
            SendMessageW(window, BM_SETSTATE, FALSE, 0);
            if (!bookmarkDrag_ || bookmarkDrag_->source != window) return true;
        }
        HWND target = nullptr;
        BookmarkDrop drop = BookmarkDrop::Before;
        if (OnBookmarkStrip(pointer)) {
            for (const HWND button : buttons_) {
                RECT bounds{};
                if (!IsWindowVisible(button) || !GetWindowRect(button, &bounds)) continue;
                target = button;
                if (pointer.x < bounds.right) {
                    const Favorite* item = BookmarkForButton(button);
                    drop = pointer.x < bounds.left ? BookmarkDrop::Before :
                        BookmarkDropZone(item && item->IsFolder(), pointer.x - bounds.left, bounds.right - bounds.left);
                    break;
                }
                drop = BookmarkDrop::After;
            }
            RECT overflow{};
            if (IsWindowVisible(more_) && GetWindowRect(more_, &overflow) && PtInRect(&overflow, pointer)) target = nullptr;
        }
        if (target == window) target = nullptr;
        if (!bookmarkDrag_ || bookmarkDrag_->source != window) return true;
        auto& drag = *bookmarkDrag_;
        if (drag.target != target || drag.drop != drop) {
            if (drag.target) InvalidateRect(drag.target, nullptr, FALSE);
            drag.target = target;
            drag.drop = drop;
            if (drag.target) InvalidateRect(drag.target, nullptr, FALSE);
        }
        return true;
    }

    void FinishBookmarkDrag(bool commit)
    {
        const auto revision = bookmarkRevision_;
        const auto drag = std::exchange(bookmarkDrag_, std::nullopt);
        if (!drag) return;
        if (drag->target) InvalidateRect(drag->target, nullptr, FALSE);
        if (GetCapture() == drag->source) ReleaseCapture();
        if (!commit || revision != bookmarkRevision_ || !drag->dragging || !drag->target || !bar_) return;
        const auto* source = BookmarkForButton(drag->source);
        const auto* target = BookmarkForButton(drag->target);
        if (!source || !target) return;
        const auto anchorId = target->id;
        Favorite item = *source;
        if (drag->drop == BookmarkDrop::Into) {
            item.parentId = anchorId;
            SaveFavorite(FavoriteChange::Move, item);
        } else {
            item.parentId = target->parentId;
            SaveFavorite(FavoriteChange::Move, item, {anchorId, drag->drop == BookmarkDrop::After});
        }
    }

    void PaintButton(const DRAWITEMSTRUCT& button) const
    {
        const auto palette = BookmarkColors(dark_, useTabs_);
        const Favorite* bookmark = BookmarkForButton(button.hwndItem);
        const bool folder = bookmark && bookmark->IsFolder();
        // Shell icon lookup below can pump messages and replace the underlying view.
        const std::wstring name = bookmark ? bookmark->name : std::wstring{};
        const bool pressed = (button.itemState & ODS_SELECTED) != 0;
        const bool hovered = button.hwndItem == hoveredBookmark_ || (button.itemState & ODS_HOTLIGHT);
        const bool focus = (button.itemState & ODS_FOCUS) && !(button.itemState & ODS_NOFOCUSRECT);
        const auto brush = reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        SetDCBrushColor(button.hDC, palette.surface);
        FillRect(button.hDC, &button.rcItem, brush);
        const bool transfer = button.hwndItem == transfer_;
        const bool settings = button.hwndItem == settings_;
        if (transfer || settings || button.hwndItem == addBookmark_) {
            RECT bounds = button.rcItem;
            const auto glyph = transfer && !palette.highContrast ? RGB(46, 107, 240) : palette.text;
            const auto icon = transfer ? ExplorerIcon::LanTransfer : settings ? ExplorerIcon::Settings : ExplorerIcon::Star;
            if (!bookmarkGraphics_ || !DrawExplorerIcon(button.hDC, bounds, Scale(transfer ? 20 : 18), icon, glyph)) {
                const auto previousFont = SelectObject(button.hDC, BarFont());
                SetBkMode(button.hDC, TRANSPARENT);
                SetTextColor(button.hDC, glyph);
                const auto label = transfer ? ExplorerText(L"互传") : settings ? L"\x2699" : L"\x2606";
                DrawTextW(button.hDC, label, -1, &bounds, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
                if (previousFont) SelectObject(button.hDC, previousFont);
            }
            if (focus) {
                InflateRect(&bounds, -Scale(2), -Scale(2));
                DrawFocusRect(button.hDC, &bounds);
            }
            return;
        }
        SetDCBrushColor(button.hDC, pressed ? palette.pressed : hovered ? palette.hover :
            folder ? palette.folderChip : palette.chip);
        if (palette.highContrast) {
            FillRect(button.hDC, &button.rcItem, brush);
            SetDCBrushColor(button.hDC, (pressed || hovered) ? GetSysColor(COLOR_HIGHLIGHTTEXT) : palette.text);
            FrameRect(button.hDC, &button.rcItem, brush);
        } else {
            const HGDIOBJ previousBrush = SelectObject(button.hDC, brush);
            const HGDIOBJ previousPen = SelectObject(button.hDC, GetStockObject(NULL_PEN));
            const int corner = Scale(24);
            const auto& bounds = button.rcItem;
            RoundRect(button.hDC, bounds.left, bounds.top, bounds.right, bounds.bottom, corner, corner);
            SelectObject(button.hDC, previousPen);
            SelectObject(button.hDC, previousBrush);
        }

        wchar_t utilityLabel[24]{};
        if (!bookmark) GetWindowTextW(button.hwndItem, utilityLabel, ARRAYSIZE(utilityLabel));
        const wchar_t* label = bookmark ? name.c_str() : utilityLabel;
        const COLORREF text = palette.highContrast && (pressed || hovered) ? GetSysColor(COLOR_HIGHLIGHTTEXT) : palette.text;
        RECT area = button.rcItem;
        InflateRect(&area, -Scale(bookmark ? BookmarkInset : 4), 0);
        if (folder) {
            const int size = Scale(BookmarkIconSize);
            const int iconTop = (area.top + area.bottom - size) / 2;
            const COLORREF icon = palette.highContrast ? text : palette.folderIcon;
            if (bookmarkGraphics_) {
                DrawBookmarkFolder(button.hDC, area.left, iconTop, size, icon);
            } else {
                SHSTOCKICONINFO stock{sizeof(stock)};
                if (SUCCEEDED(SHGetStockIconInfo(SIID_FOLDEROPEN, SHGSI_ICON | SHGSI_SMALLICON, &stock))) {
                    DrawIconEx(button.hDC, area.left, iconTop, stock.hIcon, size, size, 0, nullptr, DI_NORMAL);
                    DestroyIcon(stock.hIcon);
                }
            }
            area.left += Scale(BookmarkIconSize + BookmarkIconGap);
            const int centerX = area.right - Scale(4);
            const int centerY = (area.top + area.bottom) / 2;
            const int radius = Scale(3);
            const HGDIOBJ previousPen = SelectObject(button.hDC, GetStockObject(DC_PEN));
            SetDCPenColor(button.hDC, palette.highContrast ? text : palette.arrow);
            MoveToEx(button.hDC, centerX - radius, centerY - Scale(1), nullptr);
            LineTo(button.hDC, centerX, centerY + Scale(2));
            LineTo(button.hDC, centerX + radius + 1, centerY - Scale(2));
            SelectObject(button.hDC, previousPen);
            area.right -= Scale(BookmarkChevronSpace);
        }
        SetBkMode(button.hDC, TRANSPARENT);
        SetTextColor(button.hDC, text);
        const auto previous = SelectObject(button.hDC, BarFont());
        const UINT alignment = bookmark ? DT_LEFT : DT_CENTER;
        const UINT textFormat = DT_SINGLELINE | DT_VCENTER | alignment | DT_END_ELLIPSIS | DT_NOPREFIX;
        DrawTextW(button.hDC, label, -1, &area, textFormat);
        if (previous) SelectObject(button.hDC, previous);
        if (focus) {
            RECT bounds = button.rcItem;
            InflateRect(&bounds, -Scale(3), -Scale(3));
            DrawFocusRect(button.hDC, &bounds);
        }
        if (bookmarkDrag_ && bookmarkDrag_->target == button.hwndItem) {
            RECT mark = button.rcItem;
            SetDCBrushColor(button.hDC, GetSysColor(COLOR_HIGHLIGHT));
            if (bookmarkDrag_->drop == BookmarkDrop::Into) {
                FrameRect(button.hDC, &mark, brush);
                InflateRect(&mark, -1, -1);
                FrameRect(button.hDC, &mark, brush);
            } else {
                const int thickness = Scale(2);
                if (bookmarkDrag_->drop == BookmarkDrop::Before) mark.right = mark.left + thickness;
                else mark.left = mark.right - thickness;
                FillRect(button.hDC, &mark, brush);
            }
        }
    }

    HFONT BarFont() const
    {
        return barFont_ ? barFont_ : reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    }

    void UpdateBarFont()
    {
        if (barFontDpi_ == dpi_) return;
        const HFONT replacement = CreateFontW(-Scale(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
        if (!replacement) return;

        const auto previous = std::exchange(barFont_, replacement);
        barFontDpi_ = dpi_;
        const auto parameter = reinterpret_cast<WPARAM>(replacement);
        tabs_.SetFont(replacement);
        for (const HWND button : buttons_) SendMessageW(button, WM_SETFONT, parameter, FALSE);
        for (const HWND button : {more_, transfer_, settings_, tabSettings_, addBookmark_}) {
            if (button) SendMessageW(button, WM_SETFONT, parameter, FALSE);
        }
        if (previous) DeleteObject(previous);
        tabsHeight_ = 0;
        buttonsDirty_ = true;
    }

    void LayoutButtons(int width, int top, int height)
    {
        bookmarksReady_ = false;
        FinishBookmarkDrag(false);
        SetHoveredBookmark(nullptr);
        const int gap = Scale(6);
        const int vertical = Scale((appearance_ & CompactFavorites) ? 3 : 6);
        const int moreWidth = Scale(useTabs_ ? 28 : 62);
        const int moreLeft = width - moreWidth - gap;
        int left = gap;
        const int toolWidth = Scale(34);
        for (const HWND tool : {transfer_, settings_, addBookmark_}) {
            if (left + toolWidth + gap <= width) {
                MoveTo(tool, {left, top + vertical, left + toolWidth, height - vertical},
                    nullptr, LayoutFlags | SWP_SHOWWINDOW);
                InvalidateRect(tool, nullptr, FALSE);
                left += toolWidth + gap;
            } else {
                ShowWindow(tool, SW_HIDE);
            }
        }
        bookmarkDividerX_ = left > gap && left + gap < width ? left : 0;
        if (bookmarkDividerX_) left += Scale(8);
        if (reloadPending_) {
            // Keep the live rows and HWND bindings together until layout can replace both.
            const auto revision = bookmarkRevision_;
            std::vector<Favorite> next;
            if (pendingBookmarks_) {
                nextBookmarkRetry_ = 0;
                bookmarkRetryDelay_ = 1000;
                next = std::move(*pendingBookmarks_);
                pendingBookmarks_.reset();
            } else {
                const WinRtApartment apartment;
                if (FAILED(apartment.hr) || !LoadBookmarks(next)) {
                    for (const HWND button : buttons_) ShowWindow(button, SW_HIDE);
                    ShowWindow(more_, SW_HIDE);
                    return;
                }
            }
            if (!bar_ || detaching_ || revision != bookmarkRevision_) return;
            reloadPending_ = false;
            // Never recycle a child HWND for a different ID. A late BN_CLICKED carries the old handle.
            for (const HWND button : buttons_) DestroyWindow(button);
            buttons_.clear();
            items_.swap(next);
        }
        if (!bar_ || detaching_) return;
        const HDC dc = GetDC(bar_);
        const HGDIOBJ oldFont = dc ? SelectObject(dc, BarFont()) : nullptr;
        const auto releaseDc = [window = bar_, oldFont](HDC drawing) {
            if (oldFont) SelectObject(drawing, oldFont);
            ReleaseDC(window, drawing);
        };
        const std::unique_ptr<std::remove_pointer_t<HDC>, decltype(releaseDc)> measurement(dc, releaseDc);
        rootItems_.clear();
        for (size_t index = 0; index < items_.size(); ++index) {
            if (items_[index].parentId.empty()) rootItems_.push_back(index);
        }
        size_t visible = 0;
        for (const size_t index : rootItems_) {
            const auto& item = items_[index];
            SIZE label{Scale(static_cast<int>(std::min(item.name.size(), size_t(25))) * 9), 0};
            if (measurement) GetTextExtentPoint32W(measurement.get(), item.name.c_str(), static_cast<int>(item.name.size()), &label);
            int padding = 2 * Scale(BookmarkInset) + Scale(2);
            if (item.IsFolder()) padding += Scale(BookmarkIconSize + BookmarkIconGap) + Scale(BookmarkChevronSpace);
            const int itemWidth = std::clamp(static_cast<int>(label.cx) + padding, Scale(item.IsFolder() ? 84 : 44), Scale(225));
            const int limit = visible + 1 == rootItems_.size() ? width - gap : moreLeft - gap;
            if (left + itemWidth > limit || visible >= 1000) break;
            if (visible == buttons_.size()) {
                const HWND button = CreateButton(static_cast<WORD>(FirstFavorite + visible), L"");
                if (!button) break;
                if (!SetWindowSubclass(button, BookmarkButtonProc, 1, reinterpret_cast<DWORD_PTR>(this))) {
                    DestroyWindow(button);
                    break;
                }
                buttons_.push_back(button);
            }
            const HWND button = buttons_[visible++];
            SetWindowTextW(button, ButtonLabel(item.name).c_str());
            MoveTo(button, {left, top + vertical, left + itemWidth, height - vertical}, nullptr, LayoutFlags | SWP_SHOWWINDOW);
            InvalidateRect(button, nullptr, FALSE);
            left += itemWidth + gap;
        }
        while (buttons_.size() > visible) {
            DestroyWindow(buttons_.back());
            buttons_.pop_back();
        }
        if (visible < rootItems_.size() && moreLeft >= left) {
            MoveTo(more_, {moreLeft, top + vertical, width - gap, height - vertical}, nullptr, LayoutFlags | SWP_SHOWWINDOW);
        } else {
            ShowWindow(more_, SW_HIDE);
        }
        bookmarksReady_ = !reloadPending_ && bar_ && !detaching_;
    }

    void OpenFavorite(const std::wstring& path)
    {
        if (!view_) return;
        if (!IsBookmarkPath(path)) {
            MessageBoxW(root_, ExplorerText(L"这个收藏不是文件夹路径。"), L"LYwintabs", MB_ICONWARNING);
            return;
        }
        PIDLIST_ABSOLUTE raw = nullptr;
        SFGAOF attributes = 0;
        const HRESULT resolved = SHParseDisplayName(path.c_str(), nullptr, &raw, SFGAO_FOLDER | SFGAO_FILESYSTEM, &attributes);
        const FolderId folder(raw);
        if (FAILED(resolved) || !folder || (attributes & (SFGAO_FOLDER | SFGAO_FILESYSTEM)) !=
                (SFGAO_FOLDER | SFGAO_FILESYSTEM)) {
            if (bar_) MessageBoxW(root_, ExplorerText(L"无法访问这个书签的文件夹。"), L"LYwintabs", MB_ICONWARNING);
            return;
        }
        const auto active = bar_ && view_ ? FindExplorerView(root_, view_) : ExplorerView{};
        if (!active.browser) return;
        const HRESULT result = active.browser->BrowseObject(folder.get(), SBSP_ABSOLUTE | SBSP_SAMEBROWSER);
        if (FAILED(result) && bar_) MessageBoxW(root_, ExplorerText(L"资源管理器无法打开这个收藏。"), L"LYwintabs", MB_ICONWARNING);
    }

    struct BookmarkPopup {
        HMENU menu = nullptr;
        std::vector<std::wstring> targets;
        size_t contextToken = 0;
        UINT contextAction = 0;
        POINT contextPoint{};
    };

    void ShowBookmarksPopup(POINT point, std::wstring_view parent, size_t first = 0, UINT align = TPM_LEFTALIGN)
    {
        if (activeBookmarkPopup_ || !bar_ || !bookmarksReady_) return;
        const auto revision = bookmarkRevision_;
        BookmarkMenu menu(CreatePopupMenu(), DestroyMenu);
        if (!menu) return;
        BookmarkPopup popup;
        popup.menu = menu.get();
        UINT chosen;
        {
            activeBookmarkPopup_ = &popup;
            struct ResetPopup {
                BookmarkPopup*& active;
                ~ResetPopup() { active = nullptr; }
            } reset{activeBookmarkPopup_};
            BookmarkChildren children;
            for (const auto& item : items_) children[item.parentId].push_back(&item);
            AppendBookmarkMenu(menu.get(), children, parent, first, popup.targets);
            if (!bar_ || !bookmarksReady_ || revision != bookmarkRevision_) return;
            // Left clicks open bookmarks. Right clicks are handled by WM_MENURBUTTONUP.
            const ExplorerMenu::Dispatch trace("bookmark_popup_begin", "bookmark_popup_returned");
            chosen = TrackPopupMenuEx(menu.get(), TPM_RETURNCMD | align, point.x, point.y, bar_, nullptr);
        }
        if (!bar_ || !bookmarksReady_ || revision != bookmarkRevision_) return;
        if (popup.contextAction && popup.contextToken && popup.contextToken <= popup.targets.size()) {
            ApplyBookmarkAction(popup.targets[popup.contextToken - 1], popup.contextAction, popup.contextPoint);
        } else if (chosen && chosen <= popup.targets.size()) {
            const auto bookmark = std::ranges::find(items_, popup.targets[chosen - 1], &Favorite::id);
            if (bookmark != items_.end() && !bookmark->IsFolder()) {
                const auto path = bookmark->path;
                OpenFavorite(path);
            }
        }
    }

    void OpenBookmarksMenu(HWND anchor, std::wstring_view parent, size_t first = 0)
    {
        RECT bounds{};
        if (!GetWindowRect(anchor, &bounds)) return;
        const bool overflow = anchor == more_;
        ShowBookmarksPopup({overflow ? bounds.right : bounds.left, bounds.bottom}, parent, first,
            overflow ? TPM_RIGHTALIGN : TPM_LEFTALIGN);
    }

    bool BookmarkPopupRightClick(HMENU source, UINT position)
    {
        auto* popup = activeBookmarkPopup_;
        if (!popup || popup->contextAction || !source || !ContainsMenu(popup->menu, source)) return false;
        if (!bookmarksReady_) return true;
        MENUITEMINFOW info{sizeof(info)};
        info.fMask = MIIM_DATA | MIIM_STATE;
        if (!GetMenuItemInfoW(source, position, TRUE, &info) || (info.fState & MFS_DISABLED) ||
            !info.dwItemData || info.dwItemData > popup->targets.size()) return true;
        const auto item = std::ranges::find(items_, popup->targets[info.dwItemData - 1], &Favorite::id);
        if (item == items_.end()) return true;
        POINT point{};
        if (!GetCursorPos(&point)) return true;
        const UINT action = PickBookmarkAction(item->IsFolder(), point, TPM_RECURSE);
        if (action && bar_ && bookmarksReady_) {
            popup->contextAction = action;
            popup->contextToken = info.dwItemData;
            popup->contextPoint = point;
            EndMenu();
        }
        return true;
    }

    void AddCurrentFavorite()
    {
        const auto active = FindExplorerView(root_, view_);
        Favorite item;
        HRESULT hr = active.shellView ? ReadCurrentFavorite(*active.shellView.Get(), item) : E_FAIL;
        if (FAILED(hr) && bar_) {
            MessageBoxW(root_, ExplorerText(L"当前文件夹无法收藏。"), L"LYwintabs", MB_ICONWARNING);
            return;
        }
        HMODULE dll = nullptr;
        if (SUCCEEDED(hr) && bar_ &&
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                BarProperty, &dll) && ShowBookmarkAdd(root_, dll, store_, std::move(item))) BookmarksEdited();
    }

    void SaveFavorite(FavoriteChange change, const Favorite& item, BookmarkPosition position = {},
        const Favorite* original = nullptr)
    {
        std::optional<Favorite> expected;
        if (original) {
            expected = *original;
        } else if (change != FavoriteChange::Add) {
            const auto existing = std::ranges::find(items_, item.id, &Favorite::id);
            if (existing == items_.end()) return;
            expected = *existing;
        }
        std::vector<Favorite> updated;
        const auto revision = bookmarkRevision_;
        HRESULT hr;
        for (;;) {
            const WinRtApartment apartment;
            hr = SUCCEEDED(apartment.hr) ?
                store_.Update(change, item, updated, position, expected ? &*expected : nullptr) : apartment.hr;
            if (hr != HRESULT_FROM_WIN32(ERROR_BUSY)) break;
            const auto prompt = ReadUiLanguage() == UiLanguage::English ?
                L"Another window is saving bookmarks. Retry this change?" : L"其他窗口正在保存书签。是否重试本次修改？";
            if (!bar_ || MessageBoxW(root_, prompt, L"LYwintabs", MB_RETRYCANCEL | MB_ICONWARNING) != IDRETRY ||
                !bar_ || detaching_) return;
        }
        if (FAILED(hr)) {
            const wchar_t* message = ExplorerText(L"收藏保存失败。");
            if (hr == HRESULT_FROM_WIN32(ERROR_RETRY)) {
                message = ExplorerText(L"书签或目标文件夹已更改。请重新选择后再试。");
            } else if (hr == HRESULT_FROM_WIN32(ERROR_DIR_NOT_EMPTY)) {
                message = ExplorerText(L"请先在书签管理器里移走或移除文件夹内的书签。");
            } else if (hr == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) {
                message = item.IsFolder() ? ExplorerText(L"这里已有同名的书签文件夹。") :
                    ExplorerText(L"目标文件夹中已有相同地址的书签。");
            } else if (change == FavoriteChange::Move) {
                message = ExplorerText(L"无法移动书签，请确认目标文件夹及其嵌套层数。");
            }
            if (bar_) MessageBoxW(root_, message, L"LYwintabs", MB_ICONWARNING);
            if (bar_ && (change == FavoriteChange::Move || hr == HRESULT_FROM_WIN32(ERROR_RETRY))) ReloadBookmarks();
            return;
        }
        if (revision == bookmarkRevision_) ReloadBookmarks(std::move(updated));
        else ReloadBookmarks();
        if (hr == S_OK) BroadcastToOtherBars(root_, BookmarksChangedMessage());
    }

    bool LoadBookmarks(std::vector<Favorite>& items)
    {
        // Retry only after a failed read. Back off for persistently invalid files.
        nextBookmarkRetry_ = 0;
        if (SUCCEEDED(store_.Load(items))) {
            bookmarkRetryDelay_ = 1000;
            return true;
        }
        nextBookmarkRetry_ = GetTickCount64() + bookmarkRetryDelay_;
        bookmarkRetryDelay_ = std::min<DWORD>(bookmarkRetryDelay_ * 2, 30000);
        return false;
    }

    void ReloadBookmarks(std::optional<std::vector<Favorite>> updated = std::nullopt)
    {
        ++bookmarkRevision_;
        nextBookmarkRetry_ = 0;
        bookmarksReady_ = false;
        reloadPending_ = true;
        pendingBookmarks_ = std::move(updated);
        buttonsDirty_ = true;
        FinishBookmarkDrag(false);
        QueueLayout();
    }

    void BookmarksEdited()
    {
        if (bar_) ReloadBookmarks();
        BroadcastToOtherBars(root_, BookmarksChangedMessage());
    }

    void ShowBookmarkBarMenu(POINT pointer)
    {
        BookmarkMenu menu(CreatePopupMenu(), DestroyMenu);
        if (!menu) return;
        constexpr UINT AddFolderItem = 1;
        constexpr UINT ManagerItem = 2;
        constexpr UINT AddCurrentAddressItem = 3;
        AppendMenuW(menu.get(), MF_STRING, AddCurrentAddressItem, ExplorerText(L"添加当前地址到书签…"));
        AppendMenuW(menu.get(), MF_STRING, AddFolderItem, ExplorerText(L"添加文件夹…"));
        AppendMenuW(menu.get(), MF_STRING, ManagerItem, ExplorerText(L"书签管理器…"));
        UINT command;
        {
            const ExplorerMenu::Dispatch trace("bookmark_bar_context_begin", "bookmark_bar_context_returned");
            command = TrackPopupMenu(menu.get(), TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                pointer.x, pointer.y, 0, bar_, nullptr);
        }
        if (!bar_ || !command) return;
        if (command == AddCurrentAddressItem) {
            AddCurrentFavorite();
            return;
        }
        HMODULE dll = nullptr;
        if (!GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                BarProperty, &dll)) return;
        if (command == AddFolderItem) {
            Favorite folder;
            if (ShowBookmarkFolderName(root_, dll, folder.name) && bar_) SaveFavorite(FavoriteChange::Add, folder);
        } else if (command == ManagerItem && ShowBookmarkManager(root_, dll, store_)) {
            BookmarksEdited();
        }
    }

    UINT PickBookmarkAction(bool folder, POINT point, UINT extraFlags = 0) const
    {
        BookmarkMenu menu(CreatePopupMenu(), DestroyMenu);
        if (!menu || !bar_) return 0;
        AppendMenuW(menu.get(), MF_STRING, Open, folder ? ExplorerText(L"展开文件夹") : ExplorerText(L"打开"));
        if (useTabs_ && !folder) AppendMenuW(menu.get(), MF_STRING, OpenInTab, ExplorerText(L"在后台标签打开"));
        AppendMenuW(menu.get(), MF_STRING, Edit, ExplorerText(L"编辑…"));
        AppendMenuW(menu.get(), MF_STRING, Remove, folder ? ExplorerText(L"移除书签文件夹") : ExplorerText(L"移除书签"));
        const ExplorerMenu::Dispatch trace("bookmark_item_context_begin", "bookmark_item_context_returned");
        return TrackPopupMenuEx(menu.get(), TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | extraFlags,
            point.x, point.y, bar_, nullptr);
    }

    void ApplyBookmarkAction(std::wstring_view id, UINT selected, POINT expandAt)
    {
        if (!bar_ || !selected || !bookmarksReady_) return;
        const auto latest = std::ranges::find(items_, id, &Favorite::id);
        if (latest == items_.end()) return;
        auto item = *latest;
        if (selected == Open) {
            if (item.IsFolder()) ShowBookmarksPopup(expandAt, item.id);
            else OpenFavorite(item.path);
        } else if (selected == OpenInTab) {
            if (!item.IsFolder() && !tabs_.OpenFolderInBackground(item.path.c_str())) {
                MessageBoxW(root_, ExplorerText(L"无法在新标签中打开这个收藏。"), L"LYwintabs", MB_ICONWARNING);
            }
        } else if (selected == Edit) {
            const Favorite original = item;
            HMODULE dll = nullptr;
            if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    BarProperty, &dll) &&
                ShowBookmarkEdit(root_, dll, item) && bar_ && (item.name != original.name || item.path != original.path)) {
                SaveFavorite(item.IsFolder() ? FavoriteChange::Rename : FavoriteChange::Update, item, {}, &original);
            }
        } else if (selected == Remove) {
            SaveFavorite(FavoriteChange::Remove, item);
        }
    }

    bool OnContextMenu(HWND button, LPARAM position)
    {
        const auto* item = BookmarkForButton(button);
        if (!item) return false;
        const std::wstring id = item->id;
        const bool folder = item->IsFolder();
        const auto revision = bookmarkRevision_;
        RECT bounds{};
        if (!GetWindowRect(button, &bounds)) return true;
        const POINT anchor{bounds.left, bounds.bottom};
        const POINT pointer = position == -1 ? anchor : POINT{GET_X_LPARAM(position), GET_Y_LPARAM(position)};
        const UINT action = PickBookmarkAction(folder, pointer);
        if (revision == bookmarkRevision_) ApplyBookmarkAction(id, action, anchor);
        return true;
    }

    HKEY InstallScope() const noexcept
    {
        return sharedPlugin_.empty() ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
    }

    void OpenTransfer() const
    {
        if (!LaunchTransfer(InstallScope(), false))
            MessageBoxW(root_, ExplorerText(L"无法打开局域网互传。请重新运行 LYwintabs 安装包以修复组件。"), L"LYwintabs", MB_OK | MB_ICONERROR);
    }

    void OnCommand(WORD command, HWND source)
    {
        if (command == AddCommand) {
            AddCurrentFavorite();
        } else if (command == SettingsCommand) {
            OpenSettings();
        } else if (command == MoreCommand) {
            if (bookmarksReady_ && source == more_) OpenBookmarksMenu(more_, {}, buttons_.size());
        } else if (command == TransferCommand) {
            OpenTransfer();
        } else if (command >= FirstFavorite) {
            const auto* bound = BookmarkForButton(source);
            if (!bound || GetDlgCtrlID(source) != command) return;
            const auto item = *bound;
            if (item.IsFolder()) OpenBookmarksMenu(source, item.id);
            else OpenFavorite(item.path);
        }
    }

    ModuleReference module_;
    std::atomic<ULONG> references_ = 1;
    HWND root_;
    bool useTabs_;
    HWND bar_ = nullptr;
    HWND tabHost_ = nullptr;
    HWND tabSettings_ = nullptr;
    HWND settings_ = nullptr;
    HWND addBookmark_ = nullptr;
    HWND view_ = nullptr;
    HWND pendingView_ = nullptr;
    ULONGLONG nextViewScan_ = 0;
    ULONGLONG nextShellLookup_ = 0;
    ULONGLONG nextTabObservation_ = 0;
    DWORD shellRetryDelay_ = 500;
    HWND lastTransferView_ = nullptr;
    ComPtr<IShellView> watchedShellView_;
    FolderId watchedFolder_;
    ULONGLONG nextTransferFolderCheck_ = 0;
    HWND more_ = nullptr;
    HWND transfer_ = nullptr;
    HWND tooltip_ = nullptr;
    ViewSlot viewSlot_{};
    ViewSlot pendingSlot_{};
    ExplorerPerformance::SlowEvent refreshTiming_;
    ExplorerPerformance::ViewPaint firstPaint_;
    std::array<NativeBand, 3> topBands_{};
    LONG nativeRibbonTop_ = 0;
    LONG nativeBodyBottomGap_ = 0;
    int topBandsHeight_ = 0;
    bool movingTopBands_ = false;
    int reservedHeight_ = 0;
    ULONGLONG viewMissingSince_ = 0;
    bool layoutQueued_ = false;
    ExplorerMenu::FileViewContext fileViewContext_;
    bool refreshing_ = false;
    bool movingView_ = false;
    bool watchingViewCreation_ = false;
    bool dark_ = false;
    bool buttonsDirty_ = true;
    bool captionHidden_ = false;
    bool detaching_ = false;
    DWORD appearance_ = 0;
    static constexpr unsigned QuickAccessMaxAttempts = 6;
    unsigned quickAccessAttempts_ = 0;
    ULONGLONG nextQuickAccessAttempt_ = 0;
    QuickAccessDock quickAccess_;
    int buttonsWidth_ = 0;
    int buttonsTop_ = 0;
    int bookmarkDividerX_ = 0;
    int tabsWidth_ = 0;
    int tabsHeight_ = 0;
    UINT tabsDpi_ = 0;
    UINT dpi_ = 96;
    std::wstring sharedPlugin_;
    ULONGLONG nextRegistrationCheck_ = 0;
    UINT barFontDpi_ = 0;
    HFONT barFont_ = nullptr;
    ULONG_PTR bookmarkGraphics_ = 0;
    HWND hoveredBookmark_ = nullptr;
    FolderTabs tabs_;
    AddressBookmarkButton addressStar_;
    Favorites store_;
    ULONGLONG nextBookmarkRetry_ = 0;
    DWORD bookmarkRetryDelay_ = 1000;
    ULONGLONG bookmarkRevision_ = 0;
    bool bookmarksReady_ = false;
    bool reloadPending_ = false;
    std::optional<std::vector<Favorite>> pendingBookmarks_;
    std::vector<Favorite> items_;
    std::vector<size_t> rootItems_;
    std::vector<HWND> buttons_;
    std::optional<BookmarkDrag> bookmarkDrag_;
    BookmarkPopup* activeBookmarkPopup_ = nullptr;
};

bool IsExplorerFrame(HWND root)
{
    return ClassIs(root, L"CabinetWClass") && GetWindowThreadProcessId(root, nullptr) == GetCurrentThreadId() &&
        ExplorerProcess();
}

HRESULT AttachFavoritesBar(HWND root)
{
    if (GetPropW(root, BarProperty) || GetPropW(root, AttachingProperty)) return S_FALSE;
    if (!ActiveView(root)) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    HMODULE image = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            BarProperty, &image)) return HRESULT_FROM_WIN32(GetLastError());
    const auto loaded = ModuleImagePath(image);
    const bool shared = SameInstallPath(loaded, RegisteredExplorerPlugin(HKEY_LOCAL_MACHINE));
    // A cached COM factory may still point at a build from a previous installation.
    if (!shared && !SameInstallPath(loaded, RegisteredExplorerPlugin(HKEY_CURRENT_USER)))
        return HRESULT_FROM_WIN32(ERROR_INSTALL_NOTUSED);
    if (ExplorerInstallPending(shared ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER)) return HRESULT_FROM_WIN32(ERROR_BUSY);
    // The hook's DLL can differ from the COM server already cached for this CLSID.
    // Keep this exact image mapped while Explorer can dispatch its window callbacks.
    HMODULE callbacks = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            BarProperty, &callbacks)) return HRESULT_FROM_WIN32(GetLastError());
    if (!SetPropW(root, AttachingProperty, root)) return E_FAIL;
    struct AttachmentGuard {
        HWND root;
        ~AttachmentGuard() { RemovePropW(root, AttachingProperty); }
    } guard{root};
    ComPtr<FavoritesBar> bar;
    bar.Attach(new (std::nothrow) FavoritesBar(root, UsesPluginTabs()));
    if (!bar) return E_OUTOFMEMORY;
    try {
        ExplorerMenu::QueueTrace("attach_begin", 0);
        const auto startTick = GetTickCount64();
        const HRESULT started = bar->Start(callbacks);
        ExplorerPerformance::SlowEvent{}.Report("bar_attach_ms", startTick);
        ExplorerMenu::QueueTrace(FAILED(started) ? "attach_failed" : "attach_ready", static_cast<DWORD>(started));
        if (FAILED(started)) bar->Close();
        return started;
    } catch (...) {
        ExplorerMenu::QueueTrace("attach_exception", static_cast<DWORD>(E_UNEXPECTED));
        bar->Close();
        throw;
    }
}

} // namespace

extern "C" HRESULT WINAPI ShowLYwintabsSettings(HMODULE dll)
{
    const WinRtApartment apartment;
    if (FAILED(apartment.hr)) return apartment.hr;
    try {
        Favorites store;
        const HRESULT initialized = store.Initialize();
        if (FAILED(initialized)) return initialized;
        const auto changes = ShowSettingsDialog(dll, nullptr, store, ReadAppearance(), UsesPluginTabs(), false);
        if (changes.bookmarksChanged) BroadcastToOtherBars(nullptr, BookmarksChangedMessage());
        return changes.action >= 0 ? S_OK : E_FAIL;
    } catch (...) {
        return E_OUTOFMEMORY;
    }
}

HRESULT ToggleFavoritesBar(HWND owner)
{
    const HWND root = GetAncestor(owner, GA_ROOT);
    if (!IsExplorerFrame(root)) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    if (const auto existing = static_cast<HWND>(GetPropW(root, BarProperty))) {
        if (SendMessageW(existing, OpenHiddenSettings, 0, 0)) return S_OK;
        if (!SetPropW(root, SuppressedProperty, root)) return E_FAIL;
        if (DestroyWindow(existing)) return S_OK;
        RemovePropW(root, SuppressedProperty);
        return E_FAIL;
    }
    const HRESULT attached = AttachFavoritesBar(root);
    if (attached == S_OK) RemovePropW(root, SuppressedProperty);
    return attached;
}

extern "C" LRESULT CALLBACK ExplorerAttachHook(int code, WPARAM action, LPARAM data)
{
    if (code == HC_ACTION && action == PM_REMOVE && data) {
        static const UINT attach = RegisterWindowMessageW(AttachMessageName);
        const auto& message = *reinterpret_cast<const MSG*>(data);
        if (attach && message.message == attach && !message.wParam && !message.lParam &&
            IsExplorerFrame(message.hwnd) && !GetPropW(message.hwnd, SuppressedProperty) &&
            !GetPropW(message.hwnd, BarProperty) && !GetPropW(message.hwnd, AttachingProperty) &&
            !ExplorerMenu::Active()) {
            try {
                // Require an available COM registration before attaching the window.
                ComPtr<IClassFactory> factory;
                if (SUCCEEDED(CoGetClassObject(FavoritesExtensionId, CLSCTX_INPROC_SERVER, nullptr,
                        IID_PPV_ARGS(factory.GetAddressOf())))) {
                    AttachFavoritesBar(message.hwnd);
                }
            } catch (...) {
                // A Shell extension must never propagate exceptions into the Explorer message loop.
            }
        }
    }
    return CallNextHookEx(nullptr, code, action, data);
}
