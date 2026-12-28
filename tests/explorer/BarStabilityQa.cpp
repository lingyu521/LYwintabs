#include "IsolatedProfile.h"
#include "ExplorerExtension.h"
#include "InstallScope.h"
#include "ExplorerLanguage.h"
#include "ExplorerMenu.h"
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

#include <cstdio>
#include <fstream>
#include <chrono>
#include <filesystem>
#include <iterator>

namespace {
DWORD fixtureAppearance = 0;
std::array<HWND, 2> visibleViews{};
unsigned shellQueries = 0, viewScans = 0;
ULONGLONG fixtureTick = 0;
bool simulateTransfer = false;
std::atomic<bool> paused{}, retired{}, blockScan{}, blockStart{};
std::atomic<DWORD> probeThread{}, createThread{};
std::atomic<unsigned> probes{}, starts{}, foreground{};

BOOL WINAPI FixtureEnumChildren(HWND root, WNDENUMPROC callback, LPARAM value)
{
    ++viewScans;
    return EnumChildWindows(root, callback, value);
}

std::wstring FixturePlugin(HKEY scope)
{
    return scope == HKEY_CURRENT_USER && !retired ? ModuleImagePath(GetModuleHandleW(nullptr)) : L"";
}

void WaitWhileBlocked(const std::atomic<bool>& blocked)
{
    const auto stop = GetTickCount64() + 3000;
    while (blocked && GetTickCount64() < stop) Sleep(1);
}

BOOL WINAPI FixtureEnumWindows(WNDENUMPROC, LPARAM)
{
    if (simulateTransfer) {
        probeThread = GetCurrentThreadId();
        ++probes;
        WaitWhileBlocked(blockScan);
    }
    return TRUE;
}

BOOL FixtureCreateProcess(LPCWSTR path, LPWSTR args)
{
    if (simulateTransfer && path && wcsstr(path, TransferRelativePath)) {
        if (args && wcsstr(args, L" --background")) {
            createThread = GetCurrentThreadId();
            ++starts;
            WaitWhileBlocked(blockStart);
        } else if (!args) ++foreground;
    }
    return FALSE;
}

BOOL WINAPI FixtureIsWindowVisible(HWND window)
{
    return (window && std::ranges::find(visibleViews, window) != visibleViews.end()) ||
        IsWindowVisible(window);
}

HRESULT WINAPI FixtureCoCreateInstance(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID* result)
{
    ++shellQueries;
    *result = nullptr;
    return E_NOINTERFACE;
}
}

#define private public
#define ReadAppearance() (fixtureAppearance)
#define IsWindowVisible FixtureIsWindowVisible
#define CoCreateInstance FixtureCoCreateInstance
#define GetTickCount64() (fixtureTick ? fixtureTick : ::GetTickCount64())
#define EnumChildWindows FixtureEnumChildren
#define EnumWindows FixtureEnumWindows
#define CreateProcessW(path, args, ...) FixtureCreateProcess(path, args)
#define ExplorerInstallPending(scope) (paused.load())
#define RegisteredExplorerPlugin FixturePlugin
#define ReadInstallString(...) std::wstring(ExplorerClassId)
#define TrySubmitThreadpoolCallback(...) (simulateTransfer && ::TrySubmitThreadpoolCallback(__VA_ARGS__))
#define ShellExecuteW(...) (static_cast<HINSTANCE>(nullptr))
#define RegSetKeyValueW(...) (ERROR_ACCESS_DENIED)
#define RegDeleteKeyValueW(...) (ERROR_ACCESS_DENIED)
#define MessageBoxW(...) (IDCANCEL)
#include "FavoritesBar.cpp"
#undef TrySubmitThreadpoolCallback
#undef ReadInstallString
#undef RegisteredExplorerPlugin
#undef ExplorerInstallPending
#undef EnumChildWindows
#undef GetTickCount64
#undef MessageBoxW
#undef RegDeleteKeyValueW
#undef RegSetKeyValueW
#undef ShellExecuteW
#undef CreateProcessW
#undef EnumWindows
#undef CoCreateInstance
#undef IsWindowVisible
#undef ReadAppearance
#undef private

