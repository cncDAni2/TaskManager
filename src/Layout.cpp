#include "Layout.h"
#include "Selection.h"
#include "AppState.h"
#include "InlineEdit.h"
#include "IntervalTimer.h"
#include "TimerView.h"
#include "MemoryTrim.h"
#include "PinButtons.h"
#include "PinList.h"
#include "SyncPicker.h"
#include "Cleanup.h"
#include "WorkTracking.h"
#include "UpdateCheck.h"
#include "UpdateOverlay.h"
#include "RecurringView.h"
#include "TaskSearch.h"
#include "GroupTarget.h"
#include "GroupView.h"
#include <algorithm>
#include <set>

// Work area of the monitor nearest the saved PIN position, so a vanished or swapped display
// brings the window back on screen; the primary one before any position is known.
static RECT MiniWorkArea(int pixelW) {
    RECT rcWork;
    if (g_miniPositionValid) {
        RECT saved = { g_miniWinX, g_miniWinY, g_miniWinX + pixelW, g_miniWinY + 1 };
        MONITORINFO info = { sizeof(info) };
        if (GetMonitorInfoW(MonitorFromRect(&saved, MONITOR_DEFAULTTONEAREST), &info)) return info.rcWork;
    }
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &rcWork, 0);
    return rcWork;
}

