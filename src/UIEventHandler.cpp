#include "UIEventHandler.h"
#include "ButtonHover.h"
#include "MenuIcons.h"
#include "Selection.h"
#include "UndoToast.h"
#include "SyncPicker.h"
#include "Cleanup.h"
#include "AppState.h"
#include "Drawing.h"
#include "Layout.h"
#include "InlineEdit.h"
#include "MainWindow.h"
#include "WorkTimeDialog.h"
#include "SettingsDialog.h"
#include "FocusMode.h"
#include "IntervalTimer.h"
#include "WorkTracking.h"
#include "RecurringView.h"
#include "Hotkeys.h"
#include "AudioCue.h"
#include "PinButtons.h"
#include "StateToast.h"
#include "TaskSearch.h"
#include "GroupDrag.h"
#include "GroupView.h"
#include <windowsx.h>
#include <algorithm>
#include <cwctype>

void SetWorkMeasurementStopped(bool stopped) {
    if (g_workMeasurementStopped == stopped) return;
    g_workMeasurementStopped = stopped;
    g_isWorkActive = false;
    SetWindowTextW(g_hWorkMeasureBtn,
        stopped ? L"Mérés folytatása" : L"Mérés szüneteltetése");
    g_store.Save();
    if (g_hWorkMeasureBtn) InvalidateRect(g_hWorkMeasureBtn, nullptr, TRUE);
    if (g_hWnd) InvalidateRect(g_hWnd, nullptr, FALSE);
}

