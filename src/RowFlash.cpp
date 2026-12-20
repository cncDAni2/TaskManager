#include "RowFlash.h"
#include "AppState.h"
#include "Drawing.h"
#include "Layout.h"
#include <algorithm>

namespace RowFlash {
namespace {
constexpr ULONGLONG kHoldMs = 170;
constexpr ULONGLONG kFadeMs = 500;
constexpr UINT kFrameMs = 40;
constexpr int kMaxPercent = 60; // The text must stay readable on it.

std::vector<int> g_ids;                 // Empty when nothing is lit.
std::vector<std::string> g_headers;     // Collapsed groups holding some of them.
ULONGLONG g_start = 0;

bool HasTask(int id) {
    return std::find(g_ids.begin(), g_ids.end(), id) != g_ids.end();
}

bool HasHeader(const std::string& uid) {
    return std::find(g_headers.begin(), g_headers.end(), uid) != g_headers.end();
}

bool IsLit(const DisplayItem& item) {
    return item.isHeader ? !item.groupUid.empty() && HasHeader(item.groupUid) : HasTask(item.task.id);
}

COLORREF Mixed(COLORREF color) {
    const ULONGLONG elapsed = GetTickCount64() - g_start;
    if (elapsed >= kHoldMs + kFadeMs) return color;
    const int left = elapsed <= kHoldMs ? 100 : static_cast<int>(100 - (elapsed - kHoldMs) * 100 / kFadeMs);
    const COLORREF light = g_themeMode == ThemeMode::Pink ? RGB(255, 255, 255)
        : GetThemeColors(g_themeMode).checkDoneBg;
    return MixColors(color, light, kMaxPercent * left / 100);
}

void InvalidateRows() {
    for (const DisplayItem& item : g_displayItems) {
        if (!IsLit(item)) continue;
        RECT rect = item.rect;
        OffsetRect(&rect, 0, -g_scrollY);
        InflateRect(&rect, 1, 1);
        UiScale::Invalidate(g_hWnd, &rect, FALSE);
    }
}
}

void Start(std::vector<int> taskIds) {
    if (g_isMiniMode || taskIds.empty()) return;
    g_ids = std::move(taskIds);
    g_headers.clear();
    for (const Task& task : g_store.tasks) {
        const TaskGroup* group = HasTask(task.id) ? g_store.FindGroup(task.group_uid) : nullptr;
        if (group && group->collapsed && !HasHeader(group->uid)) g_headers.push_back(group->uid);
    }

    RECT client{};
    UiScale::ClientRect(g_hWnd, &client);
    int first = -1;
    bool onScreen = false;
    for (size_t i = 0; i < g_displayItems.size(); ++i) {
        const DisplayItem& item = g_displayItems[i];
        if (!IsLit(item)) continue;
        if (first == -1) first = static_cast<int>(i);
        onScreen = onScreen || (item.rect.bottom - g_scrollY > GetListTop() &&
            item.rect.top - g_scrollY < GetListBottom(client.bottom));
    }
    if (first != -1 && !onScreen) EnsureVisible(first);

    g_start = GetTickCount64();
    SetTimer(g_hWnd, IDT_ROW_FLASH, kFrameMs, nullptr);
}

bool HandleTimer(WPARAM timerId) {
    if (timerId != IDT_ROW_FLASH) return false;
    if (!g_isMiniMode) InvalidateRows();
    if (g_isMiniMode || GetTickCount64() - g_start >= kHoldMs + kFadeMs) {
        KillTimer(g_hWnd, IDT_ROW_FLASH);
        g_ids = {};
        g_headers = {};
    }
    return true;
}

COLORREF Tint(int taskId, COLORREF color) {
    return HasTask(taskId) ? Mixed(color) : color;
}

COLORREF TintHeader(const std::string& groupUid, COLORREF color) {
    return HasHeader(groupUid) ? Mixed(color) : color;
}
}