static int MeasureTaskTextHeight(HDC hdc, const std::wstring& text, int width) {
    RECT rc = { 0, 0, width, 0 };
    DrawTextW(hdc, text.c_str(), -1, &rc, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    return std::max(20, (int)(rc.bottom - rc.top));
}

static int TextButtonWidth(HWND button) {
    wchar_t label[64]{};
    GetWindowTextW(button, label, _countof(label));
    HDC dc = GetDC(button);
    HGDIOBJ oldFont = SelectObject(dc, g_hFontSmall);
    SIZE size{};
    GetTextExtentPoint32W(dc, label, static_cast<int>(wcslen(label)), &size);
    SelectObject(dc, oldFont);
    ReleaseDC(button, dc);
    return size.cx + 20;
}

int GetListTop() {
    if (g_viewMode == ViewMode::ActiveTasks) return 100; // 6 below the separator of the input row.
    if (g_viewMode == ViewMode::WorkHistory) return 48;
    if (g_viewMode == ViewMode::Recurring) return RecurringView::ListTop();
    return 54;
}

int GetListBottom(int clientHeight) {
    int footerHeight = g_viewMode == ViewMode::WorkHistory ? WORK_MEASURE_FOOTER_HEIGHT : 0;
    int timerStatusHeight = g_intervalTimer.IsActive() ? TIMER_STATUS_HEIGHT : 0;
    return clientHeight - WorkTracking::BottomBarHeight() - footerHeight - timerStatusHeight;
}

void EnsureVisible(int itemIndex) {
    if (itemIndex < 0 || itemIndex >= (int)g_displayItems.size()) return;
    RECT rcClient;
    UiScale::ClientRect(g_hWnd, &rcClient);
    int topOffset = GetListTop();
    int listBottom = GetListBottom(rcClient.bottom);
    int viewableHeight = listBottom - topOffset;

    const auto& item = g_displayItems[itemIndex];
    if (item.rect.top - g_scrollY < topOffset) {
        g_scrollY = item.rect.top - topOffset;
    } else if (item.rect.bottom - g_scrollY > listBottom) {
        g_scrollY = item.rect.bottom - listBottom + 4;
    }

    int maxScroll = std::max(0, g_totalContentHeight - viewableHeight);
    if (g_scrollY < 0) g_scrollY = 0;
    if (g_scrollY > maxScroll) g_scrollY = maxScroll;
}

ScrollbarMetrics GetScrollbarMetrics() {
    ScrollbarMetrics m{};
    m.visible = false;
    if (g_isMiniMode) return m;

    RECT rcClient;
    UiScale::ClientRect(g_hWnd, &rcClient);
    int clientW = rcClient.right - rcClient.left;
    int clientH = rcClient.bottom - rcClient.top;

    int topOffset = GetListTop();
    int listBottom = GetListBottom(clientH);
    int viewableHeight = listBottom - topOffset;

    m.maxScroll = std::max(0, g_totalContentHeight - viewableHeight);
    if (m.maxScroll <= 0 || viewableHeight <= 0) {
        return m;
    }

    m.visible = true;

    int scrollbarWidth = 5;
    int scrollbarRight = clientW - 3;
    int scrollbarLeft = scrollbarRight - scrollbarWidth;

    int trackTop = topOffset + 2;
    int trackBottom = listBottom - 2;
    int trackH = trackBottom - trackTop;

    m.rcTrack = { scrollbarLeft, trackTop, scrollbarRight, trackBottom };

    if (trackH <= 10) {
        m.rcThumb = m.rcTrack;
        return m;
    }

    double ratio = (double)viewableHeight / (double)(g_totalContentHeight > 0 ? g_totalContentHeight : viewableHeight);
    int thumbH = (int)(trackH * ratio);
    if (thumbH < 24) thumbH = 24;
    if (thumbH > trackH) thumbH = trackH;

    int travel = trackH - thumbH;
    int thumbY = trackTop;
    if (m.maxScroll > 0 && travel > 0) {
        thumbY = trackTop + (int)((double)g_scrollY / (double)m.maxScroll * travel);
        if (thumbY + thumbH > trackBottom) {
            thumbY = trackBottom - thumbH;
        }
        if (thumbY < trackTop) {
            thumbY = trackTop;
        }
    }

    m.rcThumb = { scrollbarLeft, thumbY, scrollbarRight, thumbY + thumbH };
    return m;
}

RECT GetTimerPanelRect(int clientWidth) {
    const int left = (clientWidth - 300) / 2;
    return { left, 96, left + 300, 370 };
}

void UpdateControlsVisibility() {
    UiScale::ContextScope native(true); // Settings can get here too.
    if (g_isMiniMode) {
        ShowWindow(g_hEdit, SW_HIDE);
        ShowWindow(g_hAddBtn, SW_HIDE);
        ShowWindow(g_hSyncToggleBtn, SW_HIDE);
        ShowWindow(g_hSettingsBtn, SW_HIDE);
        ShowWindow(g_hTimerBtn, SW_HIDE);
        ShowWindow(g_hToggleViewBtn, SW_HIDE);
        ShowWindow(g_hTimeHistoryBtn, SW_HIDE);
        ShowWindow(g_hWorkMeasureBtn, SW_HIDE);
        ShowWindow(g_hFocusModeBtn, SW_HIDE);
        ShowWindow(g_hManualWorkBtn, SW_HIDE);
        ShowWindow(g_hCloseBtn, SW_HIDE);
        ShowWindow(g_hPinBtn, SW_HIDE);
        TimerView::UpdateVisibility(false);
        RecurringView::UpdateVisibility(false);
        Cleanup::UpdateVisibility(0);
        return;
    }

    constexpr UINT fixedFlags = SWP_NOZORDER | SWP_NOACTIVATE;
    UiScale::Place(g_hManualWorkBtn, nullptr, 394, 10, 80, 28, fixedFlags);
    UiScale::Place(g_hTimerBtn, nullptr, 478, 10, 28, 28, fixedFlags);
    UiScale::Place(g_hSettingsBtn, nullptr, 512, 10, 28, 28, fixedFlags);
    UiScale::Place(g_hPinBtn, nullptr, 546, 10, 28, 28, fixedFlags);
    UiScale::Place(g_hCloseBtn, nullptr, 580, 10, 28, 28, fixedFlags);
    ShowWindow(g_hCloseBtn, SW_SHOW);
    ShowWindow(g_hPinBtn, SW_SHOW);
    ShowWindow(g_hFocusModeBtn, SW_SHOW);
    ShowWindow(g_hSettingsBtn, SW_SHOW);
    ShowWindow(g_hTimerBtn, SW_SHOW);
    ShowWindow(g_hToggleViewBtn, SW_SHOW);

    bool isActive = (g_viewMode == ViewMode::ActiveTasks);
    bool isHistory = (g_viewMode == ViewMode::WorkHistory);
    bool isTimer = (g_viewMode == ViewMode::IntervalTimer);
    bool isRecurring = (g_viewMode == ViewMode::Recurring);
    ShowWindow(g_hTimeHistoryBtn, isHistory ? SW_HIDE : SW_SHOW);
    WorkTracking::LayoutFooter(isHistory);
    ShowWindow(g_hManualWorkBtn, isHistory ? SW_SHOW : SW_HIDE);
    {
        RECT rcCleanup{};
        UiScale::ClientRect(g_hWnd, &rcCleanup);
        Cleanup::UpdateVisibility(rcCleanup.right);
    }
    if (!isActive) GroupTarget::Clear();
    ShowWindow(g_hEdit, isActive ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hAddBtn, isActive ? SW_SHOW : SW_HIDE);
    // [input] ([✕]) [+ Hozzáad] [repeat] [cloud]; without sync files the cloud button disappears.
    const bool showSync = (isActive || isRecurring) && SyncPicker::HasSources();
    ShowWindow(g_hSyncToggleBtn, showSync ? SW_SHOW : SW_HIDE);
    const int repeatButtonX = SyncPicker::HasSources() ? 540 : 577;
    const int addButtonX = repeatButtonX - 6 - 92;
    // With a target group the ✕ comes between the field and the add button.
    const bool showGroupClear = isActive && GroupTarget::IsActive();
    // The ✕ and the add button make one capsule; the 1-unit gap between them is its seam.
    const int clearX = addButtonX - 1 - GroupTarget::CLEAR_SIZE;
    const int editRight = showGroupClear ? clearX - 6 : addButtonX - 6;
    UiScale::Place(g_hEdit, nullptr, 12, 56, editRight - 12, 28, SWP_NOZORDER | SWP_NOACTIVATE);
    if (HWND clear = GroupTarget::ClearButton()) {
        if (showGroupClear) {
            UiScale::Place(clear, nullptr, clearX, 56,
                GroupTarget::CLEAR_SIZE, 28, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        ShowWindow(clear, showGroupClear ? SW_SHOW : SW_HIDE);
    }
    UiScale::Place(g_hAddBtn, nullptr, addButtonX, 56, 92, 28, SWP_NOZORDER | SWP_NOACTIVATE);
    UiScale::Place(GetDlgItem(g_hWnd, IDC_RECURRING_BTN), nullptr, repeatButtonX, 56, 31, 28, SWP_NOZORDER | SWP_NOACTIVATE);
    if (isActive) UiScale::Place(g_hSyncToggleBtn, nullptr, 577, 56, 31, 28, SWP_NOZORDER | SWP_NOACTIVATE);
    if (isHistory) {
        SetWindowTextW(g_hToggleViewBtn, L"← Feladatok");
        SetWindowTextW(g_hTimeHistoryBtn, L"● Idők");
    } else if (isTimer || isRecurring) {
        SetWindowTextW(g_hToggleViewBtn, L"← Feladatok");
        SetWindowTextW(g_hTimeHistoryBtn, L"Idők");
    } else if (isActive) {
        SetWindowTextW(g_hTimeHistoryBtn, L"Idők");
        SetWindowTextW(g_hToggleViewBtn, L"Elkészültek");
    } else {
        SetWindowTextW(g_hTimeHistoryBtn, L"Idők");
        SetWindowTextW(g_hToggleViewBtn, L"← Aktívak");
    }
    // The header buttons line up right-to-left from the timer button: the view toggle (just wide
    // enough for its label, ~10px padding), "Idők", then the focus button.
    int leftmostX = 286;
    if (isHistory) {
        UiScale::Place(g_hToggleViewBtn, nullptr, 286, 10, 104, 28, SWP_NOZORDER | SWP_NOACTIVATE);
    } else {
        const int width = TextButtonWidth(g_hToggleViewBtn);
        const int right = 470;
        UiScale::Place(g_hToggleViewBtn, nullptr, right - width, 10, width, 28, SWP_NOZORDER | SWP_NOACTIVATE);
        leftmostX = right - width - 5 - 54;
        UiScale::Place(g_hTimeHistoryBtn, nullptr, leftmostX, 10, 54, 28, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    UiScale::Place(g_hFocusModeBtn, nullptr, leftmostX - 6 - 28, 10, 28, 28, SWP_NOZORDER | SWP_NOACTIVATE);
    TimerView::UpdateVisibility(isTimer);
    RecurringView::UpdateVisibility(isRecurring);
    if (UpdateOverlay::IsVisible()) UpdateOverlay::HideChildren(g_hWnd);
}

void RecalculateMiniLayout() {
    UiScale::ContextScope native(true); // Settings can get here too.
    static int previousMiniHeight = 0;
    g_displayItems.clear();
    GroupView::BeginLayout();
    int miniW = g_fullWinW / 2;
    if (miniW < 260) miniW = 292;

    const bool stripAtBottom = PinButtons::AtBottom();
    int curY = (stripAtBottom ? 0 : PinButtons::STRIP_BOTTOM) + 6;
    const int itemH = 22;
    const int spacing = 4;
    const time_t now = time(nullptr);
    const auto shouldShowTask = [now](const Task& task) {
        if (task.pin_hidden) return false;
        return !task.completed || (task.completed_at > 0 && now - task.completed_at < 10 &&
            std::find(g_miniCompletionGraceTaskIds.begin(), g_miniCompletionGraceTaskIds.end(), task.id) !=
                g_miniCompletionGraceTaskIds.end());
    };

    g_store.PrependUnorderedActive(g_sessionActiveTaskIds);
    g_store.NormalizeGroups(g_sessionActiveTaskIds);
    std::vector<Task> orderedActiveTasks;
    std::set<int> seenIds;
    for (int id : g_sessionActiveTaskIds) {
        for (const auto& t : g_store.tasks) {
            if (t.id == id && shouldShowTask(t)) {
                seenIds.insert(id);
                orderedActiveTasks.push_back(t);
                break;
            }
        }
    }
    for (const auto& t : g_store.tasks) {
        if (shouldShowTask(t) && seenIds.find(t.id) == seenIds.end()) {
            orderedActiveTasks.push_back(t);
        }
    }

    // The list may be switched off or limited to the first tasks (PinList); a partly shown group
    // still moves as a whole, its hidden members are in g_sessionActiveTaskIds.
    const bool listShown = PinList::IsShown();
    const int limit = PinList::Limit();
    int activeCount = 0;
    std::string openGroup;
    for (const auto& t : orderedActiveTasks) {
        if (!listShown || (limit > 0 && activeCount >= limit)) break;
        activeCount++;
        if (t.group_uid != openGroup) {
            if (!openGroup.empty()) curY = GroupView::ClosePin(curY);
            if (!t.group_uid.empty()) curY = GroupView::OpenPin(t.group_uid, curY, miniW);
            openGroup = t.group_uid;
        }
        const int inset = openGroup.empty() ? 0 : GroupView::PIN_INSET;
        const int rowW = miniW - inset;
        DisplayItem item;
        item.isHeader = false;
        item.task = t;
        item.rect = { 6 + inset, curY, rowW - 6, curY + itemH };
        item.checkRect = { 14 + inset, curY + (itemH - 20) / 2, 14 + inset + 20, curY + (itemH + 20) / 2 };
        item.editRect = { 0, 0, 0, 0 };
        item.deleteRect = { 0, 0, 0, 0 };
        if (t.is_sync) {
            item.assignRect = { rowW - 46, curY + (itemH - 20) / 2, rowW - 10, curY + (itemH + 20) / 2 };
        }
        int textLeft = item.checkRect.right + 8 + (t.is_sync ? 18 : 0);
        int textRight = t.is_sync ? item.assignRect.left - 6 : rowW - 12;
        item.textRect = { textLeft, curY + 1, textRight, curY + itemH - 1 };
        g_displayItems.push_back(item);
        curY += itemH + (openGroup.empty() ? spacing : GroupView::PIN_GAP);
    }
    if (!openGroup.empty()) curY = GroupView::ClosePin(curY);

    int totalH = 0;
    if (!listShown) {
        // The strip's tabs sit on a thin body; with no work bar either, only the tabs remain.
        const int bar = WorkTracking::MiniBarHeight();
        totalH = PinButtons::STRIP_BOTTOM + (bar > 0 ? 6 + bar : 0);
    } else if (activeCount == 0) {
        totalH = 70 + WorkTracking::MiniBarHeight();
    } else {
        totalH = curY - spacing + 6 + WorkTracking::MiniBarHeight() + (stripAtBottom ? PinButtons::STRIP_BOTTOM : 0);
    }

    if (UpdateOverlay::IsVisible()) {
        totalH = std::max(totalH, PinButtons::STRIP_BOTTOM + UpdateOverlay::FULL_LAYOUT_MIN_HEIGHT);
    }

    // The window itself lives in real pixels.
    const int pixelW = UiScale::Px(miniW);
    const RECT rcWork = MiniWorkArea(pixelW);
    int maxH = UiScale::Units(rcWork.bottom - rcWork.top) - 30;
    if (totalH > maxH) totalH = maxH;

    const int pixelH = UiScale::Px(totalH);
    int x = g_miniPositionValid ? g_miniWinX : rcWork.right - pixelW - 4; // Snug in the corner above the taskbar.
    int y = g_miniPositionValid ? g_miniWinY : rcWork.bottom - pixelH - 4;
    if (g_miniPositionValid && previousMiniHeight > 0) {
        y += previousMiniHeight - pixelH;
    }
    if (y < rcWork.top) y = rcWork.top;
    if (x < rcWork.left) x = rcWork.left;
    if (x + pixelW > rcWork.right) x = rcWork.right - pixelW;
    if (y + pixelH > rcWork.bottom) y = rcWork.bottom - pixelH;

    g_miniWinX = x;
    g_miniWinY = y;
    g_miniPositionValid = true;
    previousMiniHeight = pixelH;

    PinButtons::SetWindowHeight(totalH);
    HRGN hMiniRegion = CreateRectRgn(0, UiScale::Px(PinButtons::BodyTop()), pixelW,
        UiScale::Px(PinButtons::BodyBottom()));
    PinButtons::AddToRegion(hMiniRegion, miniW);
    if (!SetWindowRgn(g_hWnd, hMiniRegion, TRUE)) {
        DeleteObject(hMiniRegion);
    }

    SetWindowPos(g_hWnd, HWND_TOPMOST, x, y, pixelW, pixelH, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    InvalidateRect(g_hWnd, nullptr, TRUE);
}

void FinalizeCompletedTaskSession() {
    const auto isCompletedTask = [](int id) {
        auto it = std::find_if(g_store.tasks.begin(), g_store.tasks.end(),
            [id](const Task& task) { return task.id == id; });
        return it == g_store.tasks.end() || it->completed;
    };
    const size_t oldOrderSize = g_store.active_order.size();
    g_store.active_order.erase(std::remove_if(g_store.active_order.begin(), g_store.active_order.end(),
        isCompletedTask), g_store.active_order.end());
    g_sessionActiveTaskIds.erase(std::remove_if(g_sessionActiveTaskIds.begin(), g_sessionActiveTaskIds.end(),
        isCompletedTask), g_sessionActiveTaskIds.end());
    g_miniCompletionGraceTaskIds.erase(std::remove_if(g_miniCompletionGraceTaskIds.begin(),
        g_miniCompletionGraceTaskIds.end(), isCompletedTask), g_miniCompletionGraceTaskIds.end());
    const bool groupsChanged = g_store.DropCompletedFromGroups();
    if (g_store.active_order.size() != oldOrderSize || groupsChanged) g_store.SaveLocal();
}

void EnterMiniMode() {
    if (g_isMiniMode) return;

    CommitInlineEdit();
    FinalizeCompletedTaskSession();

    RECT rcWork;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &rcWork, 0);
    int defaultW = 620;
    int defaultH = 550;
    int defaultX = rcWork.right - UiScale::Px(defaultW) - 12;
    int defaultY = rcWork.bottom - UiScale::Px(defaultH) - 12;

    g_fullWinX = defaultX;
    g_fullWinY = defaultY;
    g_fullWinW = defaultW;
    g_fullWinH = defaultH;

    g_isMiniMode = true;
    PinList::Reset(g_hWnd);
    PinList::Flash(g_hWnd);
    g_scrollbarHovered = false;
    g_scrollbarDragging = false;

    UpdateControlsVisibility();

    SetWindowLongPtrW(g_hWnd, GWL_STYLE, GetWindowLongPtrW(g_hWnd, GWL_STYLE) & ~WS_BORDER);
    SetWindowPos(g_hWnd, nullptr, 0, 0, 0, 0,
        SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

    LONG_PTR exStyle = GetWindowLongPtrW(g_hWnd, GWL_EXSTYLE);
    if (!(exStyle & WS_EX_LAYERED)) {
        SetWindowLongPtrW(g_hWnd, GWL_EXSTYLE, exStyle | WS_EX_LAYERED);
    }
    BYTE miniOpacity = (BYTE)(255 * 0.80);
    SetLayeredWindowAttributes(g_hWnd, 0, miniOpacity, LWA_ALPHA);

    Selection::Clear();
    RecalculateMiniLayout();
    MemoryTrim::Request(g_hWnd);
    UpdateCheck::Request();
}

void ExitMiniMode(bool toHidden) {
    if (!g_isMiniMode) return;
    if (!toHidden && g_pinMode) {
        RECT rc;
        if (GetWindowRect(g_hWnd, &rc)) {
            g_miniWinX = rc.left;
            g_miniWinY = rc.top;
            g_miniPositionValid = true;
        }
    }
    g_isMiniMode = false;
    PinList::Reset(g_hWnd);
    SetWindowRgn(g_hWnd, nullptr, TRUE);
    SetWindowLongPtrW(g_hWnd, GWL_STYLE, GetWindowLongPtrW(g_hWnd, GWL_STYLE) | WS_BORDER);
    SetWindowPos(g_hWnd, nullptr, 0, 0, 0, 0,
        SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

    SetLayeredWindowAttributes(g_hWnd, 0, 255, LWA_ALPHA);
    LONG_PTR exStyle = GetWindowLongPtrW(g_hWnd, GWL_EXSTYLE);
    SetWindowLongPtrW(g_hWnd, GWL_EXSTYLE, exStyle & ~WS_EX_LAYERED);

    if (toHidden) {
        ShowWindow(g_hWnd, SW_HIDE);
        return;
    }

    SetWindowPos(g_hWnd, HWND_TOPMOST, g_fullWinX, g_fullWinY, UiScale::Px(g_fullWinW), UiScale::Px(g_fullWinH), SWP_SHOWWINDOW);
    UpdateControlsVisibility();
    RecalculateLayout();
    if (g_hPinBtn) InvalidateRect(g_hPinBtn, nullptr, TRUE);
    if (g_hSettingsBtn) InvalidateRect(g_hSettingsBtn, nullptr, TRUE);
    if (g_hSyncToggleBtn) InvalidateRect(g_hSyncToggleBtn, nullptr, TRUE);
    InvalidateRect(g_hWnd, nullptr, TRUE);
}

void RecalculateLayout() {
    UiScale::ContextScope native(true); // Settings can get here too.
    if (g_isMiniMode) {
        Selection::Clear();
        RecalculateMiniLayout();
        return;
    }
    g_displayItems.clear();
    GroupView::BeginLayout();
    RECT rcClient;
    UiScale::ClientRect(g_hWnd, &rcClient);
    int clientWidth = rcClient.right - rcClient.left;

    int topOffset = GetListTop();

    if (g_viewMode == ViewMode::WorkHistory) {
        auto entries = g_store.GetWorkHistory();
        int weeklySpacing = 0;
        for (const auto& entry : entries) {
            if (entry.isWeeklySummary) weeklySpacing += 12;
        }
        g_totalContentHeight = 24 + (int)entries.size() * 18 + weeklySpacing;
        return;
    }

    if (g_viewMode == ViewMode::IntervalTimer) {
        g_totalContentHeight = 0;
        return;
    }

    if (g_viewMode == ViewMode::Recurring) {
        RecurringView::RecalculateLayout(clientWidth);
        return;
    }

    int currentY = topOffset;
    const int itemHeight = 44;
    const int headerHeight = 28;
    HDC hdcMeasure = GetDC(g_hWnd);
    HFONT hOldFont = (HFONT)SelectObject(hdcMeasure, g_hFontNormal);
    SelectObject(hdcMeasure, hOldFont);
    {
    UiScale::DrawScope measureInUnits(hdcMeasure); // Line breaks must match the painted text.
    SelectObject(hdcMeasure, g_hFontNormal);

    if (g_viewMode == ViewMode::ActiveTasks) {
        g_store.PrependUnorderedActive(g_sessionActiveTaskIds);
        g_store.NormalizeGroups(g_sessionActiveTaskIds);
        std::string openGroup;
        for (int id : g_sessionActiveTaskIds) {
            for (const auto& t : g_store.tasks) {
                if (t.id == id) {
                    if (t.group_uid != openGroup) {
                        if (!openGroup.empty()) currentY = GroupView::CloseMain(currentY);
                        if (!t.group_uid.empty()) currentY = GroupView::OpenMain(t.group_uid, currentY, clientWidth);
                        openGroup = t.group_uid;
                    }
                    if (!openGroup.empty() && !GroupView::AddMainTask()) break;
                    const int inset = openGroup.empty() ? 0 : GroupView::MAIN_INSET;
                    const int rowW = clientWidth - inset;
                    DisplayItem item;
                    item.isHeader = false;
                    item.task = t;
                    item.optionsRect = { rowW - 36, currentY + 10, rowW - 12, currentY + 34 };
                    if (!t.is_sync) {
                        item.markerRect = { rowW - 68, currentY + 8, rowW - 40, currentY + 36 };
                    }
                    if (t.is_sync) {
                        item.assignRect = { rowW - 82, currentY + 10, rowW - 40, currentY + 34 };
                    }
                    int textLeft = inset + 18 + 20 + 10 + (t.is_sync ? 19 : 0) + (t.pin_hidden ? 19 : 0);
                    int textRight = t.is_sync ? item.assignRect.left - 6
                        : item.markerRect.left - 6;
                    int textHeight = MeasureTaskTextHeight(hdcMeasure, t.text, textRight - textLeft);
                    int rowHeight = std::max(itemHeight, textHeight + 28);
                    item.rect = { 10 + inset, currentY, rowW - 10, currentY + rowHeight };
                    item.checkRect = { 18 + inset, currentY + (rowHeight - 20) / 2, 38 + inset, currentY + (rowHeight + 20) / 2 };
                    item.optionsRect.top = currentY + (rowHeight - 24) / 2;
                    item.optionsRect.bottom = item.optionsRect.top + 24;
                    if (item.markerRect.right > 0) {
                        item.markerRect.top = currentY + (rowHeight - 28) / 2;
                        item.markerRect.bottom = item.markerRect.top + 28;
                    }
                    item.deleteRect.top = currentY + (rowHeight - 24) / 2;
                    item.deleteRect.bottom = item.deleteRect.top + 24;
                    item.textRect = { textLeft, currentY + 5, textRight, currentY + 5 + textHeight };

                    g_displayItems.push_back(item);
                    currentY += rowHeight + (openGroup.empty() ? 6 : GroupView::MAIN_GAP);
                    break;
                }
            }
        }
        if (!openGroup.empty()) currentY = GroupView::CloseMain(currentY);
    } else {
        auto compTasks = g_store.GetAllCompletedTasks();
        std::wstring lastDateStr = L"";
        time_t now = time(nullptr);
        std::wstring todayStr = TaskUtils::FormatDate(now);
        std::wstring yestStr = TaskUtils::FormatDate(now - 86400);

        for (const auto& t : compTasks) {
            if (!TaskSearch::Matches(t.text)) continue;
            std::wstring dateStr = TaskUtils::FormatDate(t.completed_at);
            if (dateStr != lastDateStr) {
                lastDateStr = dateStr;
                DisplayItem headerItem;
                headerItem.isHeader = true;
                std::wstring label = dateStr;
                if (dateStr == todayStr) label += L" (Ma)";
                else if (dateStr == yestStr) label += L" (Tegnap)";
                headerItem.headerText = label;
                headerItem.rect = { 10, currentY, clientWidth - 10, currentY + headerHeight };
                g_displayItems.push_back(headerItem);
                currentY += headerHeight + 4;
            }

            DisplayItem item;
            item.isHeader = false;
            item.task = t;
            item.task.group_uid.clear(); // No groups in this view.
            item.optionsRect = { clientWidth - 36, currentY + 10, clientWidth - 12, currentY + 34 };
            if (t.is_sync) {
                item.assignRect = { clientWidth - 82, currentY + 10, clientWidth - 40, currentY + 34 };
            }
            int textLeft = 18 + 20 + 10 + (t.is_sync ? 19 : 0);
            int textRight = t.is_sync ? item.assignRect.left - 6 : item.optionsRect.left - 6;
            int textHeight = MeasureTaskTextHeight(hdcMeasure, t.text, textRight - textLeft);
            int rowHeight = std::max(itemHeight, textHeight + 28);
            item.rect = { 10, currentY, clientWidth - 10, currentY + rowHeight };
            item.checkRect = { 18, currentY + (rowHeight - 20) / 2, 38, currentY + (rowHeight + 20) / 2 };
            item.optionsRect.top = currentY + (rowHeight - 24) / 2;
            item.optionsRect.bottom = item.optionsRect.top + 24;
            item.textRect = { textLeft, currentY + 5, textRight, currentY + 5 + textHeight };

            g_displayItems.push_back(item);
            currentY += rowHeight + 6;
        }
    }

    }
    SelectObject(hdcMeasure, hOldFont);
    ReleaseDC(g_hWnd, hdcMeasure);
    int listContentHeight = currentY - topOffset;
    g_totalContentHeight = g_displayItems.empty() ? 0 : (listContentHeight + 10);
    if (g_viewMode == ViewMode::ActiveTasks) GroupTarget::CheckGroupExists();
    Selection::AfterLayout(g_displayItems, g_selectedIndex);
}
