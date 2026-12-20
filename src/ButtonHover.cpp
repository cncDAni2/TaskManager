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
}

void Attach(HWND button) {
    if (button) SetWindowSubclass(button, HoverProc, 1, 0);
}

COLORREF Background(HWND button, COLORREF background) {
    if (!button || button != g_hot) return background;
    const bool light = GetRValue(background) + GetGValue(background) + GetBValue(background) > 3 * 160;
    return MixColors(background, light ? RGB(71, 85, 105) : RGB(255, 255, 255), 18);
}
}
