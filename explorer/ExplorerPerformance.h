#pragma once

#include "ExplorerMenu.h"

namespace ExplorerPerformance {

// Coarse wall time, not CPU time. No path, item, window handle or input is recorded.
inline constexpr ULONGLONG SlowThresholdMs = 100;
inline constexpr ULONGLONG CooldownMs = 5000;

struct SlowEvent {
    ULONGLONG nextReport = 0;

    DWORD Sample(ULONGLONG start, ULONGLONG now) noexcept
    {
        if (now < start || now - start < SlowThresholdMs || now < nextReport) return 0;
        nextReport = now + CooldownMs;
        const ULONGLONG delta = now - start;
        return delta <= MAXDWORD ? static_cast<DWORD>(delta) : MAXDWORD;
    }

    void Report(const char* event, ULONGLONG start) noexcept
    {
        if (const auto elapsed = Sample(start, GetTickCount64()))
            ExplorerMenu::QueueTrace(event, elapsed);
    }
};

// A new DefView is a useful marker, but first paint does not mean enumeration
// has finished. Do not attribute a hidden tab's idle time to navigation.
class ViewPaint {
public:
    void Begin(HWND window, ULONGLONG now) noexcept
    {
        view_ = window;
        start_ = now;
    }

    void Cancel(HWND window) noexcept
    {
        if (window == view_) view_ = nullptr;
    }

    DWORD Painted(HWND window, ULONGLONG now, bool visible) noexcept
    {
        if (!window || window != view_) return 0;
        view_ = nullptr;
        if (!visible || now < start_ || now - start_ > 60000) return 0;
        return reports_.Sample(start_, now);
    }

    bool Pending(HWND window) const noexcept { return view_ && window == view_; }

private:
    HWND view_ = nullptr;
    ULONGLONG start_ = 0;
    SlowEvent reports_;
};

} // namespace ExplorerPerformance
