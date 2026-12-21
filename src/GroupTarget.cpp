#include "GroupTarget.h"
#include "AppState.h"
#include "Drawing.h"
#include "HoverTip.h"
#include "Layout.h"
#include "Task.h"
#include <algorithm>
#include <commctrl.h>

namespace GroupTarget {
namespace {
std::string g_uid;
HWND g_clearBtn = nullptr;

constexpr ULONGLONG kFlashMs = 500;
constexpr UINT kFlashFrameMs = 30;
constexpr int kFlashStrength = 55; // Percent of the highlight color at the start.
ULONGLONG g_flashStart = 0;        // 0: no flash.
HBRUSH g_flashBrush = nullptr;

void StartFlash() {
    if (!g_hEdit || !g_hWnd) return;
    g_flashStart = GetTickCount64();
    SetTimer(g_hWnd, IDT_FIELD_FLASH, kFlashFrameMs, nullptr);
    InvalidateRect(g_hEdit, nullptr, TRUE);
}

void StopFlash() {
    if (!g_flashStart) return;
    g_flashStart = 0;
    KillTimer(g_hWnd, IDT_FIELD_FLASH);
    if (g_flashBrush) DeleteObject(g_flashBrush);
    g_flashBrush = nullptr;
    if (g_hEdit) InvalidateRect(g_hEdit, nullptr, TRUE);
}

std::wstring GroupName() {
    const TaskGroup* group = g_store.FindGroup(g_uid);
    return group ? group->name : std::wstring();
}

// The ✕ button shows and the field gets narrower (Layout), the frame is highlighted.
void Refresh() {
    UpdateControlsVisibility();
    if (g_hAddBtn) InvalidateRect(g_hAddBtn, nullptr, FALSE);
    if (g_hWnd) InvalidateRect(g_hWnd, nullptr, FALSE);
}
}

const std::string& Uid() {
    return g_uid;
}

bool IsActive() {
    return !g_uid.empty();
}

void UpdateControls() {
    if (g_hAddBtn) SetWindowTextW(g_hAddBtn, IsActive() ? L"+ Csoportba" : L"+ Hozzáad");
    if (!g_hEdit) return;
    const std::wstring cue = IsActive() ? L"Új feladat ide: " + GroupName()
        : L"Új feladat hozzáadása... (Enter / Tab navigációhoz)";
    SendMessageW(g_hEdit, EM_SETCUEBANNER, TRUE, (LPARAM)cue.c_str());
}

void Toggle(const std::string& groupUid) {
    if (groupUid == g_uid) {
        Clear();
        return;
    }
    g_uid = groupUid;
    UpdateControls();
    Refresh();
    if (g_hEdit) SetFocus(g_hEdit);
    StartFlash();
}

bool Clear() {
    if (!IsActive()) return false;
    g_uid.clear();
    StopFlash();
    UpdateControls();
    Refresh();
    return true;
}

void CheckGroupExists() {
    if (IsActive() && !g_store.FindGroup(g_uid)) Clear();
}

bool PlaceNewTask(int taskId) {
    if (!IsActive()) return false;
    if (!g_store.PlaceAtGroupTop(g_sessionActiveTaskIds, taskId, g_uid)) {
        Clear();
        return false;
    }
    g_store.SetGroupCollapsed(g_uid, false);
    g_store.active_order = g_sessionActiveTaskIds;
    g_store.SaveLocal();
    return true;
}

std::wstring AddButtonTooltip(HWND) {
    return IsActive() ? L"Hozzáadás ide: " + GroupName() + L"\nMégse: ✕ vagy Esc" : std::wstring();
}

bool HandleTimer(WPARAM timerId) {
    if (timerId != IDT_FIELD_FLASH) return false;
    if (!g_flashStart || GetTickCount64() - g_flashStart >= kFlashMs) StopFlash();
    else if (g_hEdit) InvalidateRect(g_hEdit, nullptr, TRUE);
    return true;
}

HBRUSH FlashBrush(HDC hdc) {
    if (!g_flashStart) return nullptr;
    const ULONGLONG elapsed = (std::min)(GetTickCount64() - g_flashStart, kFlashMs);
    const int left = static_cast<int>(kFlashMs - elapsed);
    const int percent = kFlashStrength * left * left / static_cast<int>(kFlashMs * kFlashMs); // Eases out.
    const ThemeColors th = GetThemeColors(g_themeMode);
    const COLORREF color = MixColors(th.bgEdit, th.borderCardSelected, percent);
    if (g_flashBrush) DeleteObject(g_flashBrush);
    g_flashBrush = CreateSolidBrush(color);
    SetBkColor(hdc, color);
    return g_flashBrush;
}

void EditLostFocus(HWND edit) {
    if (GetWindowTextLengthW(edit) == 0) Clear();
}

HWND CreateClearButton(HWND parent, HINSTANCE instance) {
    g_clearBtn = CreateWindowW(L"BUTTON", L"", WS_CHILD | BS_OWNERDRAW | WS_TABSTOP,
        0, 0, CLEAR_SIZE, 28, parent, (HMENU)IDC_GROUP_CLEAR_BTN, instance, nullptr);
    HoverTip::SetControl(g_clearBtn, L"Csoportból kivétel");
    return g_clearBtn;
}

HWND ClearButton() {
    return g_clearBtn;
}
}
