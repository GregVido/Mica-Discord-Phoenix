#pragma once

#include <windows.h>
#include <climits>

namespace mica {

inline constexpr UINT GpuiForceFrame = WM_USER + 5;

// Coalescing pending requests keeps the highest priority, including a preview
// that needs to be retried if interaction starts before the worker runs.
enum class PaintRequest { None, Frame, Animation, Preview };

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
    // Resizing the swap chain between Home frames can leave a black frame
    // when a tooltip fades. Only an explicit theme edit needs a tile reset.
    bool const complete = request != PaintRequest::Preview ||
                          (!popupVisible && CanRefreshTiles(window) && RefreshCachedTiles(window));
    PostMessageW(window, GpuiForceFrame, 0, 0);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_INTERNALPAINT | RDW_NOERASE);
    return complete;
}

}
