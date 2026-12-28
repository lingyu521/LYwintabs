#pragma once

#include <shlobj.h>
#include <wrl/client.h>

#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

struct ShellMemory {
    void operator()(void* pointer) const noexcept { CoTaskMemFree(pointer); }
};

using FolderId = std::unique_ptr<std::remove_pointer_t<PIDLIST_ABSOLUTE>, ShellMemory>;

HRESULT ReadCurrentFolder(IShellView& view, FolderId& id);
bool SameFolderIdentity(PCIDLIST_ABSOLUTE left, PCIDLIST_ABSOLUTE right);

struct TabPalette {
    COLORREF surface;
    COLORREF inactive;
    COLORREF selected;
    COLORREF hover;
    COLORREF pressed;
    COLORREF text;
    COLORREF selectedText;
    COLORREF selectedBorder;
    bool highContrast = false;
};

class FolderTabs {
public:
    bool Initialize(HWND container, HWND root, bool dark);
    ~FolderTabs();
    void SetBrowser(IShellBrowser* browser);
    bool HasBrowser() const { return browser_ != nullptr; }
    bool NeedsImmediateObservation() const { return pending_.has_value() || tabs_.empty(); }
    void ExpireNavigation();
    void Observe();
    void SetFont(HFONT font);
    void SetLayoutOptions(int leadingWidthDip, int topPaddingDip);
    void Layout(int width, int height, UINT dpi);
    bool Command(HWND source);
    bool ContextMenu(HWND source, LPARAM point);
    bool Notify(NMHDR& message);
    bool OpenFolderInBackground(const wchar_t* path);
    bool Draw(const DRAWITEMSTRUCT& item) const;
    void DrawActiveTabCorners(HDC dc) const;
    void SetColors(bool dark);
    TabPalette Colors() const;

private:
    struct Tab {
        FolderId folder;
        std::wstring title;
        HWND select;
        HWND close;
    };

    enum class Action { Select, CloseActive, CloseOthers, CloseRight, OpenNew, Reopen };

    struct Navigation {
        size_t destination;
        ULONGLONG deadline;
        Action action;
    };

    struct Drag {
        HWND label;
        LONG startX;
        HWND target = nullptr;
        bool started = false;
        bool afterTarget = false;
    };

    bool Insert(FolderId folder, size_t position);
    void Activate(size_t destination, Action action = Action::Select);
    void NewTab();
    void Duplicate(size_t index);
    void CloseTab(size_t index);
    void CloseTabs(size_t keep, bool rightOnly);
    void RemoveTabs(size_t keep, bool rightOnly);
    void RememberAndRemove(size_t index);
    void ReopenTab();
    void Remove(size_t index);
    void Commit(size_t destination, Action action);
    void CancelNavigation(Navigation navigation);
    void ShowAllTabs();
    HWND Button(const wchar_t* label);
    HFONT Font() const;
    static LRESULT CALLBACK TabButtonProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
        UINT_PTR, DWORD_PTR context);
    bool UpdateDrag(HWND window, LPARAM pointer);
    void FinishDrag(bool drop);
    void InvalidateTab(HWND label) const;
    void InvalidateCorners() const;
    void SetHoveredControl(HWND control);

    Microsoft::WRL::ComPtr<IShellBrowser> browser_;
    Microsoft::WRL::ComPtr<IShellView> observedView_;
    Microsoft::WRL::ComPtr<IFolderView> observedFolderView_;
    ULONGLONG observationSerial_ = 0;
    std::vector<Tab> tabs_;
    std::vector<FolderId> recentlyClosed_;
    std::optional<Navigation> pending_;
    ULONGLONG navigationSerial_ = 0;
    std::optional<Drag> drag_;
    HWND parent_ = nullptr;
    HWND root_ = nullptr;
    HWND add_ = nullptr;
    HWND more_ = nullptr;
    HWND tooltip_ = nullptr;
    HWND hovered_ = nullptr;
    HFONT font_ = nullptr;
    HFONT addGlyphFont_ = nullptr;
    HFONT closeGlyphFont_ = nullptr;
    std::wstring tooltipText_;
    size_t active_ = 0;
    int width_ = 0;
    int height_ = 0;
    int leadingWidthDip_ = 0;
    int topPaddingDip_ = 5;
    UINT dpi_ = 96;
    bool dark_ = false;
    bool touch_ = false;
};