namespace {
namespace fs = std::filesystem;
unsigned failures = 0;

bool Check(bool ok, const char* label)
{
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
    return ok;
}

bool HasVisibleStyle(HWND window)
{
    return window && (GetWindowLongPtrW(window, GWL_STYLE) & WS_VISIBLE);
}

std::wstring Label(HWND button)
{
    wchar_t text[128]{};
    GetWindowTextW(button, text, ARRAYSIZE(text));
    return text;
}

struct WindowFixture {
    const size_t slot;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    HWND root = CreateWindowExW(0, L"Static", L"", WS_POPUP, 0, 0, 1000, 600,
        nullptr, nullptr, instance, nullptr);
    HWND view = root ? CreateWindowExW(0, L"SHELLDLL_DefView", L"", WS_CHILD,
        0, 0, 1000, 550, root, nullptr, instance, nullptr) : nullptr;
    FavoritesBar bar;

    WindowFixture(size_t index, bool useTabs) : slot(index), bar(root, useTabs)
    {
        SetViewAvailable(true);
    }
    ~WindowFixture()
    {
        bar.Close();
        SetViewAvailable(false);
        if (root) DestroyWindow(root);
    }
    void SetViewAvailable(bool available) { visibleViews[slot] = available ? view : nullptr; }
    HRESULT Start() { return root && view ? bar.Start(instance) : E_FAIL; }
    void Reload()
    {
        const HWND window = Window();
        if (window) SendMessageW(window, BookmarksChangedMessage(), 0, 0);
    }
    void Refresh()
    {
        const HWND window = Window();
        if (window) SendMessageW(window, WM_TIMER, RefreshTimer, 0);
    }
    HWND Window() const { return root ? static_cast<HWND>(GetPropW(root, BarProperty)) : nullptr; }
    RECT ViewBounds() const { return RectIn(view, root); }
    HWND ButtonNamed(const wchar_t* name) const
    {
        for (HWND child = GetWindow(Window(), GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
            if (Label(child) == name && HasVisibleStyle(child)) return child;
        }
        return nullptr;
    }
};

Favorite Bookmark(const wchar_t* name, const wchar_t* directory)
{
    return {(fs::current_path().root_path() / directory).wstring(), name, {}, {}};
}

std::string ReadBytes(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

bool WriteBytes(const fs::path& path, std::string_view bytes)
{
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    return output.good();
}

void CheckIdleRefresh()
{
    fixtureAppearance = 0;
    for (bool tabs : {false, true}) {
        fixtureTick = 10000;
        viewScans = shellQueries = 0;
        WindowFixture w(0, tabs);
        if (!Check(SUCCEEDED(w.Start()), "C004 attach for refresh counts")) return;
        for (int i = 0; i < 80; ++i) {
            fixtureTick += 125;
            w.Refresh();
        }
        std::printf("INFO C004 Win%d attach + 80 ticks: view scans=%u Shell queries=%u\n",
            tabs ? 10 : 11, viewScans, shellQueries);
        Check(viewScans <= 11 && shellQueries <= 6, "C004 failed Shell resolution backs off, stable view reused");
        fixtureTick += 5000;
        const unsigned before = shellQueries;
        ++ExplorerMenu::dispatchDepth;
        w.Refresh();
        --ExplorerMenu::dispatchDepth;
        Check(shellQueries == before, "C004 defer Shell work while menu is active");
        w.Refresh();
        Check(shellQueries == before + 1, "C004 resume with one shared Shell query");
    }
    fixtureTick = 0;
}

template<class Ready>
bool WaitForFixture(Ready ready)
{
    const auto stop = GetTickCount64() + 2000;
    while (!ready() && GetTickCount64() < stop) Sleep(1);
    return ready();
}

void CheckBackgroundTransfer()
{
    const DWORD ui = GetCurrentThreadId();
    const auto idle = [] { return transferWork.load() == TransferWork::Idle; };
    Check(idle(), "C004 queue submission failure releases guard");
    simulateTransfer = true;
    blockScan = true;
    WindowFixture window(0, false);
    Check(SUCCEEDED(window.Start()) && WaitForFixture([] { return probes != 0; }) &&
        probeThread != ui && !idle(), "C004 host attaches while background probe is blocked");
    for (int i = 0; i < 50; ++i) QueueTransferProbe(HKEY_CURRENT_USER);
    window.Refresh();
    paused = true;
    blockScan = false;
    Check(WaitForFixture(idle) && probes == 1 && !starts, "C004 coalesce 50 requests and respect upgrade barrier after scan");
    paused = false;

    // Replace the view in-place, with ShellWindows still unavailable.
    blockStart = true;
    WindowFixture replacement(1, false);
    SetParent(replacement.view, window.root);
    window.SetViewAvailable(false);
    window.Refresh();
    Check(WaitForFixture([] { return starts != 0; }) && createThread != ui && !idle(),
        "C004 new folder rechecks transfer and creates off UI thread without Shell");
    Check(!window.bar.Detach(), "C004 handoff cannot overtake an in-flight process create");
    SendMessageW(window.Window(), WM_COMMAND, MAKEWPARAM(TransferCommand, BN_CLICKED), 0);
    Check(foreground == 1, "C004 explicit activation bypasses background gate");
    blockStart = false;
    Check(WaitForFixture(idle) && starts == 1, "C004 failed start leaves next navigation retryable");
    SetParent(replacement.view, replacement.root);
    window.SetViewAvailable(true);
    blockScan = true;
    const unsigned before = probes;
    window.Refresh();
    Check(WaitForFixture([&] { return probes > before; }), "C004 next folder starts a fresh probe");
    window.bar.Close();
    retired = true;
    blockScan = false;
    Check(WaitForFixture(idle) && starts == 1, "C004 no stale create after detach and private registration change");
    retired = false;
    simulateTransfer = false;
}

void CheckHiddenWin11()
{
    fixtureAppearance = HideBookmarks;
    WindowFixture first(0, false);
    WindowFixture second(1, false);
    const RECT native = first.ViewBounds();
    const HRESULT a = first.Start();
    const HRESULT b = second.Start();
    std::printf("INFO B54-F02 start HRESULTs 0x%08lX 0x%08lX\n",
        static_cast<unsigned long>(a), static_cast<unsigned long>(b));
    Check(SUCCEEDED(a) && SUCCEEDED(b), "B54-F02 two hidden Win11 windows attach successfully");
    const HWND firstBar = first.Window();
    const HWND secondBar = second.Window();
    if (!Check(firstBar && secondBar && firstBar != secondBar,
        "B54-F02 each window has its own message endpoint")) return;

    first.Refresh();
    second.Refresh();
    const RECT hidden = first.ViewBounds();
    Check(!HasVisibleStyle(firstBar) && !HasVisibleStyle(secondBar) && EqualRect(&native, &hidden),
        "B54-F02 hidden controls leave the native file viewport intact");

    fixtureAppearance = 0;
    SendMessageW(firstBar, AppearanceChangedMessage(), 0, 0);
    SendMessageW(secondBar, AppearanceChangedMessage(), 0, 0);
    const RECT shown = first.ViewBounds();
    Check(first.Window() == firstBar && second.Window() == secondBar &&
        HasVisibleStyle(firstBar) && HasVisibleStyle(secondBar) && shown.top > native.top,
        "B54-F02 showing bookmarks reserves space on the existing controls");
    first.bar.Close();
    const RECT restored = first.ViewBounds();
    Check(!first.Window() && EqualRect(&native, &restored),
        "B54-F02 detach restores the viewport and removes the endpoint");
}

void CheckBookmarkBinding(const fs::path& file)
{
    Favorites store;
    std::vector<Favorite> items;
    if (!Check(SUCCEEDED(store.Initialize()) &&
        store.Update(FavoriteChange::Add, Bookmark(L"Alpha", L"QA-Alpha"), items) == S_OK &&
        store.Update(FavoriteChange::Add, Bookmark(L"Beta", L"QA-Beta"), items) == S_OK &&
        store.Update(FavoriteChange::Add, Bookmark(L"Gamma", L"QA-Gamma"), items) == S_OK && items.size() == 3,
        "B54-F01 seed distinct bookmarks")) return;
    const Favorite alpha = items[0];
    const Favorite beta = items[1];
    const Favorite gamma = items[2];

    WindowFixture first(0, false);
    WindowFixture second(1, false);
    if (!Check(SUCCEEDED(first.Start()) && SUCCEEDED(second.Start()),
        "B54-F01 start two bookmark windows")) return;

    const auto checkFirstButton = [&](HWND button, const Favorite& original, const char* label) {
        const bool stillOldControl = IsWindow(button) && Label(button) == original.name;
        // Only inspect the former first slot with other root entries still present.
        // This exercises identity during deferred layout without invoking a removed slot.
        const auto item = stillOldControl ? first.bar.BookmarkForButton(button) : nullptr;
        Check(!item || item->id == original.id, label);
    };
    const HWND oldAlpha = first.ButtonNamed(L"Alpha");
    if (!Check(oldAlpha && second.ButtonNamed(L"Alpha"), "B54-F01 both windows display Alpha")) return;
    first.SetViewAvailable(false);
    second.bar.SaveFavorite(FavoriteChange::Move, beta, {alpha.id, false});
    second.Refresh();
    if (!Check(store.Load(items) == S_OK && items.size() == 3 && items[0].id == beta.id &&
        second.ButtonNamed(L"Beta"), "B54-F01 second window persists reorder")) return;
    first.Reload();
    checkFirstButton(oldAlpha, alpha, "B54-F01 deferred reorder keeps or invalidates the old Alpha binding");
    first.SetViewAvailable(true);
    first.Refresh();
    const HWND oldBeta = first.ButtonNamed(L"Beta");
    const auto* boundBeta = oldBeta ? first.bar.BookmarkForButton(oldBeta) : nullptr;
    if (!Check(boundBeta && boundBeta->id == beta.id, "B54-F01 first window adopts the reordered view")) return;

    // A file-view menu temporarily suppresses layout while a different window saves.
    const HWND oldLast = first.ButtonNamed(L"Gamma");
    if (!Check(oldLast != nullptr, "B54-F01 original last control exists")) return;
    first.bar.bookmarkDrag_ = FavoritesBar::BookmarkDrag{oldBeta, {}, true, oldLast};
    first.bar.fileViewContext_.Observe(WM_RBUTTONUP, GetTickCount64());
    second.bar.SaveFavorite(FavoriteChange::Remove, beta);
    second.Refresh();
    if (!Check(store.Load(items) == S_OK && items.size() == 2 && items[0].id == alpha.id &&
        items[1].id == gamma.id && !second.ButtonNamed(L"Beta") && !ReadBytes(file).empty(),
        "B54-F01 second window persists deletion")) return;
    first.Reload();
    checkFirstButton(oldBeta, beta, "B54-F01 deferred deletion keeps or invalidates the old Beta binding");
    const auto& bar = first.bar;
    const bool valid = std::ranges::all_of(bar.rootItems_, [&](size_t row) { return row < bar.items_.size(); });
    Check(valid && !bar.bookmarkDrag_, "B54-F01 right-click deferral leaves no stale indices or drag");
    if (valid) {
        Check(!bar.BookmarkForButton(oldLast) && !bar.BookmarkForButton(oldBeta),
            "B54-F01 stale controls cannot dispatch commands while layout is pending");
        DRAWITEMSTRUCT draw{};
        draw.hwndItem = oldLast;
        draw.CtlType = ODT_BUTTON;
        draw.hDC = CreateCompatibleDC(nullptr);
        draw.rcItem = {0, 0, 100, 40};
        if (Check(draw.hDC != nullptr, "B54-F01 memory DC available")) {
            first.bar.PaintButton(draw);
            DeleteDC(draw.hDC);
        }
        const auto saved = ReadBytes(file);
        SendMessageW(first.Window(), WM_COMMAND, MAKEWPARAM(FirstFavorite + 2, BN_CLICKED),
            reinterpret_cast<LPARAM>(oldLast));
        Check(ReadBytes(file) == saved, "B54-F01 stale redraw and click do not mutate bookmarks");
    }
    first.bar.fileViewContext_ = {};
    first.Refresh();
    Check(!first.ButtonNamed(L"Beta") && first.ButtonNamed(L"Alpha") && first.ButtonNamed(L"Gamma"),
        "B54-F01 refreshed window displays only surviving bookmarks");
}

void CheckCorruptBookmarks(const fs::path& file)
{
    const auto valid = ReadBytes(file);
    if (!Check(!valid.empty(), "B54-F05 saved fixture available")) return;

    for (const std::string_view damaged : {"", "{", R"({"version":999,"items":[]})",
        R"({"version":2,"items":[{"id":"A","parentId":"A","path":"","name":"loop"}]})"}) {
        if (!Check(WriteBytes(file, damaged), "B54-F05 write damaged fixture")) return;
        {
            WindowFixture window(0, true);
            const HRESULT result = window.Start();
            std::printf("INFO B54-F05 start HRESULT 0x%08lX\n", static_cast<unsigned long>(result));
            Check(SUCCEEDED(result) && HasVisibleStyle(window.bar.tabHost_),
                "B54-F05 Win10 tab strip remains available");
            Check(ReadBytes(file) == damaged, "B54-F05 start preserves original bytes");

            Favorites store;
            std::vector<Favorite> items;
            Check(SUCCEEDED(store.Initialize()) &&
                FAILED(store.Update(FavoriteChange::Add, Bookmark(L"Rejected", L"QA-Rejected"), items)) &&
                ReadBytes(file) == damaged, "B54-F05 attempted edit preserves damaged bytes");

            if (!Check(WriteBytes(file, valid), "B54-F05 restore valid fixture bytes")) return;
            window.Reload();
            window.Refresh();
            Check(window.ButtonNamed(L"Alpha") && HasVisibleStyle(window.bar.tabHost_),
                "B54-F05 repaired bookmarks reload in the same Win10 window");
        }
    }
}

void CheckLockContention(const fs::path& file)
{
    WindowFixture window(0, false);
    if (!Check(SUCCEEDED(window.Start()), "B54-F07 start bookmark window")) return;
    const auto before = ReadBytes(file);
    const auto lockPath = file.parent_path() / L"favorites.lock";
    HANDLE lock = CreateFileW(lockPath.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (!Check(lock != INVALID_HANDLE_VALUE, "B54-F07 hold independent exclusive lock")) return;

    const Favorite addition = Bookmark(L"Recovered", L"QA-Recovered");
    const auto start = std::chrono::steady_clock::now();
    window.bar.SaveFavorite(FavoriteChange::Add, addition);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    const bool unchanged = ReadBytes(file) == before;
    CloseHandle(lock);
    std::printf("INFO B54-F07 foreground lock conflict took %lld ms\n", static_cast<long long>(elapsed.count()));
    // Allow for scheduling jitter while detecting the former synchronous ~280 ms retry loop.
    Check(elapsed < std::chrono::milliseconds(200), "B54-F07 lock conflict returns promptly on the window thread");
    Check(unchanged, "B54-F07 lock conflict preserves existing bytes");

    window.bar.SaveFavorite(FavoriteChange::Add, addition);
    window.Reload();
    window.Refresh();
    Favorites store;
    std::vector<Favorite> items;
    Check(SUCCEEDED(store.Initialize()) && store.Load(items) == S_OK && items.size() == 3 &&
        std::ranges::count(items, addition.path, &Favorite::path) == 1 &&
        window.ButtonNamed(L"Alpha") && window.ButtonNamed(L"Gamma") && window.ButtonNamed(L"Recovered"),
        "B54-F07 retry commits once while preserving both existing bookmarks");
}

void CheckFolderNames(const fs::path& file)
{
    if (!Check(WriteBytes(file, R"({"version":2,"items":[
        {"id":"first","parentId":"","name":"  Plans ","path":""},
        {"id":"legacy","parentId":"","name":"PLANS","path":""},
        {"id":"group","parentId":"","name":"Group","path":""},
        {"id":"child","parentId":"group","name":"plans","path":""}
    ]})"), "B54-F17 seed historical duplicate folders")) return;

    Favorites store, other;
    std::vector<Favorite> items, otherItems;
    if (!Check(store.Initialize() == S_OK && other.Initialize() == S_OK &&
        store.Load(items) == S_OK && items.size() == 4, "B54-F17 historical duplicates are readable")) return;
    const HRESULT duplicate = HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
    const auto unchanged = [&](FavoriteChange change, const Favorite& item, const char* label,
        BookmarkPosition position = {}) {
        const auto before = ReadBytes(file);
        Check(store.Update(change, item, items, position) == duplicate && ReadBytes(file) == before, label);
    };
    unchanged(FavoriteChange::Add, {L"", L" \tplaNS\t "}, "B54-F17 add rejects trimmed case-insensitive duplicate");
    unchanged(FavoriteChange::Rename, {L"", L"PLANS", L"group"}, "B54-F17 rename rejects sibling duplicate");
    unchanged(FavoriteChange::Move, {L"", L"PLANS", L"legacy", L"group"},
        "B54-F17 moving into a folder rejects duplicate");
    unchanged(FavoriteChange::Move, {L"", L"plans", L"child"}, "B54-F17 moving back to root rejects duplicate",
        {L"first", true});

    Check(store.Update(FavoriteChange::Move, {L"", L"PLANS", L"legacy"}, items, {L"first", false}) == S_OK &&
        items.front().id == L"legacy" && items[1].name == L"  Plans ", "B54-F17 legacy siblings can reorder");
    Check(store.Update(FavoriteChange::Rename, {L"", L" Plans ", L"legacy"}, items) == S_OK &&
        items.front().name == L"Plans", "B54-F17 equivalent rename adds no duplicate");
    Check(store.Update(FavoriteChange::Rename, {L"", L" Current ", L"legacy"}, items) == S_OK &&
        items.front().name == L"Current", "B54-F17 legacy duplicate can be renamed to a free name");
    Check(store.Update(FavoriteChange::Move, {L"", L"Current", L"legacy", L"group"}, items) == S_OK &&
        items.back().parentId == L"group", "B54-F17 move to a group without the name succeeds");
    Check(store.Update(FavoriteChange::Add, {L"", L" Current "}, items) == S_OK &&
        items.back().name == L"Current", "B54-F17 same name across groups is allowed");
    Check(store.Update(FavoriteChange::Add, {L"", L" \t "}, items) == E_INVALIDARG, "B54-F17 blank folder rejected");

    const auto bookmark = Bookmark(L"Current", L"QA-Current");
    Check(store.Update(FavoriteChange::Add, bookmark, items) == S_OK &&
        store.Update(FavoriteChange::Add, bookmark, items) == S_FALSE, "B54-F17 bookmark labels and paths keep prior rules");
    const auto differentPath = Bookmark(L"Current", L"QA-Different");
    Check(store.Update(FavoriteChange::Add, differentPath, items) == S_OK, "B54-F17 ordinary bookmarks may share a label");

    HANDLE lock = CreateFileW((file.parent_path() / L"favorites.lock").c_str(),
        GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (!Check(lock != INVALID_HANDLE_VALUE, "B54-F17 hold independent lock")) return;
    const Favorite pending{L"", L" Revit "};
    Check(store.Update(FavoriteChange::Add, pending, items) == HRESULT_FROM_WIN32(ERROR_BUSY),
        "B54-F17 pending add returns busy");
    CloseHandle(lock);
    Check(other.Update(FavoriteChange::Add, {L"", L"REVIT"}, otherItems) == S_OK,
        "B54-F17 competing writer commits");
    unchanged(FavoriteChange::Add, pending, "B54-F17 retry checks latest names and preserves competing write");

    const Favorite original = items.front();
    Favorite edit = original;
    edit.name = L"New name";
    Favorite concurrent = original;
    concurrent.name = L"Other name";
    Check(other.Update(FavoriteChange::Rename, concurrent, otherItems) == S_OK,
        "B54-F17 competing writer renames by ID");
    const auto before = ReadBytes(file);
    Check(store.Update(FavoriteChange::Rename, edit, items, {}, &original) == HRESULT_FROM_WIN32(ERROR_RETRY) &&
        ReadBytes(file) == before, "B54-F17 stale edit cannot overwrite newer rename");
    Check(std::wstring_view(ExplorerText(L"这里已有同名的书签文件夹。", UiLanguage::English)) ==
        L"A bookmark folder with this name already exists here." &&
        std::wstring_view(ExplorerText(L"这里已有同名的书签文件夹。", UiLanguage::Chinese)) ==
        L"这里已有同名的书签文件夹。", "B54-F17 duplicate message is bilingual");
}

void CheckWindowDiagnostics()
{
    using namespace ExplorerInstallInfo;
    const Registration user{L"current", L"0.1.0-preview.53"};
    const Registration machine{L"shared", ExplorerVersion};
    const auto conflict = Describe(machine.image, user, machine, true, false);
    Check(conflict.find(L"当前窗口运行版本") != std::wstring::npos &&
        conflict.find(user.version) != std::wstring::npos &&
        conflict.find(machine.version) != std::wstring::npos &&
        conflict.find(L"两种安装范围并存") != std::wstring::npos,
        "P57 About differentiates loaded version and both installation scopes");
    const auto stale = Describe(user.image, user, {}, true, true);
    Check(stale.find(L"version mismatch") != std::wstring::npos,
        "P57 About detects differing installed and running versions");
    const auto dialog = Describe(L"test", {L"stale", L"1.0<a href='invalid'>"}, {}, false, true);
    Check(dialog.find(L"Settings module") != std::wstring::npos &&
        dialog.find(L"Loaded in this window") == std::wstring::npos &&
        dialog.find(L"invalid") == std::wstring::npos,
        "P57 About excludes registry markup and never labels tray settings as a loaded bar");

    ExplorerPerformance::SlowEvent slow;
    Check(!slow.Sample(1000, 1099) && slow.Sample(1000, 1100) == 100 &&
        !slow.Sample(2000, 3100) && slow.Sample(6000, 6197) == 197,
        "P57 slow refresh events have a threshold and cooldown");
    const HWND one = reinterpret_cast<HWND>(1);
    const HWND two = reinterpret_cast<HWND>(2);
    ExplorerPerformance::ViewPaint paint;
    paint.Begin(one, 1000);
    paint.Begin(two, 1300);
    paint.Cancel(one);
    Check(!paint.Painted(one, 1500, true) && paint.Painted(two, 1610, true) == 310 &&
        !paint.Painted(two, 1700, true), "P57 first paint matches the new view only once");
    paint.Begin(one, 7000);
    paint.Cancel(one);
    Check(!paint.Painted(one, 7900, true), "P57 cancelled view produces no timing");
    paint.Begin(two, 8000);
    Check(!paint.Painted(two, 8800, false) && !paint.Painted(two, 9000, true),
        "P57 hidden views do not produce false slow navigation samples");
    paint.Begin(two, 9000);
    Check(!paint.Painted(two, 70000, true), "P57 obsolete first paints are ignored");
}

void CheckTemporaryPause()
{
    fixtureAppearance = 0;
    WindowFixture one(0, false);
    WindowFixture two(1, false);
    const RECT original = one.ViewBounds();
    if (!Check(SUCCEEDED(one.Start()) && SUCCEEDED(two.Start()), "P57 prepare pause for two windows")) return;
    const HWND other = two.Window();
    EnableWindow(one.root, FALSE);
    Check(!one.bar.PauseHere() && one.Window() && !GetPropW(one.root, SuppressedProperty),
        "P57 busy window cannot be left suppressed");
    EnableWindow(one.root, TRUE);
    Check(one.bar.PauseHere() && !one.Window() && GetPropW(one.root, SuppressedProperty) == one.root,
        "P57 paused window is detached without automatic reattachment");
    const RECT restored = one.ViewBounds();
    Check(EqualRect(&original, &restored) && two.Window() == other &&
        other && !GetPropW(two.root, SuppressedProperty), "P57 pause restores native view and leaves other window active");
    RemovePropW(one.root, SuppressedProperty);
}

void CheckViewportGeometry()
{
    using namespace ExplorerViewport;
    size_t errors = 0;
    for (int dpi : {96, 115, 120, 144, 168, 192, 216, 240})
        for (int rows : {26, 42, 53, 79})
            for (long statusHeight : {0L, 22L, 36L}) {
                const RECT native{10, 80, 1050, 1000};
                const RECT status{0, 1000 - statusHeight, 1060, 1000};
                const int reservedHeight = MulDiv(rows, dpi, 96);
                const RECT reserved = ReservedBounds(native, reservedHeight,
                    LimitAtStatusBar(native, status, native.bottom));
                const ViewSlot slot{native, reserved, true};
                const RECT restored = NativeBounds(reserved, slot);
                WINDOWPOS same{};
                same.flags = SWP_NOMOVE | SWP_NOSIZE;
                const RECT calculated = ProposedBounds(reserved, same, slot);
                WINDOWPOS resize{};
                resize.flags = SWP_NOMOVE;
                resize.cx = 1040;
                resize.cy = Height(native);
                const RECT resized = ProposedBounds(reserved, resize, slot);
                if (reserved.top != native.top + reservedHeight ||
                    reserved.bottom != native.bottom - statusHeight || !EqualRect(&native, &restored) ||
                    !EqualRect(&native, &calculated) || !EqualRect(&native, &resized)) ++errors;
            }
    Check(errors == 0, "96 viewport combinations reserve and restore native geometry");
}
}

int main()
{
    if (!HasIsolatedQaRoot()) {
        std::fputs("QA requires matching LOCALAPPDATA and LYWINTABS_QA_ROOT in a fresh local directory.\n", stderr);
        return 2;
    }
    const WinRtApartment apartment;
    const INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_WIN95_CLASSES};
    if (!Check(SUCCEEDED(apartment.hr) && InitCommonControlsEx(&controls), "initialize fixture runtime")) return 2;
    WNDCLASSW viewClass{};
    viewClass.lpfnWndProc = DefWindowProcW;
    viewClass.lpszClassName = L"SHELLDLL_DefView";
    viewClass.hInstance = GetModuleHandleW(nullptr);
    if (!Check(RegisterClassW(&viewClass) != 0, "register mock file view class")) return 2;

    const fs::path file = fs::path(_wgetenv(L"LYWINTABS_QA_ROOT")) / L"LYwintabs" / L"favorites.json";
    CheckIdleRefresh();
    CheckBackgroundTransfer();
    CheckHiddenWin11();
    CheckBookmarkBinding(file);
    CheckCorruptBookmarks(file);
    CheckLockContention(file);
    CheckFolderNames(file);
    CheckViewportGeometry();
    CheckWindowDiagnostics();
    CheckTemporaryPause();
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
