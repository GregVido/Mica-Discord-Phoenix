#pragma once

#include <windows.h>
#include <chrono>
#include <climits>

namespace mica {

inline constexpr UINT GpuiForceFrame = WM_USER + 5;

// Coalescing pending requests keeps the highest priority, including a preview
// that needs to be retried if interaction starts before the worker runs.
enum class PaintRequest { None, Frame, Animation, Preview };

// A single incomplete scene can otherwise stop both animation and redraws.
// Retry a lost Home at idle, then invalidate cached tiles once if needed.
// A hidden or scrolled-away button never starts a continuous repaint loop.
struct HomeRecovery {
    using Time = std::chrono::steady_clock::time_point;
    Time next{};
    unsigned remaining{};

    void Observe(bool wasVisible, bool visible, Time now)
    {
        if (visible) {
            remaining = 0;
        } else if (wasVisible) {
            remaining = 2;
            next = now + std::chrono::milliseconds(200);
        }
    }

    bool Due(Time now) const { return remaining && now >= next; }

    PaintRequest Take(Time now)
    {
        if (!Due(now)) return PaintRequest::None;
        next = now + std::chrono::milliseconds(650);
        return --remaining ? PaintRequest::Animation : PaintRequest::Preview;
    }
};

inline bool CanRefreshTiles(HWND window)
{
    GUITHREADINFO gui{sizeof(gui)};
    auto const thread = GetWindowThreadProcessId(window, nullptr);
    if (!thread || !GetGUIThreadInfo(thread, &gui) || gui.hwndCapture ||
        (gui.flags & (GUI_INMOVESIZE | GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE))) return false;

    POINT cursor{};
    if (!GetCursorPos(&cursor)) return false;
    bool const overWindow = GetAncestor(WindowFromPoint(cursor), GA_ROOT) == window;
    if (overWindow) {
        // Cover the server rail and its edge even before the tooltip is drawn.
        if (!ScreenToClient(window, &cursor) || cursor.x <= MulDiv(88, GetDpiForWindow(window), 96)) return false;
    }
    if (overWindow || GetForegroundWindow() == window) {
        // Bridge the interval between a right click and the first popup frame.
        // No key or button data is needed.
        LASTINPUTINFO input{sizeof(input)};
        if (!GetLastInputInfo(&input) || GetTickCount() - input.dwTime < 400) return false;
    }
    return true;
}

inline bool RefreshCachedTiles(HWND window)
{
    // On idle Phoenix windows a paint alone reuses cached tiles. Only
    // invalidate this cache after checking for interaction on the worker.
    RECT client{};
    if (!GetClientRect(window, &client) || client.right <= 1 || client.bottom <= 1 ||
        client.right > USHRT_MAX || client.bottom > USHRT_MAX) return false;
    auto const state = IsZoomed(window) ? SIZE_MAXIMIZED : SIZE_RESTORED;
    if (!PostMessageW(window, WM_SIZE, state, MAKELPARAM(client.right - 1, client.bottom))) return false;
    return PostMessageW(window, WM_SIZE, state, MAKELPARAM(client.right, client.bottom)) != FALSE;
}

inline bool RequestRepaint(HWND window, PaintRequest request, bool popupVisible)
{
    if (request == PaintRequest::None || IsIconic(window)) return false;
    // Hover may have started since the render thread queued this request.
    // Leave popup painting to Discord until its own interaction finishes.
    if (request == PaintRequest::Animation || request == PaintRequest::Preview) {
        if (popupVisible || !CanRefreshTiles(window)) return false;
    }
    if (request == PaintRequest::Preview && !RefreshCachedTiles(window)) return false;
    if (!PostMessageW(window, GpuiForceFrame, 0, 0)) return false;
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_INTERNALPAINT | RDW_NOERASE);
    return true;
}

}
