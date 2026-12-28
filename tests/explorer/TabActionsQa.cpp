#include "IsolatedProfile.h"
#include <shlobj.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>

#define private public
#include "FolderTabs.h"
#undef private

BOOL WINAPI FixtureTrackPopupMenu(HMENU, UINT, int, int, int, HWND, const RECT*);
unsigned shellComparisons = 0;
unsigned labelReads = 0;
BOOL WINAPI FixtureEqual(PCIDLIST_ABSOLUTE left, PCIDLIST_ABSOLUTE right)
{
    ++shellComparisons;
    return ILIsEqual(left, right);
}
HRESULT WINAPI FixtureLabel(PCIDLIST_ABSOLUTE folder, SIGDN kind, PWSTR* text)
{
    ++labelReads;
    return SHGetNameFromIDList(folder, kind, text);
}
#define TrackPopupMenu FixtureTrackPopupMenu
#define ILIsEqual FixtureEqual
#define SHGetNameFromIDList FixtureLabel
#include "FolderTabs.cpp"
#undef SHGetNameFromIDList
#undef ILIsEqual
#undef TrackPopupMenu

using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

class FixtureView final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IShellView, IFolderView, IPersistFolder2> {
public:
    FolderId current;
    unsigned folderViewQueries = 0;
    unsigned folderReads = 0;
    std::function<void()> duringFolderRead;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override
    {
        if (iid == __uuidof(IFolderView)) ++folderViewQueries;
        return RuntimeClass::QueryInterface(iid, result);
    }

    HRESULT STDMETHODCALLTYPE GetFolder(REFIID id, void** result) override { return QueryInterface(id, result); }
    HRESULT STDMETHODCALLTYPE GetCurFolder(PIDLIST_ABSOLUTE* result) override
    {
        ++folderReads;
        *result = ILCloneFull(current.get());
        if (auto callback = std::move(duringFolderRead)) callback();
        return *result ? S_OK : E_OUTOFMEMORY;
    }

