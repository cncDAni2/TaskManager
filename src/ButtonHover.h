#pragma once

// The frame of every owner-drawn push button, with hover: a rounded rectangle whose fill is a shade
// different while the mouse is over it. Windows does not report hover for BS_OWNERDRAW, so the first
// DrawFrame of a button subclasses it to track the mouse; no setup is needed when a button is created,
// and the tracking stays right while a dialog's own message loop runs. Owner-drawn checkboxes do not use it.

#include <windows.h>

namespace ButtonHover {
// Sides drawn straight, without rounded corners or border there: two buttons side by side then
// join into one capsule.
enum FlatSide { FLAT_NONE = 0, FLAT_LEFT = 1, FLAT_RIGHT = 2 };

// Fills item->rcItem with `fill` (shaded while hovered) and a 1-px `border`; returns the fill used,
// for icons that need the background color.
COLORREF DrawFrame(const DRAWITEMSTRUCT* item, COLORREF fill, COLORREF border, int radius = 6,
    int flatSides = FLAT_NONE);
}
