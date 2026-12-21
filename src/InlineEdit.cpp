#include "InlineEdit.h"
#include "Selection.h"
#include "AppState.h"
#include "GroupTarget.h"
#include "GroupView.h"
#include "Layout.h"
#include "MainWindow.h"
#include <commctrl.h>
#include <cctype>
#include <cwctype>

namespace {
constexpr int kGroupEditId = -2; // In g_editingTaskId: not -1, so sync checks wait for this edit too.
std::string g_editingGroupUid;
std::optional<GroupSnapshot> g_groupUndo; // Set while naming a group that was just created.

RECT GroupEditRect(const DisplayItem& header) {
    return { header.rect.left + GroupView::NAME_LEFT - 2, header.rect.top + 1 - g_scrollY,
        header.rect.right - 5, header.rect.bottom - 1 - g_scrollY };
}

void DeletePreviousWord(HWND hEdit) {
    DWORD selectionStart = 0;
    DWORD selectionEnd = 0;
    SendMessageW(hEdit, EM_GETSEL, (WPARAM)&selectionStart, (LPARAM)&selectionEnd);

    if (selectionStart == selectionEnd) {
        int textLength = GetWindowTextLengthW(hEdit);
        std::vector<wchar_t> text(textLength + 1);
        GetWindowTextW(hEdit, text.data(), textLength + 1);

        while (selectionStart > 0 && iswspace(text[selectionStart - 1])) --selectionStart;
        while (selectionStart > 0 && !iswspace(text[selectionStart - 1])) --selectionStart;
    }

    if (selectionStart != selectionEnd) {
        SendMessageW(hEdit, EM_SETSEL, selectionStart, selectionEnd);
        SendMessageW(hEdit, EM_REPLACESEL, TRUE, (LPARAM)L"");
    }
}
}

LRESULT CALLBACK EditSubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR /*uIdSubclass*/, DWORD_PTR /*dwRefData*/) {
    if (uMsg == WM_KILLFOCUS) GroupTarget::EditLostFocus(hWnd);
    if (uMsg == WM_SETFOCUS && g_selectedIndex != -1) {
        Selection::Clear();
        g_selectedIndex = -1;
        InvalidateRect(g_hWnd, nullptr, FALSE);
    }

    // Ctrl+Enter arrives as a line feed (0x0A).
    if (uMsg == WM_CHAR && (wParam == VK_RETURN || wParam == 0x0A || wParam == VK_TAB || wParam == 0x7F)) {
        if (wParam == 0x7F) DeletePreviousWord(hWnd);
        return 0;
    } else if (uMsg == WM_KEYDOWN) {
        if (wParam == VK_RETURN) {
            // Ctrl+Enter: like the repeat button, takes the text over to the scheduled tasks.
            const int command = (GetKeyState(VK_CONTROL) & 0x8000) ? IDC_RECURRING_BTN : IDC_ADD_TASK_BTN;
            SendMessageW(g_hWnd, WM_COMMAND, MAKEWPARAM(command, BN_CLICKED), 0);
            return 0;
        } else if (wParam == VK_ESCAPE) {
            if (GroupTarget::Clear()) {
                // The first Esc only drops the target group.
            } else if (g_pinMode && !g_isMiniMode) {
                EnterMiniMode();
            } else if (!g_pinMode) {
                HideAppWindow();
            }
            return 0;
        } else if (wParam == VK_TAB) {
            if (!g_displayItems.empty()) {
                g_selectedIndex = -1;
                for (size_t i = 0; i < g_displayItems.size(); ++i) {
                    if (!g_displayItems[i].isHeader) {
                        g_selectedIndex = (int)i;
                        break;
                    }
                }
                if (g_selectedIndex != -1) {
                    EnsureVisible(g_selectedIndex);
                    SetFocus(g_hWnd);
                    InvalidateRect(g_hWnd, nullptr, FALSE);
                    return 0;
                }
            }
            if (g_hAddBtn && IsWindowVisible(g_hAddBtn)) SetFocus(g_hAddBtn);
            return 0;
        }
    }
    return DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

LRESULT CALLBACK InlineEditSubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR /*uIdSubclass*/, DWORD_PTR /*dwRefData*/) {
    if (uMsg == WM_CHAR && wParam == 0x7F) {
        DeletePreviousWord(hWnd);
        return 0;
    } else if (uMsg == WM_KEYDOWN) {
        if (wParam == VK_RETURN) {
            CommitInlineEdit();
            return 0;
        } else if (wParam == VK_ESCAPE) {
            CancelInlineEdit();
            return 0;
        }
    } else if (uMsg == WM_KILLFOCUS) {
        CommitInlineEdit();
        return 0;
    }
    return DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

void StartInlineEdit(int itemIndex) {
    if (itemIndex < 0 || itemIndex >= (int)g_displayItems.size()) return;
    const auto& targetItem = g_displayItems[itemIndex];
    if (targetItem.isHeader || targetItem.task.completed) return;

    if (g_editingTaskId == targetItem.task.id) {
        return;
    }

    int targetTaskId = targetItem.task.id;
    CommitInlineEdit();
    Selection::Clear();

    int resolvedIndex = -1;
    for (size_t i = 0; i < g_displayItems.size(); ++i) {
        if (!g_displayItems[i].isHeader && g_displayItems[i].task.id == targetTaskId) {
            resolvedIndex = (int)i;
            break;
        }
    }
    if (resolvedIndex == -1) return;

    const auto& item = g_displayItems[resolvedIndex];
    g_editingTaskId = item.task.id;
    g_selectedIndex = resolvedIndex;

    RECT r = item.textRect;
    r.top -= g_scrollY;
    r.bottom -= g_scrollY;
    int editH = 24;
    int editY = r.top + (r.bottom - r.top - editH) / 2;

    HINSTANCE hInst = GetModuleHandle(nullptr);
    g_hInlineEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", item.task.text.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        UiScale::Px(r.left - 2), UiScale::Px(editY), UiScale::Px((r.right - r.left) + 4), UiScale::Px(editH),
        g_hWnd, (HMENU)IDC_INLINE_EDIT, hInst, nullptr);

    UiScale::SetControlFont(g_hInlineEdit, 17);
    SendMessageW(g_hInlineEdit, EM_SETSEL, 0, -1);
    SetWindowSubclass(g_hInlineEdit, InlineEditSubclassProc, 0, 0);
    RECT itemRect = item.rect;
    itemRect.top -= g_scrollY;
    itemRect.bottom -= g_scrollY;
    UiScale::Invalidate(g_hWnd, &itemRect, FALSE);
    UpdateWindow(g_hWnd);
    SetFocus(g_hInlineEdit);
}