    HRESULT STDMETHODCALLTYPE GetClassID(CLSID*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Initialize(PCIDLIST_ABSOLUTE) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetWindow(HWND*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ContextSensitiveHelp(BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE TranslateAccelerator(MSG*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnableModeless(BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE UIActivate(UINT) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Refresh() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateViewWindow(IShellView*, LPCFOLDERSETTINGS, IShellBrowser*, RECT*, HWND*) override
    { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DestroyViewWindow() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetCurrentInfo(LPFOLDERSETTINGS) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE AddPropertySheetPages(DWORD, LPFNSVADDPROPSHEETPAGE, LPARAM) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SaveViewState() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SelectItem(PCUITEMID_CHILD, SVSIF) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetItemObject(UINT, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetCurrentViewMode(UINT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetCurrentViewMode(UINT) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Item(int, PITEMID_CHILD*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ItemCount(UINT, int*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Items(UINT, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetSelectionMarkedItem(int*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFocusedItem(int*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetItemPosition(PCUITEMID_CHILD, POINT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetSpacing(POINT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDefaultSpacing(POINT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetAutoArrange() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SelectItem(int, DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SelectAndPositionItems(UINT, PCUITEMID_CHILD_ARRAY, POINT*, DWORD) override
    { return E_NOTIMPL; }
};

class FixtureBrowser final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IShellBrowser> {
public:
    ComPtr<FixtureView> view = Make<FixtureView>();
    FolderId request;
    HRESULT browseResult = S_OK;
    unsigned calls = 0;
    bool viewAvailable = true;

    HRESULT STDMETHODCALLTYPE BrowseObject(PCUIDLIST_RELATIVE target, UINT flags) override
    {
        ++calls;
        if (!(flags & SBSP_SAMEBROWSER) || (flags & (SBSP_RELATIVE | SBSP_PARENT))) return E_INVALIDARG;
        if (FAILED(browseResult)) return browseResult;
        request.reset(ILCloneFull(reinterpret_cast<PCIDLIST_ABSOLUTE>(target)));
        return request ? S_OK : E_OUTOFMEMORY;
    }

    HRESULT STDMETHODCALLTYPE QueryActiveShellView(IShellView** result) override
    {
        if (!viewAvailable) {
            *result = nullptr;
            return E_FAIL;
        }
        return view->QueryInterface(IID_PPV_ARGS(result));
    }
    HRESULT STDMETHODCALLTYPE GetWindow(HWND*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ContextSensitiveHelp(BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE InsertMenusSB(HMENU, LPOLEMENUGROUPWIDTHS) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetMenuSB(HMENU, HOLEMENU, HWND) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE RemoveMenusSB(HMENU) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetStatusTextSB(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnableModelessSB(BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE TranslateAcceleratorSB(MSG*, WORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetViewStateStream(DWORD, IStream**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetControlWindow(UINT, HWND*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SendControlMsg(UINT, UINT, WPARAM, LPARAM, LRESULT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE OnViewWindowActive(IShellView*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetToolbarItems(LPTBBUTTONSB, UINT, UINT) override { return E_NOTIMPL; }
};

void Check(bool result, const char* text)
{
    if (!result) {
        std::fprintf(stderr, "FAIL %s\n", text);
        std::exit(EXIT_FAILURE);
    }
    std::printf("PASS %s\n", text);
}

UINT menuChoice = 0;
std::array<UINT, ReopenCommand + 1> lastMenuState{};
BOOL WINAPI FixtureTrackPopupMenu(HMENU menu, UINT, int, int, int, HWND, const RECT*)
{
    for (UINT id = DuplicateCommand; id <= ReopenCommand; ++id)
        lastMenuState[id] = GetMenuState(menu, id, MF_BYCOMMAND);
    const UINT state = menuChoice ? lastMenuState[menuChoice] : static_cast<UINT>(-1);
    return state == static_cast<UINT>(-1) || (state & (MF_GRAYED | MF_DISABLED)) ? 0 : menuChoice;
}

struct Fixture {
    FolderTabs tabs;
    ComPtr<FixtureBrowser> browser = Make<FixtureBrowser>();
    HWND root = CreateWindowExW(0, L"Static", L"", WS_POPUP, 0, 0, 800, 200,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    HWND strip = CreateWindowExW(0, L"Static", L"", WS_CHILD | WS_VISIBLE, 0, 0, 800, 42,
        root, nullptr, GetModuleHandleW(nullptr), nullptr);

    Fixture()
    {
        Check(browser && browser->view && root && strip && tabs.Initialize(strip, root, false), "initialize fixture");
        tabs.SetBrowser(browser.Get());
        tabs.Layout(800, 42, 96);
    }

    ~Fixture() { DestroyWindow(root); }

    void Add(REFKNOWNFOLDERID id)
    {
        PIDLIST_ABSOLUTE item = nullptr;
        const HRESULT found = SHGetKnownFolderIDList(id, KF_FLAG_DONT_VERIFY, nullptr, &item);
        if (FAILED(found) || !item || !tabs.Insert(FolderId(item), tabs.tabs_.size()))
            Check(false, "insert a valid Shell folder");
    }

    void ActivateNative(size_t index)
    {
        tabs.active_ = index;
        browser->view->current.reset(ILCloneFull(tabs.tabs_[index].folder.get()));
    }

    void Complete()
    {
        if (!browser->request || !tabs.pending_) Check(false, "Shell has one pending browse");
        browser->view->current = std::move(browser->request);
        tabs.Observe();
    }

    void Menu(HWND source, UINT command)
    {
        menuChoice = command;
        if (!tabs.ContextMenu(source, 0)) Check(false, "tab context menu handles valid source");
    }
};

unsigned timeoutFailures = 0;
void CheckTimeout(bool result, const char* scenario)
{
    std::printf("%s B54-F03 %s\n", result ? "PASS" : "FAIL", scenario);
    if (!result) ++timeoutFailures;
}

void CheckExpiredBatchClose(bool lateArrival)
{
    Fixture f;
    f.Add(FOLDERID_Profile);
    f.Add(FOLDERID_Windows);
    f.ActivateNative(0);
    f.Menu(f.tabs.tabs_[1].select, CloseOthersCommand);
    Check(f.browser->calls == 1 && f.browser->request && f.tabs.pending_,
        "B54-F03 browse started before expiry");
    // Keep a deterministic deadline while exercising the real observation callback.
    f.tabs.pending_->deadline = 0;
    if (lateArrival) {
        f.browser->view->current = std::move(f.browser->request);
    } else {
        f.browser->viewAvailable = false;
    }
    f.tabs.Observe();
    CheckTimeout(f.tabs.tabs_.size() == 2 && f.tabs.recentlyClosed_.empty(),
        lateArrival ? "late arrival leaves both tabs open" : "unavailable view leaves both tabs open");
    CheckTimeout(!f.tabs.pending_,
        lateArrival ? "late arrival clears the expired action" : "unavailable view clears the expired action");

    if (!lateArrival) {
        f.browser->viewAvailable = true;
        f.browser->request.reset();
        if (f.tabs.tabs_.size() != 2) return;
        f.Menu(f.tabs.tabs_[1].select, CloseOthersCommand);
        const bool retried = f.browser->calls == 2 && f.browser->request && f.tabs.pending_;
        CheckTimeout(retried, "a new command can browse again after expiry");
        if (retried) {
            f.Complete();
            CheckTimeout(f.tabs.tabs_.size() == 1 && f.tabs.recentlyClosed_.size() == 1,
                "fresh timely navigation commits only the retried command");
        }
    }
}

void CheckObservationQueries()
{
    Fixture f;
    f.Add(FOLDERID_Windows);
    f.Add(FOLDERID_ComputerFolder);
    f.ActivateNative(0);
    shellComparisons = labelReads = 0;
    constexpr unsigned samples = 32;
    for (unsigned i = 0; i < samples; ++i) f.tabs.Observe();
    auto& view = *f.browser->view.Get();
    std::printf("INFO %u idle observations: %u folder reads, %u IFolderView queries, %u Shell comparisons, %u label reads\n",
        samples, view.folderReads, view.folderViewQueries, shellComparisons, labelReads);
    Check(view.folderReads == samples && view.folderViewQueries == 1 && shellComparisons == 0 && labelReads == 0,
        "idle observation reuses view interface and preserves fresh folder reads");

    view.current.reset(ILCloneFull(f.tabs.tabs_[1].folder.get()));
    f.tabs.Observe();
    Check(ILIsEqual(f.tabs.tabs_[0].folder.get(), view.current.get()) && labelReads == 1 && shellComparisons == 1,
        "in-place navigation is detected on the next observation and refreshes the label");
    f.tabs.Observe();
    Check(labelReads == 1 && shellComparisons == 1, "same folder does not repeat metadata queries");

    f.browser->view = Make<FixtureView>();
    f.browser->view->current.reset(ILCloneFull(f.tabs.tabs_[0].folder.get()));
    f.tabs.Observe();
    Check(f.browser->view->folderViewQueries == 1 && f.browser->view->folderReads == 1,
        "replacement view gets its own interface");
    f.tabs.SetBrowser(nullptr);
    f.tabs.SetBrowser(f.browser.Get());
    f.tabs.Observe();
    Check(f.browser->view->folderViewQueries == 2, "browser detach invalidates cached interface");
}

void CheckReentrantObservation()
{
    Fixture f;
    f.Add(FOLDERID_ComputerFolder);
    f.Add(FOLDERID_Windows);
    f.Add(FOLDERID_ProgramFiles);
    f.ActivateNative(0);
    auto& tabs = f.tabs;
    auto& view = *f.browser->view.Get();
    const FolderId destination(ILCloneFull(tabs.tabs_[1].folder.get()));
    view.duringFolderRead = [&] {
        view.current.reset(ILCloneFull(destination.get()));
        tabs.Observe();
    };
    tabs.Observe();
    Check(ILIsEqual(tabs.tabs_[0].folder.get(), destination.get()),
        "a reentrant observation wins over an older folder read");

    tabs.CloseTabs(2, false);
    Check(tabs.pending_ && f.browser->request, "batch close waits for a new folder read");
    view.duringFolderRead = [&] { tabs.pending_->deadline = 0; };
    f.Complete();
    Check(!tabs.pending_ && tabs.tabs_.size() == 3 && tabs.recentlyClosed_.empty(),
        "expiry during a matching folder read does not close tabs");
}

int main()
{
    if (!HasIsolatedQaRoot()) {
        std::fputs("QA requires matching LOCALAPPDATA and LYWINTABS_QA_ROOT in a fresh local directory.\n", stderr);
        return 2;
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return EXIT_FAILURE;
    const INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_WIN95_CLASSES};
    if (!InitCommonControlsEx(&controls)) return EXIT_FAILURE;
    {
        Fixture f;
        f.Add(FOLDERID_Profile);
        f.Add(FOLDERID_Windows);
        f.Add(FOLDERID_ProgramFiles);
        f.ActivateNative(0);
        auto& tabs = f.tabs;
        const FolderId profile(ILCloneFull(tabs.tabs_[0].folder.get()));
        const FolderId windows(ILCloneFull(tabs.tabs_[1].folder.get()));
        const FolderId programFiles(ILCloneFull(tabs.tabs_[2].folder.get()));

        f.Menu(tabs.tabs_[2].close, 0);
        Check(lastMenuState[CloseRightCommand] & MF_GRAYED, "rightmost tab cannot close tabs to its right");
        Check(lastMenuState[ReopenCommand] & MF_GRAYED, "reopen is disabled for empty history");

        f.Menu(tabs.tabs_[1].select, CloseRightCommand);
        Check(tabs.tabs_.size() == 2 && tabs.active_ == 0 && f.browser->calls == 0,
            "close-right keeps active tab when it is left of menu target");
        Check(tabs.recentlyClosed_.size() == 1, "batch close records removed folder");

        f.Menu(tabs.tabs_[1].select, CloseOthersCommand);
        Check(tabs.tabs_.size() == 2 && tabs.pending_, "inactive keep-tab is navigated before any other tab is closed");
        f.Complete();
        Check(tabs.tabs_.size() == 1 && tabs.active_ == 0 && ILIsEqual(tabs.tabs_[0].folder.get(), windows.get()),
            "successful navigation closes every tab except the selected keep-tab");

        f.Menu(f.strip, ReopenCommand);
        Check(tabs.tabs_.size() == 2 && tabs.pending_ && tabs.recentlyClosed_.size() == 2,
            "blank-strip reopen leaves history entry until Shell confirms navigation");
        f.Complete();
        Check(tabs.active_ == 1 && tabs.recentlyClosed_.size() == 1 && ILIsEqual(tabs.tabs_[1].folder.get(), profile.get()),
            "reopen selects the last closed directory");

        f.browser->browseResult = E_ACCESSDENIED;
        f.Menu(f.strip, ReopenCommand);
        Check(tabs.active_ == 1 && tabs.tabs_.size() == 2 && tabs.recentlyClosed_.size() == 1 && !tabs.pending_,
            "reopen failure preserves current tab and retry record");
        MSG notice{};
        Check(PeekMessageW(&notice, tabs.add_, RestoreFailedMessage, RestoreFailedMessage, PM_REMOVE) == TRUE,
            "reopen failure queues a deferred notice");

        f.Menu(tabs.tabs_[0].select, CloseRightCommand);
        Check(tabs.active_ == 1 && tabs.tabs_.size() == 2 && tabs.recentlyClosed_.size() == 1 && !tabs.pending_,
            "failed navigation to keep-tab cancels batch close");

        f.browser->browseResult = S_OK;
        tabs.ReopenTab();
        Check(tabs.pending_.has_value(), "reopen can be retried");
        tabs.pending_->deadline = 0;
        f.browser->request.reset();
        tabs.Observe();
        Check(tabs.active_ == 1 && tabs.tabs_.size() == 2 && tabs.recentlyClosed_.size() == 1 && !tabs.pending_,
            "timed-out reopen cancels speculative tab without dropping history");
        PeekMessageW(&notice, tabs.add_, RestoreFailedMessage, RestoreFailedMessage, PM_REMOVE);

        tabs.ReopenTab();
        f.Complete();
        Check(tabs.active_ == 2 && tabs.recentlyClosed_.empty() && ILIsEqual(tabs.tabs_[2].folder.get(), programFiles.get()),
            "remaining older folder is retried and reopened");
        f.Menu(tabs.tabs_[0].select, CloseRightCommand);
        Check(tabs.pending_ && tabs.tabs_.size() == 3, "close-right waits to select target when current is to right");
        f.Complete();
        Check(tabs.active_ == 0 && tabs.tabs_.size() == 1 && tabs.recentlyClosed_.size() == 2,
            "close-right removes the two right tabs after navigation");
        tabs.CloseTab(0);
        Check(PeekMessageW(&notice, f.root, WM_CLOSE, WM_CLOSE, PM_REMOVE) == TRUE, "last tab still closes its window");
    }
    {
        Fixture f;
        f.Add(FOLDERID_Windows);
        f.ActivateNative(0);
        for (size_t i = 0; i < ClosedTabLimit + 2; ++i) {
            f.Add(FOLDERID_Windows);
            f.tabs.CloseTab(1);
        }
        Check(f.tabs.recentlyClosed_.size() == ClosedTabLimit, "recently closed history is capped");
        const unsigned calls = f.browser->calls;
        f.tabs.ReopenTab();
        Check(f.tabs.tabs_.size() == 2 && f.tabs.active_ == 1 && f.browser->calls == calls &&
            f.tabs.recentlyClosed_.size() == ClosedTabLimit - 1, "same-folder reopen creates a separate tab without browsing");
        Fixture other;
        Check(other.tabs.recentlyClosed_.empty(), "history is scoped to one window");
    }
    CheckExpiredBatchClose(false);
    CheckExpiredBatchClose(true);
    CheckObservationQueries();
    CheckReentrantObservation();
    CoUninitialize();
    return timeoutFailures ? EXIT_FAILURE : EXIT_SUCCESS;
}
