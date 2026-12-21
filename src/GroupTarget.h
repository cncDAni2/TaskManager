#pragma once

// Target group of the new-task field: the + at the right end of a group header picks it, and the
// tasks added after that go to the top of that group (it opens if it was collapsed).
// - Meanwhile the add button reads "+ Csoportba", the empty field's cue names the group, its frame
//   is highlighted (GroupView), and a ✕ button joined to the add button's left side as one blue
//   capsule (the field gets narrower, see Layout) drops the target.
// - Also dropped by Esc (before Esc does anything else), the same + again, the empty field losing
//   the focus, leaving the active list, and the end of the group.
// - It stays for several tasks in a row. Sync files are chosen per task, as without a group.
// - Picking a group flashes the field's background for half a second (IDT_FIELD_FLASH runs only
//   meanwhile), so the eye finds where the focus went.

#include <windows.h>
#include <string>

namespace GroupTarget {
const std::string& Uid(); // Empty when there is none.
bool IsActive();

// The + of a group header: picks the group and focuses the field, or drops it if it was the target.
void Toggle(const std::string& groupUid);
// True when there was a target.
bool Clear();
// After a layout of the active list: the group may have ended.
void CheckGroupExists();
// Sets the add button's label and the field's cue and margin for the current state.
void UpdateControls();

// A task just added on top of g_sessionActiveTaskIds goes to the top of the target group, which
// opens; saves. False when there is no target (or its group has ended).
bool PlaceNewTask(int taskId);

std::wstring AddButtonTooltip(HWND);

// Handles IDT_FIELD_FLASH; true when the timer was consumed.
bool HandleTimer(WPARAM timerId);
// WM_CTLCOLOREDIT of the new-task field while it flashes: sets the DC's background and returns
// the brush; nullptr when it does not flash.
HBRUSH FlashBrush(HDC hdc);

// WM_KILLFOCUS of the new-task field: an empty field drops the target.
void EditLostFocus(HWND edit);

// The ✕ button (IDC_GROUP_CLEAR_BTN, hidden until there is a target); Layout places it.
constexpr int CLEAR_SIZE = 28;
HWND CreateClearButton(HWND parent, HINSTANCE instance);
HWND ClearButton();
}
