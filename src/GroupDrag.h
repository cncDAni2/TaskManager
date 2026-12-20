#pragma once

// Drop target of every list drag in both windows: insertion line, the half-second hold on the
// middle of a task that groups the two (one-shot IDT_GROUP_HOLD, only while holding), header drags.
// Dragging a row of a multi-selection moves the whole selection.
// Below the last row of a limited PIN list (PinList) a drop lands above the tasks left out.

#include "AppTypes.h"
#include <string>

// Where a dragged task or group header would land, for the main window and the PIN window alike.
// In the main window holding a task on the middle of another one for half a second groups them;
// the PIN window only reorders (TaskStore::ResolvePinDrop).
namespace GroupDrag {
struct Line {
    bool visible = false;
    int y = 0; // List coordinates.
    int left = 0;
    int right = 0;
};

// Follows the cursor (list coordinates) during the drag of the row at g_dragSourceIndex.
void Update(HWND hWnd, int x, int y);
const Line& InsertLine();
// The row that a drop would group with, once the hold has passed; -1 otherwise.
int MergeTarget();
// The group whose header is being dragged, or the collapsed one the drop would go into; or empty.
const std::string& HighlightedGroup();

// Handles IDT_GROUP_HOLD; returns true when the timer was consumed.
bool HandleTimer(HWND hWnd, WPARAM timerId);
// Applies the drop of the row at `sourceIndex`. Returns the uid of a group this created.
std::string Apply(int sourceIndex);
// Whether this row moves with the drag of the row at g_dragSourceIndex.
bool IsDragged(int index);
void Reset(HWND hWnd);
}
