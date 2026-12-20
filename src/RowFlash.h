#pragma once

// Short highlight of rows of the main list that just came back (undo of a delete): full for a
// moment, then it fades out. The timer runs only while it lasts and repaints only these rows.
// A task in a collapsed group has no row, so the header of its group lights up.

#include "AppTypes.h"
#include <string>
#include <vector>

namespace RowFlash {
// Call after RecalculateLayout. Scrolls to the first of the tasks when none of them is on screen.
void Start(std::vector<int> taskIds);
// Handles IDT_ROW_FLASH; returns true when the timer was consumed.
bool HandleTimer(WPARAM timerId);
// The color with the current strength of the highlight mixed in; unchanged for other rows.
COLORREF Tint(int taskId, COLORREF color);
COLORREF TintHeader(const std::string& groupUid, COLORREF color);
}
