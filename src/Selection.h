#pragma once

// Multi-selection of the main window's task list (Shift / Ctrl + click, Shift + arrows), without UI
// so that it is tested. One selected row is just g_selectedIndex; this holds task ids only while
// two or more are selected, and they always share a scope: one group, or the tasks outside groups.
// - Every plain way of selecting a row must Clear() first, or the old selection would stay.
// - `focus` is g_selectedIndex; RecalculateLayout passes it through AfterLayout, which drops the
//   tasks that left the list or the scope and finds the focused row again.

#include "AppTypes.h"
#include <vector>

namespace Selection {
using Rows = std::vector<DisplayItem>;

void Clear();
// Number of selected tasks; 0 unless there are at least two.
int Count();
bool Contains(int taskId);

// Shift: selects from the anchor (where the selection started) to `index`, or as far in that
// direction as the scope allows when `index` is a header or a row of another scope. With nothing to
// select that way the selection stays.
void ExtendTo(const Rows& rows, int index, int& focus);
// Ctrl: adds or removes one task; nothing happens on a row of another scope.
void Toggle(const Rows& rows, int index, int& focus);
// Moves the focus within the selection (right click, or a button of a selected row); a row outside
// it becomes the only selected one.
void FocusRow(const Rows& rows, int index, int& focus);
// The next row in the scope of `index` in the given direction (+1 / -1), or -1.
int Step(const Rows& rows, int index, int direction);

// The tasks an action on this row applies to, in list order: the whole selection if the row is part
// of it, otherwise the row alone.
std::vector<int> TargetsOf(const Rows& rows, int index);
void AfterLayout(const Rows& rows, int& focus);
}
