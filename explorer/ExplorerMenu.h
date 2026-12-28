#pragma once

#include "RuntimeLog.h"

#include <commctrl.h>
#include <atomic>
#include <new>

namespace ExplorerMenu {

inline std::atomic<unsigned> pendingTraces = 0;
inline thread_local unsigned dispatchDepth = 0;

struct Trace {
    const char* event;
    DWORD code;
    SYSTEMTIME time;
    HMODULE module;
};

inline void CALLBACK WriteTrace(PTP_CALLBACK_INSTANCE callback, void* context) noexcept
{
    const auto* trace = static_cast<const Trace*>(context);
    FreeLibraryWhenCallbackReturns(callback, trace->module);
    RecordDiagnostic(DiagnosticSource::Explorer, trace->event, trace->code, &trace->time, 250);
    delete trace;
    pendingTraces.fetch_sub(1, std::memory_order_relaxed);
}

// Event names have static lifetime. Keep all disk I/O off the Explorer thread.
inline void QueueTrace(const char* event, DWORD code = GetCurrentThreadId()) noexcept
{
    // The UI thread must never wait for the diagnostic file, even at menu entry.
    if (pendingTraces.fetch_add(1, std::memory_order_relaxed) >= 32) {
        pendingTraces.fetch_sub(1, std::memory_order_relaxed);
        return;
    }
    auto* trace = new (std::nothrow) Trace{event, code, {}, nullptr};
    if (trace && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            reinterpret_cast<LPCWSTR>(&pendingTraces), &trace->module)) {
        GetSystemTime(&trace->time);
        if (TrySubmitThreadpoolCallback(WriteTrace, trace, nullptr)) return;
        FreeLibrary(trace->module);
    }
    delete trace;
    pendingTraces.fetch_sub(1, std::memory_order_relaxed);
}

class Dispatch final {
public:
    Dispatch(const char* enter, const char* leave) noexcept : leave_(leave)
    {
        ++dispatchDepth;
        QueueTrace(enter);
    }
    ~Dispatch()
    {
        --dispatchDepth;
        QueueTrace(leave_);
    }

    Dispatch(const Dispatch&) = delete;
    Dispatch& operator=(const Dispatch&) = delete;

private:
    const char* leave_;
};

inline bool Active() noexcept
{
    if (dispatchDepth) return true;
    GUITHREADINFO info{sizeof(info)};
    constexpr DWORD menuFlags = GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE;
    return GetGUIThreadInfo(GetCurrentThreadId(), &info) && (info.flags & menuFlags);
}

class FileViewContext final {
public:
    void Observe(UINT message, ULONGLONG now) noexcept
    {
        const char* event = message == WM_CONTEXTMENU ? "file_view_context_received" :
            message == WM_RBUTTONUP ? "file_view_right_released" : nullptr;
        if (!event) return;
        deferUntil_ = now + 500;
        QueueTrace(event);
    }

    bool DefersRefresh(ULONGLONG now) const noexcept { return now < deferUntil_; }

private:
    ULONGLONG deferUntil_ = 0;
};

inline LRESULT ForwardNativeContextMenu(HWND window, WPARAM source, LPARAM point)
{
    if (dispatchDepth) return DefSubclassProc(window, WM_CONTEXTMENU, source, point);
    const Dispatch menu("native_context_begin", "native_context_returned");
    return DefSubclassProc(window, WM_CONTEXTMENU, source, point);
}

} // namespace ExplorerMenu