void StartGroupRename(const std::string& groupUid, std::optional<GroupSnapshot> undo) {
    CommitInlineEdit();
    Selection::Clear();
    int index = -1;
    for (size_t i = 0; i < g_displayItems.size(); ++i) {
        if (g_displayItems[i].groupUid == groupUid) {
            index = static_cast<int>(i);
            break;
        }
    }
    if (index == -1) return;

    EnsureVisible(index);
    const DisplayItem& header = g_displayItems[index];
    g_editingTaskId = kGroupEditId;
    g_editingGroupUid = groupUid;
    g_groupUndo = std::move(undo);
    g_selectedIndex = index; // UpdateInlineEditPos follows this row.

    const RECT r = GroupEditRect(header);
    g_hInlineEdit = CreateWindowExW(0, L"EDIT", header.headerText.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        UiScale::Px(r.left), UiScale::Px(r.top), UiScale::Px(r.right - r.left), UiScale::Px(r.bottom - r.top),
        g_hWnd, (HMENU)IDC_INLINE_EDIT, GetModuleHandle(nullptr), nullptr);
    UiScale::SetControlFont(g_hInlineEdit, 15);
    SendMessageW(g_hInlineEdit, EM_SETSEL, 0, -1);
    SetWindowSubclass(g_hInlineEdit, InlineEditSubclassProc, 0, 0);
    InvalidateRect(g_hWnd, nullptr, FALSE);
    UpdateWindow(g_hWnd);
    SetFocus(g_hInlineEdit);
}

void CommitInlineEdit() {
    if (!g_hInlineEdit || g_editingTaskId == -1) return;

    HWND hEdit = g_hInlineEdit;
    g_hInlineEdit = nullptr;
    int taskId = g_editingTaskId;
    g_editingTaskId = -1;
    g_lastCommittedTaskId = taskId;
    g_groupUndo.reset();
    g_lastCommitTick = GetTickCount64();

    int len = GetWindowTextLengthW(hEdit);
    std::vector<wchar_t> buf(len + 1);
    GetWindowTextW(hEdit, buf.data(), len + 1);
    DestroyWindow(hEdit);

    std::wstring text = buf.data();
    while (!text.empty() && iswspace(text.front())) text.erase(text.begin());
    while (!text.empty() && iswspace(text.back())) text.pop_back();

    if (taskId == kGroupEditId) {
        g_selectedIndex = -1;
        if (!text.empty()) g_store.RenameGroup(g_editingGroupUid, text);
    } else if (!text.empty()) {
        g_store.UpdateText(taskId, text);
    }
    RecalculateLayout();
    SetFocus(g_hWnd);
    InvalidateRect(g_hWnd, nullptr, TRUE);
}

void CancelInlineEdit() {
    if (!g_hInlineEdit) return;
    HWND hEdit = g_hInlineEdit;
    g_hInlineEdit = nullptr;
    if (g_editingTaskId == kGroupEditId) g_selectedIndex = -1;
    g_editingTaskId = -1;
    g_lastCommittedTaskId = -1;
    DestroyWindow(hEdit);
    if (g_groupUndo) {
        g_store.RestoreGroups(g_sessionActiveTaskIds, std::move(*g_groupUndo));
        g_groupUndo.reset();
        g_store.active_order = g_sessionActiveTaskIds;
        g_store.SaveLocal();
        RecalculateLayout();
    }
    SetFocus(g_hWnd);
    InvalidateRect(g_hWnd, nullptr, TRUE);
}

void UpdateInlineEditPos() {
    if (g_hInlineEdit && g_selectedIndex >= 0 && g_selectedIndex < (int)g_displayItems.size()) {
        if (g_editingTaskId == kGroupEditId) {
            const RECT edit = GroupEditRect(g_displayItems[g_selectedIndex]);
            UiScale::Place(g_hInlineEdit, nullptr, edit.left, edit.top, edit.right - edit.left,
                edit.bottom - edit.top, SWP_NOZORDER);
            return;
        }
        RECT r = g_displayItems[g_selectedIndex].textRect;
        r.top -= g_scrollY;
        r.bottom -= g_scrollY;
        int editH = 24;
        int editY = r.top + (r.bottom - r.top - editH) / 2;
        UiScale::Place(g_hInlineEdit, nullptr, r.left - 2, editY, (r.right - r.left) + 4, editH, SWP_NOZORDER);
    }
}
