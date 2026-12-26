#pragma once

#include <windows.h>

namespace ExplorerViewport {

struct ViewSlot {
    RECT native{};
    RECT reserved{};
    bool applied = false;
};

inline LONG Height(const RECT& rect)
{
    return rect.bottom - rect.top;
}

inline RECT NativeBounds(RECT current, const ViewSlot& slot)
{
    if (slot.applied && current.top == slot.reserved.top) {
        current.top = slot.native.top;
        if (current.bottom == slot.reserved.bottom) current.bottom = slot.native.bottom;
    }
    return current;
}

inline RECT ProposedBounds(const RECT& current, const WINDOWPOS& position, const ViewSlot& slot)
{
    const bool moves = !(position.flags & SWP_NOMOVE);
    const bool sizes = !(position.flags & SWP_NOSIZE);
    const LONG left = moves ? position.x : current.left;
    const LONG y = moves ? position.y : current.top;
    const LONG width = sizes ? position.cx : current.right - current.left;
    const bool keepsInsetTop = slot.applied && y == slot.reserved.top;
    const LONG top = keepsInsetTop ? slot.native.top : y;
    LONG bottom = top + Height(NativeBounds(current, slot));
    if (sizes) {
        // An unchanged inset origin can accompany either a native height or an already inset height.
        if (keepsInsetTop && (position.cy == Height(slot.reserved) || position.cy == Height(slot.native)))
            bottom = slot.native.bottom;
        else
            bottom = y + position.cy;
    }
    return {left, top, left + width, bottom};
}

inline LONG LimitAtStatusBar(const RECT& view, const RECT& status, LONG bottom)
{
    if (status.left < view.right && status.right > view.left && status.top > view.top && status.top < bottom)
        return status.top;
    return bottom;
}

inline RECT ReservedBounds(RECT native, int rowsHeight, LONG usableBottom)
{
    native.top += rowsHeight;
    if (native.bottom > usableBottom) native.bottom = usableBottom;
    return native;
}

inline void ApplyBounds(const RECT& current, const RECT& desired, WINDOWPOS& position)
{
    const bool moves = !(position.flags & SWP_NOMOVE);
    const bool sizes = !(position.flags & SWP_NOSIZE);
    if ((moves ? position.x : current.left) != desired.left ||
        (moves ? position.y : current.top) != desired.top) {
        position.x = desired.left;
        position.y = desired.top;
        position.flags &= ~SWP_NOMOVE;
    }
    const LONG width = desired.right - desired.left;
    const LONG height = Height(desired);
    if ((sizes ? position.cx : current.right - current.left) != width ||
        (sizes ? position.cy : Height(current)) != height) {
        position.cx = width;
        position.cy = height;
        position.flags &= ~SWP_NOSIZE;
    }
}

}
