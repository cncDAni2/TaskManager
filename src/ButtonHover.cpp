#include "ButtonHover.h"
#include "Drawing.h"
#include <commctrl.h>

namespace ButtonHover {
namespace {
HWND g_hot = nullptr;

LRESULT CALLBACK HoverProc(HWND button, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR) {
    if (message == WM_MOUSEMOVE && g_hot != button) {
        TRACKMOUSEEVENT track{ sizeof(track), TME_LEAVE, button, 0 };
        if (TrackMouseEvent(&track)) {
            if (g_hot) InvalidateRect(g_hot, nullptr, FALSE); // Its leave message may come later.
            g_hot = button;
            InvalidateRect(button, nullptr, FALSE);
        }
    } else if (message == WM_MOUSELEAVE && g_hot == button) {
        g_hot = nullptr;
        InvalidateRect(button, nullptr, FALSE);
    } else if (message == WM_NCDESTROY) {
        if (g_hot == button) g_hot = nullptr;
        RemoveWindowSubclass(button, HoverProc, id);
    }
    return DefSubclassProc(button, message, wParam, lParam);
}

COLORREF HoverShade(COLORREF fill) {
    const bool light = GetRValue(fill) + GetGValue(fill) + GetBValue(fill) > 3 * 160;
    return MixColors(fill, light ? RGB(71, 85, 105) : RGB(255, 255, 255), 18);
}
}

COLORREF DrawFrame(const DRAWITEMSTRUCT* item, COLORREF fill, COLORREF border, int radius, int flatSides) {
    HWND button = item->hwndItem;
    if (button && !GetWindowSubclass(button, HoverProc, 1, nullptr)) SetWindowSubclass(button, HoverProc, 1, 0);
    if (button && button == g_hot) fill = HoverShade(fill);
    if (flatSides == FLAT_NONE) {
        FillRoundRect(item->hDC, item->rcItem, fill, border, radius);
        return fill;
    }
    // The rounded shape reaches past the flat side, which the clip cuts off straight.
    RECT shape = item->rcItem;
    if (flatSides & FLAT_LEFT) shape.left -= radius + 1;
    if (flatSides & FLAT_RIGHT) shape.right += radius + 1;
    const int saved = SaveDC(item->hDC);
    IntersectClipRect(item->hDC, item->rcItem.left, item->rcItem.top, item->rcItem.right, item->rcItem.bottom);
    FillRoundRect(item->hDC, shape, fill, border, radius);
    RestoreDC(item->hDC, saved);
    return fill;
}
}
