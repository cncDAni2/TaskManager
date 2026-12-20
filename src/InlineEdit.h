#pragma once

#include "Task.h"
#include <optional>
#include <string>

#include "AppTypes.h"

LRESULT CALLBACK EditSubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData);
LRESULT CALLBACK InlineEditSubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData);

void StartInlineEdit(int itemIndex);
// The same edit box over the header of a task group: Enter or clicking away saves, Esc cancels.
// `undo`: the state before this group was created; Esc goes back to it instead of keeping the group.
void StartGroupRename(const std::string& groupUid, std::optional<GroupSnapshot> undo = std::nullopt);
void CommitInlineEdit();
void CancelInlineEdit();
void UpdateInlineEditPos();
