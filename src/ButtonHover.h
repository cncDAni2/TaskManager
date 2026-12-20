#pragma once

// Which owner-drawn button the mouse is over: Windows does not report it for BS_OWNERDRAW. Works by
// subclassing the buttons, so it stays right while a dialog's own message loop runs.

#include <windows.h>

namespace ButtonHover {
void Attach(HWND button);
// The button's background, a shade different while the mouse is over it.
COLORREF Background(HWND button, COLORREF background);
}