namespace {
HWND g_messageBoxOwner = nullptr;

void ShowWorkHistory(HWND hWnd) {
    CommitInlineEdit();
    g_viewMode = ViewMode::WorkHistory;
    g_scrollY = 0;
    g_selectedIndex = -1;
    UpdateControlsVisibility();
    RecalculateLayout();
    InvalidateRect(hWnd, nullptr, TRUE);
}

void ToggleTaskAssignment(HWND hWnd, int taskId) {
    std::wstring conflictingAssignee = g_store.ToggleAssignment(taskId, TaskUtils::GetCleanUserName());
    if (conflictingAssignee.empty()) return;

    std::wstring message = conflictingAssignee + L" már levette ezt a feladatot.";
    bool wasInContextMenu = g_inContextMenu;
    g_inContextMenu = true;
    MessageBoxW(hWnd, message.c_str(), L"Feladat már foglalt",
        MB_OK | (AudioCue::BeepsAllowed() ? MB_ICONINFORMATION : 0));
    g_inContextMenu = wasInContextMenu;
}

LRESULT CALLBACK CenterMessageBoxHook(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HCBT_ACTIVATE) {
        HWND hDialog = (HWND)wParam;
        wchar_t className[16]{};
        if (GetClassNameW(hDialog, className, _countof(className)) &&
            wcscmp(className, L"#32770") == 0 && g_messageBoxOwner) {
            RECT ownerRect{};
            RECT dialogRect{};
            if (GetWindowRect(g_messageBoxOwner, &ownerRect) && GetWindowRect(hDialog, &dialogRect)) {
                int x = ownerRect.left + ((ownerRect.right - ownerRect.left) - (dialogRect.right - dialogRect.left)) / 2;
                int y = ownerRect.top + ((ownerRect.bottom - ownerRect.top) - (dialogRect.bottom - dialogRect.top)) / 2;
                SetWindowPos(hDialog, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

} // namespace

int ShowCenteredMessageBox(HWND owner, const std::wstring& text, const wchar_t* caption, UINT flags) {
    if (!AudioCue::BeepsAllowed()) flags &= ~MB_ICONMASK; // Icons also play the system sound.
    bool wasInContextMenu = g_inContextMenu;
    g_inContextMenu = true;
    g_messageBoxOwner = owner;
    HHOOK messageBoxHook = SetWindowsHookExW(WH_CBT, CenterMessageBoxHook, nullptr, GetCurrentThreadId());
    int answer = MessageBoxW(owner, text.c_str(), caption, flags);
    if (messageBoxHook) UnhookWindowsHookEx(messageBoxHook);
    g_messageBoxOwner = nullptr;
    g_inContextMenu = wasInContextMenu;
    return answer;
}
namespace {

void ClampSelectedIndex() {
    if (g_selectedIndex >= (int)g_displayItems.size()) g_selectedIndex = (int)g_displayItems.size() - 1;
}

// `ids` of the actions below: Selection::TargetsOf the row they were started on.
void DeleteTasksWithUndo(HWND hWnd, const std::vector<int>& ids) {
    CommitInlineEdit();
    if (ids.size() > 1) { // Leaves the focus where the first of them was.
        for (size_t i = 0; i < g_displayItems.size(); ++i) {
            if (g_displayItems[i].isHeader || g_displayItems[i].task.id != ids.front()) continue;
            g_selectedIndex = (int)i;
            break;
        }
    }
    UndoToast::DeleteTasks(ids);
    UpdateControlsVisibility();
    RecalculateLayout();
    ClampSelectedIndex();
    SetFocus(hWnd);
    InvalidateRect(hWnd, nullptr, TRUE);
}

void SetPinHidden(HWND hWnd, const std::vector<int>& ids, bool hidden) {
    g_store.SetPinHidden(ids, hidden);
    RecalculateLayout();
    InvalidateRect(hWnd, nullptr, FALSE);
}

void SetCompleted(HWND hWnd, const std::vector<int>& ids, bool completed) {
    g_store.SetCompleted(ids, completed);
    UpdateControlsVisibility();
    RecalculateLayout();
    ClampSelectedIndex();
    InvalidateRect(hWnd, nullptr, TRUE);
}

// Shift + arrow: extends the selection, staying in the group (or outside the groups).
void ExtendSelection(HWND hWnd, int direction) {
    const int next = Selection::Step(g_displayItems, g_selectedIndex, direction);
    if (next < 0) return;
    Selection::ExtendTo(g_displayItems, next, g_selectedIndex);
    EnsureVisible(g_selectedIndex);
    InvalidateRect(hWnd, nullptr, FALSE);
}

// Row whose ⋮ button got the mouse down; the menu opens on release over the same button, so a
// press-drag-release cannot pick a menu item by accident.
int g_optionsPressIndex = -1;

// `at`: client point in units without scrolling (right click); null puts the menu under the ⋮ button.
void ShowTaskOptionsMenu(HWND hWnd, int itemIndex, const POINT* at = nullptr) {
    if (itemIndex < 0 || itemIndex >= (int)g_displayItems.size()) return;
    int taskId = g_displayItems[itemIndex].task.id;
    CommitInlineEdit();

    int resolvedIndex = -1;
    for (size_t i = 0; i < g_displayItems.size(); ++i) {
        if (!g_displayItems[i].isHeader && g_displayItems[i].task.id == taskId) {
            resolvedIndex = (int)i;
            break;
        }
    }
    if (resolvedIndex < 0) return;

    const Task task = g_displayItems[resolvedIndex].task;
    const RECT optionsRect = g_displayItems[resolvedIndex].optionsRect;
    Selection::FocusRow(g_displayItems, resolvedIndex, g_selectedIndex);
    const std::vector<int> ids = Selection::TargetsOf(g_displayItems, resolvedIndex);
    const bool many = ids.size() > 1;
    const std::wstring count = std::to_wstring(ids.size()) + L" feladat ";
    InvalidateRect(hWnd, nullptr, FALSE);

    enum : UINT { MenuDelete = 1, MenuEdit, MenuToggleCompleted, MenuPinHidden, MenuLeaveGroup, MenuCreateGroup };
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    MenuIcons icons(menu);
    const auto append = [&](UINT id, MenuIcons::Icon icon, const wchar_t* one, const wchar_t* several) {
        AppendMenuW(menu, MF_STRING, id, many ? (count + several).c_str() : one);
        icons.Set(id, icon);
    };
    append(MenuDelete, MenuIcons::Delete, L"Törlés (Delete)", L"törlése (Delete)");
    if (!many) append(MenuEdit, MenuIcons::Edit, L"Szerkesztés (Enter)", L"");
    if (task.completed) append(MenuToggleCompleted, MenuIcons::Reopen, L"Újra megnyitás (Space)", L"újra megnyitása (Space)");
    else append(MenuToggleCompleted, MenuIcons::Complete, L"Késznek jelölés (Space)", L"késznek jelölése (Space)");
    if (task.completed && !many) EnableMenuItem(menu, MenuEdit, MF_BYCOMMAND | MF_GRAYED);
    if (g_viewMode == ViewMode::ActiveTasks) {
        if (task.pin_hidden) append(MenuPinHidden, MenuIcons::Eye, L"Megjelenítés a PIN ablakban (Shift+Delete)",
            L"megjelenítése a PIN ablakban (Shift+Delete)");
        else append(MenuPinHidden, MenuIcons::HiddenEye, L"Elrejtés a PIN ablak elől (Shift+Delete)",
            L"elrejtése a PIN ablak elől (Shift+Delete)");
        if (!task.group_uid.empty()) append(MenuLeaveGroup, MenuIcons::CheckedBox, L"Kivétel a csoportból", L"kivétele a csoportból");
        else if (std::none_of(g_displayItems.begin(), g_displayItems.end(), [&ids](const DisplayItem& row) {
            return !row.isHeader && row.task.completed && std::find(ids.begin(), ids.end(), row.task.id) != ids.end();
        })) append(MenuCreateGroup, MenuIcons::EmptyBox, L"Csoportba", L"csoportba helyezése"); // Finished tasks leave their group.
    }

    POINT menuPoint = at ? POINT{ UiScale::Px(at->x), UiScale::Px(at->y) }
                         : POINT{ UiScale::Px(optionsRect.right), UiScale::Px(optionsRect.top - g_scrollY) };
    ClientToScreen(hWnd, &menuPoint);
    bool wasInContextMenu = g_inContextMenu;
    g_inContextMenu = true;
    SetForegroundWindow(hWnd);
    UINT command = TrackPopupMenu(menu,
        (at ? TPM_LEFTALIGN : TPM_RIGHTALIGN) | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
        menuPoint.x, menuPoint.y, 0, hWnd, nullptr);
    DestroyMenu(menu);
    g_inContextMenu = wasInContextMenu;
    SetFocus(hWnd);

    if (command == MenuDelete) {
        DeleteTasksWithUndo(hWnd, ids);
    } else if (command == MenuEdit) {
        StartInlineEdit(resolvedIndex);
    } else if (command == MenuPinHidden) {
        SetPinHidden(hWnd, ids, !task.pin_hidden);
    } else if (command == MenuLeaveGroup) {
        for (int id : ids) g_store.RemoveFromGroup(g_sessionActiveTaskIds, id);
        g_store.active_order = g_sessionActiveTaskIds;
        g_store.SaveLocal();
        g_selectedIndex = -1; // A row index from before the move.
        RecalculateLayout();
        InvalidateRect(hWnd, nullptr, FALSE);
    } else if (command == MenuCreateGroup) {
        GroupSnapshot before = g_store.SnapshotGroups(g_sessionActiveTaskIds);
        const std::string group = g_store.CreateGroup(g_sessionActiveTaskIds, ids);
        g_store.active_order = g_sessionActiveTaskIds;
        g_store.SaveLocal();
        RecalculateLayout();
        if (!group.empty()) StartGroupRename(group, std::move(before));
    } else if (command == MenuToggleCompleted) {
        CommitInlineEdit();
        SetCompleted(hWnd, ids, !task.completed);
    }
}
}

bool HandleKeyDown(HWND hWnd, WPARAM wParam) {
    if (wParam == VK_ESCAPE) {
        if (TaskSearch::IsActive()) {
            TaskSearch::Close();
        } else if (g_pinMode && !g_isMiniMode) {
            EnterMiniMode();
        } else if (!g_pinMode) {
            HideAppWindow();
        }
        return true;
    } else if (g_viewMode == ViewMode::Recurring) {
        if (wParam == VK_TAB) RecurringView::FocusForm();
        return true;
    } else if (wParam == VK_TAB) {
        bool isShift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        Selection::Clear();
        if (isShift) {
            int prevIdx = g_selectedIndex - 1;
            while (prevIdx >= 0 && g_displayItems[prevIdx].isHeader) prevIdx--;
            if (prevIdx < 0) {
                g_selectedIndex = -1;
                if (g_viewMode == ViewMode::ActiveTasks && g_hEdit) {
                    SetFocus(g_hEdit);
                    InvalidateRect(hWnd, nullptr, FALSE);
                }
            } else {
                g_selectedIndex = prevIdx;
                EnsureVisible(g_selectedIndex);
                InvalidateRect(hWnd, nullptr, FALSE);
            }
        } else {
            int nextIdx = g_selectedIndex + 1;
            while (nextIdx < (int)g_displayItems.size() && g_displayItems[nextIdx].isHeader) nextIdx++;
            if (nextIdx >= (int)g_displayItems.size()) {
                g_selectedIndex = -1;
                if (g_viewMode == ViewMode::ActiveTasks && g_hEdit) {
                    SetFocus(g_hEdit);
                    InvalidateRect(hWnd, nullptr, FALSE);
                }
            } else {
                g_selectedIndex = nextIdx;
                EnsureVisible(g_selectedIndex);
                InvalidateRect(hWnd, nullptr, FALSE);
            }
        }
        return true;
    } else if ((wParam == VK_UP || wParam == VK_DOWN) && g_selectedIndex >= 0 &&
        (GetKeyState(VK_SHIFT) & 0x8000) != 0) {
        ExtendSelection(hWnd, wParam == VK_UP ? -1 : 1);
        return true;
    } else if (wParam == VK_UP) {
        if (Selection::Count()) InvalidateRect(hWnd, nullptr, FALSE);
        Selection::Clear();
        int prevIdx = g_selectedIndex - 1;
        while (prevIdx >= 0 && g_displayItems[prevIdx].isHeader) prevIdx--;
        if (prevIdx >= 0) {
            g_selectedIndex = prevIdx;
            EnsureVisible(g_selectedIndex);
            InvalidateRect(hWnd, nullptr, FALSE);
        } else if (g_viewMode == ViewMode::ActiveTasks && g_hEdit) {
            g_selectedIndex = -1;
            SetFocus(g_hEdit);
            InvalidateRect(hWnd, nullptr, FALSE);
        } else if (TaskSearch::IsActive()) {
            TaskSearch::FocusField();
        }
        return true;
    } else if (wParam == VK_DOWN) {
        if (Selection::Count()) InvalidateRect(hWnd, nullptr, FALSE);
        Selection::Clear();
        int nextIdx = g_selectedIndex + 1;
        while (nextIdx < (int)g_displayItems.size() && g_displayItems[nextIdx].isHeader) nextIdx++;
        if (nextIdx < (int)g_displayItems.size()) {
            g_selectedIndex = nextIdx;
            EnsureVisible(g_selectedIndex);
            InvalidateRect(hWnd, nullptr, FALSE);
        }
        return true;
    } else if (wParam == VK_SPACE) {
        if (g_selectedIndex >= 0 && g_selectedIndex < (int)g_displayItems.size()) {
            const auto& item = g_displayItems[g_selectedIndex];
            if (!item.isHeader) {
                SetCompleted(hWnd, Selection::TargetsOf(g_displayItems, g_selectedIndex), !item.task.completed);
            }
        }
        return true;
    } else if (wParam == VK_RETURN) {
        if (g_viewMode == ViewMode::ActiveTasks && g_selectedIndex >= 0 && g_selectedIndex < (int)g_displayItems.size()) {
            StartInlineEdit(g_selectedIndex);
        }
        return true;
    } else if (wParam == VK_DELETE) {
        if (g_selectedIndex >= 0 && g_selectedIndex < (int)g_displayItems.size()) {
            const auto& item = g_displayItems[g_selectedIndex];
            if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
                // Never falls through to deleting: Shift+Delete elsewhere does nothing.
                if (!item.isHeader && !g_isMiniMode && g_viewMode == ViewMode::ActiveTasks) {
                    SetPinHidden(hWnd, Selection::TargetsOf(g_displayItems, g_selectedIndex), !item.task.pin_hidden);
                }
            } else if (!item.isHeader) {
                DeleteTasksWithUndo(hWnd, Selection::TargetsOf(g_displayItems, g_selectedIndex));
            }
        }
        return true;
    }
    return false;
}

// Right click on a task in the main window: the ⋮ menu at the cursor.
bool HandleRButtonUp(HWND hWnd, LPARAM lParam) {
    if (g_isMiniMode || g_viewMode == ViewMode::Recurring) return false;
    const POINT at = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
    RECT rcClient;
    UiScale::ClientRect(hWnd, &rcClient);
    if (at.y < GetListTop() || at.y >= GetListBottom(rcClient.bottom)) return false;
    const POINT content = { at.x, at.y + g_scrollY };
    for (size_t i = 0; i < g_displayItems.size(); ++i) {
        const auto& item = g_displayItems[i];
        if (item.isHeader || item.optionsRect.right <= 0 || !PtInRect(&item.rect, content)) continue;
        // Selects the task like a left click, visibly before the menu opens.
        CommitInlineEdit();
        Selection::FocusRow(g_displayItems, (int)i, g_selectedIndex);
        SetFocus(hWnd);
        InvalidateRect(hWnd, nullptr, FALSE);
        UpdateWindow(hWnd);
        ShowTaskOptionsMenu(hWnd, (int)i, &at);
        return true;
    }
    return false;
}

bool HandleLButtonDown(HWND hWnd, LPARAM lParam) {
    if (g_isMiniMode) {
        int mx = GET_X_LPARAM(lParam);
        int my = GET_Y_LPARAM(lParam);
        RECT rcClient;
        UiScale::ClientRect(hWnd, &rcClient);
        if (PinButtons::HandleClick(hWnd, { mx, my }, rcClient.right)) return true;

        for (size_t i = 0; i < g_displayItems.size(); ++i) {
            const auto& item = g_displayItems[i];
            if (item.assignRect.right > 0 && PtInRect(&item.assignRect, { mx, my })) {
                ToggleTaskAssignment(hWnd, item.task.id);
                RecalculateMiniLayout();
                InvalidateRect(hWnd, nullptr, FALSE);
                return true;
            } else if (PtInRect(&item.checkRect, { mx, my })) {
                const bool wasCompleted = item.task.completed;
                g_store.ToggleCompleted(item.task.id);
                auto graceIt = std::find(g_miniCompletionGraceTaskIds.begin(),
                    g_miniCompletionGraceTaskIds.end(), item.task.id);
                if (wasCompleted) {
                    if (graceIt != g_miniCompletionGraceTaskIds.end()) {
                        g_miniCompletionGraceTaskIds.erase(graceIt);
                    }
                } else if (graceIt == g_miniCompletionGraceTaskIds.end()) {
                    g_miniCompletionGraceTaskIds.push_back(item.task.id);
                }
                g_store.Save();
                RecalculateMiniLayout();
                return true;
            } else if (PtInRect(&item.rect, { mx, my })) {
                g_dragPotentialSourceIndex = (int)i;
                g_dragStartMouseY = my;
                SetCapture(hWnd);
                return true;
            }
        }

        // Empty space in the body opens the main window; the strip itself still drags.
        if (PinButtons::AtBottom() ? my < PinButtons::BodyBottom() - 6 : my > PinButtons::STRIP_BOTTOM + 6) {
            ToggleWindow();
            return true;
        }
        ReleaseCapture();
        SendMessageW(hWnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        return true;
    }

    int clickRawY = GET_Y_LPARAM(lParam);
    if (clickRawY < 48) {
        CommitInlineEdit();
        ReleaseCapture();
        SendMessageW(hWnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        return true;
    }

    RECT rcClient;
    UiScale::ClientRect(hWnd, &rcClient);
    const int workStatusTop = rcClient.bottom - WorkTracking::BottomBarHeight();
    const int timerStatusTop = workStatusTop - TIMER_STATUS_HEIGHT;
    if (g_intervalTimer.IsActive() && clickRawY >= timerStatusTop && clickRawY < workStatusTop) {
        CommitInlineEdit();
        g_viewMode = ViewMode::IntervalTimer;
        g_scrollY = 0;
        g_selectedIndex = -1;
        UpdateControlsVisibility();
        RecalculateLayout();
        InvalidateRect(hWnd, nullptr, TRUE);
        return true;
    }
    if (WorkTracking::IsEnabled() && clickRawY >= workStatusTop) {
        ShowWorkHistory(hWnd);
        return true;
    }

    int mx = GET_X_LPARAM(lParam);
    auto sm = GetScrollbarMetrics();
    if (sm.visible && mx >= sm.rcTrack.left - 3 && mx <= rcClient.right && clickRawY >= sm.rcTrack.top && clickRawY <= sm.rcTrack.bottom) {
        CommitInlineEdit();
        if (clickRawY >= sm.rcThumb.top && clickRawY <= sm.rcThumb.bottom) {
            g_scrollbarDragging = true;
            g_scrollDragStartY = clickRawY;
            g_scrollDragStartScrollY = g_scrollY;
            SetCapture(hWnd);
            InvalidateRect(hWnd, nullptr, FALSE);
            return true;
        } else if (clickRawY < sm.rcThumb.top) {
            int topOffset = GetListTop();
            int viewableHeight = GetListBottom(rcClient.bottom) - topOffset;
            g_scrollY = std::max(0, g_scrollY - viewableHeight);
            UpdateInlineEditPos();
            InvalidateRect(hWnd, nullptr, TRUE);
            return true;
        } else {
            int topOffset = GetListTop();
            int viewableHeight = GetListBottom(rcClient.bottom) - topOffset;
            g_scrollY = std::min(sm.maxScroll, g_scrollY + viewableHeight);
            UpdateInlineEditPos();
            InvalidateRect(hWnd, nullptr, TRUE);
            return true;
        }
    }

    if (g_viewMode == ViewMode::Recurring) {
        RecurringView::HandleClick(hWnd, mx, clickRawY);
        return true;
    }

    int my = clickRawY + g_scrollY;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;

    for (size_t i = 0; i < g_displayItems.size(); ++i) {
        const auto& item = g_displayItems[i];
        // Shift / Ctrl + click anywhere on a row or header only selects.
        if ((shift || ctrl) && PtInRect(&item.rect, { mx, my })) {
            CommitInlineEdit();
            if (shift) Selection::ExtendTo(g_displayItems, (int)i, g_selectedIndex);
            else Selection::Toggle(g_displayItems, (int)i, g_selectedIndex);
            SetFocus(hWnd);
            InvalidateRect(hWnd, nullptr, FALSE);
            return true;
        }

        if (!item.groupUid.empty() && PtInRect(&item.rect, { mx, my })) {
            if (mx < item.rect.left + GroupView::NAME_LEFT) {
                const std::string group = item.groupUid;
                CommitInlineEdit();
                GroupView::ToggleCollapsed(group);
                return true;
            }
            CommitInlineEdit();
            g_dragPotentialSourceIndex = (int)i; // A click renames, a drag moves the group.
            g_dragStartMouseY = clickRawY;
            SetCapture(hWnd);
            return true;
        }
        if (item.isHeader) continue;

        if (item.assignRect.right > 0 && PtInRect(&item.assignRect, { mx, my })) {
            int taskId = item.task.id;
            CommitInlineEdit();
            ToggleTaskAssignment(hWnd, taskId);
            RecalculateLayout();
            SetFocus(hWnd);
            InvalidateRect(hWnd, nullptr, FALSE);
            return true;
        } else if (PtInRect(&item.checkRect, { mx, my })) {
            CommitInlineEdit();
            Selection::FocusRow(g_displayItems, (int)i, g_selectedIndex);
            SetCompleted(hWnd, Selection::TargetsOf(g_displayItems, (int)i), !item.task.completed);
            SetFocus(hWnd);
            return true;
        } else if (!item.task.is_sync && item.markerRect.right > 0 && PtInRect(&item.markerRect, { mx, my })) {
            CommitInlineEdit();
            g_store.CycleMarker(item.task.id, Selection::TargetsOf(g_displayItems, (int)i));
            RecalculateLayout();
            SetFocus(hWnd);
            InvalidateRect(hWnd, nullptr, FALSE);
            return true;
        } else if (item.optionsRect.right > 0 && PtInRect(&item.optionsRect, { mx, my })) {
            g_optionsPressIndex = (int)i;
            SetCapture(hWnd);
            return true;
        } else if (item.editRect.right > 0 && PtInRect(&item.editRect, { mx, my })) {
            if (g_editingTaskId == item.task.id ||
                (g_lastCommittedTaskId == item.task.id && (GetTickCount64() - g_lastCommitTick < 250))) {
                CommitInlineEdit();
                g_lastCommittedTaskId = -1;
                return true;
            }
            StartInlineEdit((int)i);
            return true;
        } else if (PtInRect(&item.deleteRect, { mx, my })) {
            DeleteTasksWithUndo(hWnd, { item.task.id });
            return true;
        } else if (PtInRect(&item.rect, { mx, my })) {
            CommitInlineEdit();
            // A selected row keeps the selection for a drag; a plain click drops it on release.
            if (g_viewMode != ViewMode::ActiveTasks) Selection::Clear();
            Selection::FocusRow(g_displayItems, (int)i, g_selectedIndex);
            if (g_viewMode == ViewMode::ActiveTasks) {
                g_dragPotentialSourceIndex = (int)i;
                g_dragStartMouseY = clickRawY;
                SetCapture(hWnd);
            }
            SetFocus(hWnd);
            InvalidateRect(hWnd, nullptr, FALSE);
            return true;
        }
    }
    CommitInlineEdit();
    if (Selection::Count() && !shift && !ctrl) { // Not by a missed Shift / Ctrl click.
        Selection::Clear();
        g_selectedIndex = -1;
        InvalidateRect(hWnd, nullptr, FALSE);
    }
    return true;
}

bool HandleMouseMove(HWND hWnd, LPARAM lParam) {
    int mx = GET_X_LPARAM(lParam);
    int rawY = GET_Y_LPARAM(lParam);

    if (g_dragPotentialSourceIndex != -1 && !g_taskDragging) {
        if (abs(rawY - g_dragStartMouseY) >= 5) {
            g_taskDragging = true;
            g_dragSourceIndex = g_dragPotentialSourceIndex;
            g_dragCurrentY = rawY;
            InvalidateRect(hWnd, nullptr, FALSE);
        }
    }

    if (g_taskDragging) {
        g_dragCurrentY = rawY;
        GroupDrag::Update(hWnd, mx, rawY + (g_isMiniMode ? 0 : g_scrollY));
        return true;
    }

    if (g_scrollbarDragging) {
        auto sm = GetScrollbarMetrics();
        if (sm.visible) {
            int trackH = sm.rcTrack.bottom - sm.rcTrack.top;
            int thumbH = sm.rcThumb.bottom - sm.rcThumb.top;
            int travel = trackH - thumbH;
            if (travel > 0) {
                int dy = rawY - g_scrollDragStartY;
                int newScroll = g_scrollDragStartScrollY + (int)((double)dy / travel * sm.maxScroll);
                if (newScroll < 0) newScroll = 0;
                if (newScroll > sm.maxScroll) newScroll = sm.maxScroll;
                if (newScroll != g_scrollY) {
                    g_scrollY = newScroll;
                    UpdateInlineEditPos();
                    InvalidateRect(hWnd, nullptr, TRUE);
                }
            }
        }
        return true;
    }

    auto sm = GetScrollbarMetrics();
    RECT rcClient;
    UiScale::ClientRect(hWnd, &rcClient);
    int clientW = rcClient.right - rcClient.left;
    bool isSbHover = (sm.visible && mx >= sm.rcTrack.left - 3 && mx <= clientW && rawY >= sm.rcTrack.top && rawY <= sm.rcTrack.bottom);
    if (isSbHover != g_scrollbarHovered) {
        g_scrollbarHovered = isSbHover;
        InvalidateRect(hWnd, nullptr, FALSE);
    }
    if (g_viewMode == ViewMode::Recurring) {
        RecurringView::HandleMouseMove(hWnd, isSbHover ? -1 : mx, rawY);
        return true;
    }

    int my = rawY + (g_isMiniMode ? 0 : g_scrollY);

    int newHoverIdx = -1;
    int newHoverBtn = 0;

    if (!isSbHover) {
        for (size_t i = 0; i < g_displayItems.size(); ++i) {
            const auto& item = g_displayItems[i];
            if (!item.groupUid.empty() && mx < item.rect.left + GroupView::NAME_LEFT && PtInRect(&item.rect, { mx, my })) {
                newHoverIdx = (int)i;
                newHoverBtn = GroupView::ARROW_HOVER;
                break;
            }
            if (item.isHeader) continue;
            if (PtInRect(&item.rect, { mx, my })) {
                newHoverIdx = (int)i;
                if (item.assignRect.right > 0 && PtInRect(&item.assignRect, { mx, my })) newHoverBtn = 4;
                else if (PtInRect(&item.checkRect, { mx, my })) newHoverBtn = 1;
                else if (item.markerRect.right > 0 && PtInRect(&item.markerRect, { mx, my })) newHoverBtn = 5;
                else if (item.optionsRect.right > 0 && PtInRect(&item.optionsRect, { mx, my })) newHoverBtn = 6;
                else if (item.editRect.right > 0 && PtInRect(&item.editRect, { mx, my })) newHoverBtn = 2;
                else if (item.deleteRect.right > 0 && PtInRect(&item.deleteRect, { mx, my })) newHoverBtn = 3;
                break;
            }
        }
    }

    if (newHoverIdx != g_hoverItemIndex || newHoverBtn != g_hoverButtonType) {
        g_hoverItemIndex = newHoverIdx;
        g_hoverButtonType = newHoverBtn;
        InvalidateRect(hWnd, nullptr, FALSE);
    }
    return true;
}

bool HandleLButtonUp(HWND hWnd, LPARAM lParam) {
    if (g_optionsPressIndex >= 0) {
        const int index = g_optionsPressIndex;
        g_optionsPressIndex = -1;
        ReleaseCapture();
        const POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) + g_scrollY };
        if (index < (int)g_displayItems.size() && PtInRect(&g_displayItems[index].optionsRect, pt)) {
            ShowTaskOptionsMenu(hWnd, index);
        }
        return true;
    }

    if (g_scrollbarDragging) {
        g_scrollbarDragging = false;
        ReleaseCapture();
        InvalidateRect(hWnd, nullptr, FALSE);
        return true;
    }

    if (g_taskDragging) {
        std::optional<GroupSnapshot> before;
        if (GroupDrag::MergeTarget() != -1) before = g_store.SnapshotGroups(g_sessionActiveTaskIds);
        const std::string newGroup = GroupDrag::Apply(g_dragSourceIndex);

        g_taskDragging = false;
        g_dragSourceIndex = -1;
        g_dragPotentialSourceIndex = -1;
        GroupDrag::Reset(hWnd);
        ReleaseCapture();

        if (g_isMiniMode) {
            RecalculateMiniLayout();
        } else {
            RecalculateLayout();
        }
        // Both are row indexes from before the move: the click's selection now points at another
        // task, and hover was frozen during the drag, so take it from the cursor again.
        // A moved multi-selection stays: RecalculateLayout found its rows again by task.
        if (!Selection::Count()) g_selectedIndex = -1;
        g_hoverItemIndex = -1;
        g_hoverButtonType = 0;
        POINT cursor{};
        UiScale::CursorPos(hWnd, &cursor);
        HandleMouseMove(hWnd, MAKELPARAM(cursor.x, cursor.y));
        InvalidateRect(hWnd, nullptr, FALSE);
        if (!newGroup.empty()) StartGroupRename(newGroup, std::move(before));
        return true;
    }

    if (g_dragPotentialSourceIndex != -1) {
        int clickedIdx = g_dragPotentialSourceIndex;
        g_dragPotentialSourceIndex = -1;
        ReleaseCapture();

        if (!g_isMiniMode && clickedIdx >= 0 && clickedIdx < (int)g_displayItems.size() &&
            !g_displayItems[clickedIdx].groupUid.empty()) {
            StartGroupRename(std::string(g_displayItems[clickedIdx].groupUid));
            return true;
        }

        if (!g_isMiniMode && Selection::Count()) {
            Selection::Clear();
            InvalidateRect(hWnd, nullptr, FALSE);
        }

        if (g_isMiniMode && clickedIdx >= 0 && clickedIdx < (int)g_displayItems.size()) {
            int targetTaskId = g_displayItems[clickedIdx].task.id;
            g_store.SetGroupCollapsed(std::string(g_displayItems[clickedIdx].task.group_uid), false); // It needs a row.
            g_viewMode = ViewMode::ActiveTasks;
            ExitMiniMode(false);
            SetForegroundWindow(g_hWnd);
            for (size_t j = 0; j < g_displayItems.size(); ++j) {
                if (!g_displayItems[j].isHeader && g_displayItems[j].task.id == targetTaskId) {
                    EnsureVisible((int)j);
                    StartInlineEdit((int)j);
                    break;
                }
            }
            return true;
        }
    }

    return false;
}

bool HandleCommand(HWND hWnd, int id) {
    if (id == IDC_ADD_TASK_BTN) {
        if (!g_hEdit || g_viewMode != ViewMode::ActiveTasks) return true;
        int textLength = GetWindowTextLengthW(g_hEdit);
        std::vector<wchar_t> textBuffer(textLength + 1);
        GetWindowTextW(g_hEdit, textBuffer.data(), textLength + 1);
        std::wstring taskText = textBuffer.data();
        while (!taskText.empty() && std::iswspace(taskText.front())) taskText.erase(taskText.begin());
        while (!taskText.empty() && std::iswspace(taskText.back())) taskText.pop_back();
        if (taskText.empty()) {
            SetFocus(g_hEdit);
            return true;
        }

        const int newTaskId = g_store.Add(taskText, g_syncSelection);
        SyncPicker::ResetSelection();
        if (newTaskId != 0) g_sessionActiveTaskIds.insert(g_sessionActiveTaskIds.begin(), newTaskId);
        SetWindowTextW(g_hEdit, L"");
        g_scrollY = 0;
        g_selectedIndex = -1;
        UpdateControlsVisibility();
        RecalculateLayout();
        SetFocus(g_hEdit);
        InvalidateRect(hWnd, nullptr, TRUE);
        return true;
    } else if (id == IDC_CLOSE_BTN) {
        if (g_pinMode) {
            EnterMiniMode();
        } else {
            HideAppWindow();
        }
        return true;
    } else if (id == IDC_PIN_BTN) {
        g_pinMode = !g_pinMode;
        g_miniPositionValid = false;
        if (g_hPinBtn) InvalidateRect(g_hPinBtn, nullptr, TRUE);
        return true;
    } else if (id == IDC_FOCUS_MODE_BTN) {
        FocusMode::Toggle();
        return true;
    } else if (id == IDC_SYNC_TOGGLE_BTN) {
        SyncPicker::HandleClick(hWnd, g_hSyncToggleBtn);
        SetFocus(g_viewMode == ViewMode::Recurring ? g_hSyncToggleBtn : g_hEdit);
        return true;
    } else if (id == IDC_SETTINGS_BTN) {
        ShowSettingsDialog(hWnd);
        return true;
    } else if (id == IDC_TIME_HISTORY_BTN) {
        ShowWorkHistory(hWnd);
        return true;
    } else if (id == IDC_TIMER_BTN) {
        CommitInlineEdit();
        g_viewMode = ViewMode::IntervalTimer;
        g_scrollY = 0;
        g_selectedIndex = -1;
        UpdateControlsVisibility();
        RecalculateLayout();
        if (g_hTimerBtn) InvalidateRect(g_hTimerBtn, nullptr, TRUE);
        InvalidateRect(hWnd, nullptr, TRUE);
        return true;
    } else if (WorkTracking::HandleCommand(static_cast<WORD>(id))) {
        return true;
    } else if (id == IDC_STOP_WORK_BTN) {
        SetWorkMeasurementStopped(!g_workMeasurementStopped);
        return true;
    } else if (id == IDC_MANUAL_WORK_BTN) {
        std::string date;
        int seconds = 0;
        if (ShowManualWorkDialog(hWnd, g_store.manual_work_history, date, seconds)) {
            g_store.SetManualWork(date, seconds);
            RecalculateLayout();
            InvalidateRect(hWnd, nullptr, FALSE);
        }
        return true;
    } else if (id == IDC_TOGGLE_VIEW_BTN) {
        CommitInlineEdit();
        if (g_viewMode == ViewMode::IntervalTimer || g_viewMode == ViewMode::Recurring) {
            g_viewMode = ViewMode::ActiveTasks;
        } else if (g_viewMode == ViewMode::ActiveTasks) {
            g_viewMode = ViewMode::CompletedTasks;
        } else {
            g_viewMode = ViewMode::ActiveTasks;
        }
        g_scrollY = 0;
        g_selectedIndex = -1;
        UpdateControlsVisibility();
        RecalculateLayout();
        if (g_hTimerBtn) InvalidateRect(g_hTimerBtn, nullptr, TRUE);
        InvalidateRect(hWnd, nullptr, TRUE);
        return true;
    } else if (id == IDC_SETTINGS_BTN) {
        ShowSettingsDialog(hWnd);
        return true;
    } else if (id == IDM_TRAY_OPEN) {
        if (g_isMiniMode) {
            ExitMiniMode(false);
        }
        g_viewMode = ViewMode::ActiveTasks;
        ShowAppWindow();
        return true;
    } else if (id == IDM_TRAY_COMPLETED) {
        if (g_isMiniMode) {
            ExitMiniMode(false);
        }
        g_viewMode = ViewMode::CompletedTasks;
        ShowAppWindow();
        return true;
    } else if (id == IDM_TRAY_TIMER) {
        if (g_isMiniMode) {
            ExitMiniMode(false);
        }
        g_viewMode = ViewMode::IntervalTimer;
        ShowAppWindow();
        return true;
    } else if (id == IDM_TRAY_PIN) {
        if (!g_pinMode) {
            ShowPinWindow();
            return true;
        }
        // Like the PIN window's own "PIN mód ki" button: the PIN window closes to the tray.
        g_pinMode = false;
        g_miniPositionValid = false;
        if (g_hPinBtn) InvalidateRect(g_hPinBtn, nullptr, TRUE);
        if (g_isMiniMode && IsWindowVisible(hWnd)) HideAppWindow();
        return true;
    } else if (id == IDM_TRAY_MUTE) {
        AudioCue::ToggleSounds();
        StateToast::ShowToggled(PinButtons::Mute);
        return true;
    } else if (id == IDM_TRAY_FOCUS) {
        FocusMode::Toggle();
        StateToast::ShowToggled(PinButtons::Focus);
        return true;
    } else if (id == IDM_TRAY_AUTORUN) {
        bool current = IsAutoRunEnabled();
        SetAutoRun(!current);
        return true;
    } else if (id == IDM_TRAY_EXIT) {
        DestroyWindow(hWnd);
        return true;
    }
    return false;
}

// Returns the color of the parent surface behind an owner-drawn button, so the
// area outside the rounded corners blends in instead of showing stale pixels.
static COLORREF GetButtonSurfaceColor(UINT ctlId, const ThemeColors& th) {
    switch (ctlId) {
    case IDC_ADD_TASK_BTN:
    case IDC_SYNC_TOGGLE_BTN:
    case IDC_RECURRING_UNIT_BTN:
    case IDC_RECURRING_SAVE_BTN:
    case IDC_RECURRING_CANCEL_BTN:
        return th.bgSubBar;
    case IDC_CLEANUP_BTN:
    case IDC_SEARCH_BTN:
    case IDC_SEARCH_CLOSE_BTN:
        return Cleanup::SurfaceColor();
    case IDC_TIMER_START_BTN:
    case IDC_TIMER_PAUSE_BTN:
    case IDC_TIMER_NEXT_BTN:
    case IDC_TIMER_2020_CHECK:
    case IDC_TIMER_STRICT_CHECK:
    case IDC_TIMER_AUTO_REST_CHECK:
        return th.bgWindow;
    default:
        if (g_viewMode == ViewMode::WorkHistory) {
            return (ctlId == IDC_STOP_WORK_BTN || ctlId == IDC_WORK_TRACKING_BTN)
                ? GetHistoryColors(g_themeMode).background
                : GetHistoryColors(g_themeMode).header;
        }
        return th.bgHeader;
    }
}

void FillButtonSurface(const DRAWITEMSTRUCT* pDIS) {
    HBRUSH surfaceBrush = CreateSolidBrush(GetButtonSurfaceColor(pDIS->CtlID, GetThemeColors(g_themeMode)));
    FillRect(pDIS->hDC, &pDIS->rcItem, surfaceBrush);
    DeleteObject(surfaceBrush);
}

bool HandleDrawItem(HWND /*hWnd*/, DRAWITEMSTRUCT* pDIS) {
    if (!pDIS) return false;
    if (RecurringView::HandleDrawItem(pDIS)) return true;
    ThemeColors th = GetThemeColors(g_themeMode);
    bool isSelected = (pDIS->itemState & ODS_SELECTED) != 0;
    bool isPink = g_themeMode == ThemeMode::Pink;
    COLORREF pinkButtonBg = RGB(183, 0, 99);
    COLORREF restingBorder = g_themeMode == ThemeMode::Light ? RGB(148, 163, 184) : th.borderSep;

    if (pDIS->CtlID == IDC_TIMER_2020_CHECK || pDIS->CtlID == IDC_TIMER_STRICT_CHECK ||
        pDIS->CtlID == IDC_TIMER_AUTO_REST_CHECK) {
        const bool isDisabled = (pDIS->itemState & ODS_DISABLED) != 0;
        const bool isChecked = pDIS->CtlID == IDC_TIMER_2020_CHECK
            ? g_store.timer_2020_enabled
            : pDIS->CtlID == IDC_TIMER_AUTO_REST_CHECK ? g_store.timer_auto_rest : g_store.timer_strict_mode;
        const COLORREF textColor = isDisabled ? th.textSecondary : th.textPrimary;
        HBRUSH backgroundBrush = CreateSolidBrush(th.bgWindow);
        FillRect(pDIS->hDC, &pDIS->rcItem, backgroundBrush);
        DeleteObject(backgroundBrush);

        RECT checkRect = pDIS->rcItem;
        checkRect.left += 5; // 3 px inside the focus frame, as above and below.
        checkRect.top += ((checkRect.bottom - checkRect.top) - 18) / 2;
        checkRect.right = checkRect.left + 18;
        checkRect.bottom = checkRect.top + 18;

        SetBkMode(pDIS->hDC, TRANSPARENT);
        HGDIOBJ oldBrush = SelectObject(pDIS->hDC, GetStockObject(NULL_BRUSH));
        HPEN borderPen = CreatePen(PS_SOLID, 1, isDisabled ? th.textSecondary : th.checkActiveBorder);
        HGDIOBJ oldPen = SelectObject(pDIS->hDC, borderPen);
        Rectangle(pDIS->hDC, checkRect.left, checkRect.top, checkRect.right, checkRect.bottom);
        SelectObject(pDIS->hDC, oldPen);
        DeleteObject(borderPen);

        if (isChecked) {
            HPEN checkPen = CreatePen(PS_SOLID, 2, textColor);
            oldPen = SelectObject(pDIS->hDC, checkPen);
            MoveToEx(pDIS->hDC, checkRect.left + 4, checkRect.top + 9, nullptr);
            LineTo(pDIS->hDC, checkRect.left + 7, checkRect.top + 13);
            LineTo(pDIS->hDC, checkRect.left + 14, checkRect.top + 4);
            SelectObject(pDIS->hDC, oldPen);
            DeleteObject(checkPen);
        }

        SetTextColor(pDIS->hDC, textColor);
        HFONT font = (HFONT)SendMessageW(pDIS->hwndItem, WM_GETFONT, 0, 0);
        HGDIOBJ oldFont = font ? SelectObject(pDIS->hDC, font) : nullptr;
        wchar_t label[128]{};
        GetWindowTextW(pDIS->hwndItem, label, _countof(label));
        RECT textRect = pDIS->rcItem;
        textRect.left = checkRect.right + 8;
        DrawTextW(pDIS->hDC, label, -1, &textRect,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (pDIS->itemState & ODS_FOCUS) {
            RECT focusRect = pDIS->rcItem;
            InflateRect(&focusRect, -1, -1);
            DrawFocusRect(pDIS->hDC, &focusRect);
        }
        if (oldFont) SelectObject(pDIS->hDC, oldFont);
        SelectObject(pDIS->hDC, oldBrush);
        return true;
    }

    bool isTextButton = pDIS->CtlID == IDC_TIME_HISTORY_BTN || pDIS->CtlID == IDC_MANUAL_WORK_BTN ||
        pDIS->CtlID == IDC_STOP_WORK_BTN || pDIS->CtlID == IDC_WORK_TRACKING_BTN ||
        pDIS->CtlID == IDC_TOGGLE_VIEW_BTN || pDIS->CtlID == IDC_TIMER_START_BTN ||
        pDIS->CtlID == IDC_TIMER_PAUSE_BTN || pDIS->CtlID == IDC_TIMER_NEXT_BTN ||
        pDIS->CtlID == IDC_CLOSE_BTN ||
        pDIS->CtlID == IDC_ADD_TASK_BTN || pDIS->CtlID == IDC_CLEANUP_BTN ||
        pDIS->CtlID == IDC_SEARCH_BTN || pDIS->CtlID == IDC_SEARCH_CLOSE_BTN ||
        pDIS->CtlID == IDC_RECURRING_UNIT_BTN || pDIS->CtlID == IDC_RECURRING_SAVE_BTN ||
        pDIS->CtlID == IDC_RECURRING_CANCEL_BTN;
    if (isTextButton) {
        bool isDark = g_themeMode == ThemeMode::Dark;
        bool isMeasurementStopped = pDIS->CtlID == IDC_STOP_WORK_BTN && g_workMeasurementStopped;
        COLORREF buttonBg = isMeasurementStopped ? RGB(220, 38, 38)
            : (isPink ? pinkButtonBg
                : (isDark ? RGB(60, 60, 60) : (isSelected ? th.bgCardHover : th.bgHeader)));
        COLORREF buttonText = isMeasurementStopped ? RGB(0, 0, 0)
            : (isPink || isDark ? RGB(255, 255, 255) : th.textPrimary);
        COLORREF buttonBorder = isMeasurementStopped ? RGB(255, 255, 255)
            : (isPink ? (isSelected ? th.bgHeader : th.borderCard)
                : (isDark ? RGB(82, 82, 82) : (isSelected ? th.borderCardHover : restingBorder)));
        buttonBg = ButtonHover::Background(pDIS->hwndItem, buttonBg);
        HBRUSH brush = CreateSolidBrush(buttonBg);
        HPEN pen = CreatePen(PS_SOLID, 1, buttonBorder);
        HGDIOBJ oldBrush = SelectObject(pDIS->hDC, brush);
        HGDIOBJ oldPen = SelectObject(pDIS->hDC, pen);
        RoundRect(pDIS->hDC, pDIS->rcItem.left, pDIS->rcItem.top,
            pDIS->rcItem.right, pDIS->rcItem.bottom, 6, 6);
        SelectObject(pDIS->hDC, oldBrush);
        SelectObject(pDIS->hDC, oldPen);
        DeleteObject(brush);
        DeleteObject(pen);

        wchar_t label[128]{};
        GetWindowTextW(pDIS->hwndItem, label, _countof(label));
        SetBkMode(pDIS->hDC, TRANSPARENT);
        SetTextColor(pDIS->hDC, buttonText);
        HFONT font = (HFONT)SendMessageW(pDIS->hwndItem, WM_GETFONT, 0, 0);
        HGDIOBJ oldFont = font ? SelectObject(pDIS->hDC, font) : nullptr;
        RECT textRect = pDIS->rcItem;
        InflateRect(&textRect, -4, -2);
        DrawTextW(pDIS->hDC, label, -1, &textRect,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (pDIS->CtlID == IDC_SEARCH_BTN) DrawSearchIcon(pDIS->hDC, pDIS->rcItem, buttonText);
        if ((pDIS->CtlID == IDC_TIMER_START_BTN || pDIS->CtlID == IDC_TIMER_PAUSE_BTN ||
            pDIS->CtlID == IDC_TIMER_NEXT_BTN || pDIS->CtlID == IDC_RECURRING_UNIT_BTN ||
            pDIS->CtlID == IDC_RECURRING_SAVE_BTN || pDIS->CtlID == IDC_RECURRING_CANCEL_BTN) &&
            (pDIS->itemState & ODS_FOCUS)) {
            RECT focusRect = pDIS->rcItem;
            InflateRect(&focusRect, -4, -4);
            DrawFocusRect(pDIS->hDC, &focusRect);
        }
        if (oldFont) SelectObject(pDIS->hDC, oldFont);
        return true;
    }

    // Icon buttons share the dark theme's gray of the other header buttons.
    const bool isDarkTheme = g_themeMode == ThemeMode::Dark;
    const COLORREF iconButtonBg = isPink ? pinkButtonBg
        : (isDarkTheme ? RGB(60, 60, 60) : (isSelected ? th.bgCardHover : th.bgHeader));
    const COLORREF iconButtonBorder = isSelected ? th.borderCardHover
        : (isDarkTheme ? RGB(82, 82, 82) : restingBorder);

    if (pDIS->CtlID == IDC_FOCUS_MODE_BTN) {
        COLORREF bgBtn = ButtonHover::Background(pDIS->hwndItem, g_focusMode ? RGB(30, 58, 138) : iconButtonBg);
        COLORREF borderBtn = g_focusMode ? RGB(30, 64, 175) : iconButtonBorder;
        COLORREF iconColor = isPink || g_focusMode ? RGB(255, 255, 255)
            : (isSelected ? th.textPrimary : th.textSecondary);
        HBRUSH hBr = CreateSolidBrush(bgBtn);
        HPEN hPen = CreatePen(PS_SOLID, 1, borderBtn);
        HGDIOBJ hOldBr = SelectObject(pDIS->hDC, hBr);
        HGDIOBJ hOldPen = SelectObject(pDIS->hDC, hPen);
        RoundRect(pDIS->hDC, pDIS->rcItem.left, pDIS->rcItem.top,
            pDIS->rcItem.right, pDIS->rcItem.bottom, 6, 6);
        SelectObject(pDIS->hDC, hOldBr);
        SelectObject(pDIS->hDC, hOldPen);
        DeleteObject(hBr);
        DeleteObject(hPen);
        DrawFocusIcon(pDIS->hDC, pDIS->rcItem, iconColor);
        return true;
    } else if (pDIS->CtlID == IDC_PIN_BTN) {
        bool isPinned = g_pinMode;
        COLORREF bgBtn;
        COLORREF borderBtn;
        COLORREF pinColor;

        if (isPinned) {
            bgBtn = RGB(30, 58, 138);
            borderBtn = RGB(30, 64, 175);
            pinColor = RGB(255, 255, 255);
        } else if (isSelected) {
            bgBtn = isPink ? pinkButtonBg : th.bgCardHover;
            borderBtn = th.borderCardHover;
            pinColor = isPink ? RGB(255, 255, 255) : th.textPrimary;
        } else {
            bgBtn = isPink ? pinkButtonBg : th.bgHeader;
            borderBtn = restingBorder;
            pinColor = isPink ? RGB(255, 255, 255) : th.textSecondary;
        }
        bgBtn = ButtonHover::Background(pDIS->hwndItem, bgBtn);

        HBRUSH hBr = CreateSolidBrush(bgBtn);
        HPEN hPen = CreatePen(PS_SOLID, 1, borderBtn);
        HGDIOBJ hOldBr = SelectObject(pDIS->hDC, hBr);
        HGDIOBJ hOldPen = SelectObject(pDIS->hDC, hPen);
        RoundRect(pDIS->hDC, pDIS->rcItem.left, pDIS->rcItem.top, pDIS->rcItem.right, pDIS->rcItem.bottom, 6, 6);
        SelectObject(pDIS->hDC, hOldBr);
        SelectObject(pDIS->hDC, hOldPen);
        DeleteObject(hBr);
        DeleteObject(hPen);

        RECT rcPin = pDIS->rcItem;
        if (isSelected) OffsetRect(&rcPin, 1, 1);
        DrawPinIcon(pDIS->hDC, rcPin, pinColor, isPinned);
        return true;
    } else if (pDIS->CtlID == IDC_TIMER_BTN) {
        const bool selected = g_viewMode == ViewMode::IntervalTimer;
        COLORREF bgBtn = selected ? RGB(30, 58, 138)
            : (isPink ? pinkButtonBg : (isDarkTheme ? RGB(60, 60, 60) : th.bgHeader));
        COLORREF borderBtn = selected ? RGB(30, 64, 175) : (isDarkTheme ? RGB(82, 82, 82) : restingBorder);
        bgBtn = ButtonHover::Background(pDIS->hwndItem, bgBtn);
        COLORREF iconColor = selected || isPink ? RGB(255, 255, 255) : th.textSecondary;
        HBRUSH brush = CreateSolidBrush(bgBtn);
        HPEN pen = CreatePen(PS_SOLID, 1, borderBtn);
        HGDIOBJ oldBrush = SelectObject(pDIS->hDC, brush);
        HGDIOBJ oldPen = SelectObject(pDIS->hDC, pen);
        RoundRect(pDIS->hDC, pDIS->rcItem.left, pDIS->rcItem.top,
            pDIS->rcItem.right, pDIS->rcItem.bottom, 6, 6);
        SelectObject(pDIS->hDC, oldBrush);
        SelectObject(pDIS->hDC, oldPen);
        DeleteObject(brush);
        DeleteObject(pen);
        RECT iconRect = pDIS->rcItem;
        if (isSelected) OffsetRect(&iconRect, 1, 1);
        DrawTimerIcon(pDIS->hDC, iconRect, iconColor);
        return true;
    } else if (pDIS->CtlID == IDC_SETTINGS_BTN) {
        const bool active = g_settingsOpen;
        COLORREF bgBtn = active ? RGB(30, 58, 138)
            : (isPink ? pinkButtonBg
                : (isDarkTheme ? RGB(60, 60, 60) : (isSelected ? RGB(226, 232, 240) : RGB(248, 250, 252))));
        COLORREF borderBtn = active ? RGB(30, 64, 175)
            : (isDarkTheme ? RGB(82, 82, 82) : (isPink ? th.borderSep : restingBorder));
        bgBtn = ButtonHover::Background(pDIS->hwndItem, bgBtn);
        COLORREF iconColor = active || isPink ? RGB(255, 255, 255)
            : (isDarkTheme ? th.textSecondary : RGB(71, 85, 105));

        HBRUSH hBr = CreateSolidBrush(bgBtn);
        HPEN hPen = CreatePen(PS_SOLID, 1, borderBtn);
        HGDIOBJ hOldBr = SelectObject(pDIS->hDC, hBr);
        HGDIOBJ hOldPen = SelectObject(pDIS->hDC, hPen);
        RoundRect(pDIS->hDC, pDIS->rcItem.left, pDIS->rcItem.top, pDIS->rcItem.right, pDIS->rcItem.bottom, 6, 6);
        SelectObject(pDIS->hDC, hOldBr);
        SelectObject(pDIS->hDC, hOldPen);
        DeleteObject(hBr);
        DeleteObject(hPen);

        RECT rcIcon = pDIS->rcItem;
        if (isSelected) OffsetRect(&rcIcon, 1, 1);
        DrawSettingsIcon(pDIS->hDC, rcIcon, iconColor, bgBtn);
        return true;
    } else if (pDIS->CtlID == IDC_SYNC_TOGGLE_BTN) {
        COLORREF bgBtn;
        COLORREF borderBtn;
        COLORREF cloudColor;

        const int selectedCount = SyncPicker::SelectedCount();
        if (selectedCount > 0) {
            bgBtn = RGB(30, 58, 138);
            borderBtn = RGB(30, 64, 175);
            cloudColor = RGB(255, 255, 255);
        } else if (isPink) {
            bgBtn = pinkButtonBg;
            borderBtn = th.borderCard;
            cloudColor = RGB(255, 255, 255);
        } else if (isSelected) {
            bgBtn = isDarkTheme ? RGB(60, 60, 60) : th.bgCardHover;
            borderBtn = th.borderCardHover;
            cloudColor = th.textPrimary;
        } else {
            bgBtn = isDarkTheme ? RGB(60, 60, 60) : th.bgCard;
            borderBtn = isDarkTheme ? RGB(82, 82, 82) : restingBorder;
            cloudColor = th.textSecondary;
        }

        HBRUSH hBr = CreateSolidBrush(bgBtn);
        HPEN hPen = CreatePen(PS_SOLID, 1, borderBtn);
        HGDIOBJ hOldBr = SelectObject(pDIS->hDC, hBr);
        HGDIOBJ hOldPen = SelectObject(pDIS->hDC, hPen);
        RoundRect(pDIS->hDC, pDIS->rcItem.left, pDIS->rcItem.top, pDIS->rcItem.right, pDIS->rcItem.bottom, 6, 6);
        SelectObject(pDIS->hDC, hOldBr);
        SelectObject(pDIS->hDC, hOldPen);
        DeleteObject(hBr);
        DeleteObject(hPen);

        RECT rcCloud = pDIS->rcItem;
        if (isSelected) OffsetRect(&rcCloud, 1, 1);
        DrawCloudIcon(pDIS->hDC, rcCloud, cloudColor, true);
        if (SyncPicker::ShowCounts()) {
            SyncPicker::DrawCloudCount(pDIS->hDC, rcCloud, selectedCount, RGB(0, 0, 0));
        }
        if ((pDIS->itemState & ODS_FOCUS) && g_viewMode == ViewMode::Recurring) {
            RECT focusRect = pDIS->rcItem;
            InflateRect(&focusRect, -3, -3);
            DrawFocusRect(pDIS->hDC, &focusRect);
        }
        return true;
    }
    return false;
}

bool HandleAppTray(HWND hWnd, LPARAM lParam) {
    if (lParam == WM_LBUTTONUP) {
        ToggleWindow();
        return true;
    } else if (lParam == WM_RBUTTONUP) {
        POINT pt;
        GetCursorPos(&pt);
        g_inContextMenu = true;
        HMENU hMenu = CreatePopupMenu();
        const std::wstring openLabel = L"Megnyitás" + Hotkeys::Suffix(Hotkeys::ActionWindow);
        InsertMenuW(hMenu, 0, MF_BYPOSITION | MF_STRING, IDM_TRAY_OPEN, openLabel.c_str());
        InsertMenuW(hMenu, 1, MF_BYPOSITION | MF_STRING, IDM_TRAY_COMPLETED, L"Elkészült feladatok...");
        InsertMenuW(hMenu, 2, MF_BYPOSITION | MF_STRING, IDM_TRAY_TIMER, L"Időzítő");
        InsertMenuW(hMenu, 3, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);

        UINT uPinCheck = g_pinMode ? MF_CHECKED : MF_UNCHECKED;
        const std::wstring pinLabel = L"PIN mód" + Hotkeys::Suffix(Hotkeys::ActionPin);
        InsertMenuW(hMenu, 4, MF_BYPOSITION | MF_STRING | uPinCheck, IDM_TRAY_PIN, pinLabel.c_str());

        UINT uMuteCheck = g_store.sounds_enabled ? MF_UNCHECKED : MF_CHECKED;
        const std::wstring muteLabel = L"Hangok némítása" + Hotkeys::Suffix(Hotkeys::ActionMute);
        InsertMenuW(hMenu, 5, MF_BYPOSITION | MF_STRING | uMuteCheck, IDM_TRAY_MUTE, muteLabel.c_str());

        UINT uFocusCheck = g_focusMode ? MF_CHECKED : MF_UNCHECKED;
        const std::wstring focusLabel = L"Fókusz mód" + Hotkeys::Suffix(Hotkeys::ActionFocus);
        InsertMenuW(hMenu, 6, MF_BYPOSITION | MF_STRING | uFocusCheck, IDM_TRAY_FOCUS, focusLabel.c_str());

        InsertMenuW(hMenu, 7, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
        UINT uCheck = IsAutoRunEnabled() ? MF_CHECKED : MF_UNCHECKED;
        InsertMenuW(hMenu, 8, MF_BYPOSITION | MF_STRING | uCheck, IDM_TRAY_AUTORUN, L"Indítás a Windows-zal");
        InsertMenuW(hMenu, 9, MF_BYPOSITION | MF_STRING, IDM_TRAY_EXIT, L"Kilépés");

        SetForegroundWindow(hWnd);
        TrackPopupMenu(hMenu, TPM_RIGHTALIGN | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hWnd, nullptr);
        DestroyMenu(hMenu);
        g_inContextMenu = false;
        return true;
    }
    return false;
}
