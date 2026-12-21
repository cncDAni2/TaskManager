#include "GroupView.h"
#include "AppState.h"
#include "Drawing.h"
#include "GroupTarget.h"
#include "Layout.h"
#include "RowFlash.h"
#include "Selection.h"
#include "Task.h"
#include <algorithm>

namespace GroupView {
namespace {
constexpr int kHeaderHeight = 20;
constexpr int kMainBorder = 2;
constexpr int kMainPadding = 6;   // Below the header and the last row.
constexpr int kMainSpacing = 6;   // Below the frame, as below a row.
constexpr int kPinPadding = 3;
constexpr int kPinSpacing = 4;
constexpr int kNameMargin = 8;

std::vector<Frame> g_frames;

void DrawBorder(HDC hdc, RECT rect, int width, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    const RECT sides[] = {
        { rect.left, rect.top, rect.right, rect.top + width },
        { rect.left, rect.bottom - width, rect.right, rect.bottom },
        { rect.left, rect.top, rect.left + width, rect.bottom },
        { rect.right - width, rect.top, rect.right, rect.bottom },
    };
    for (const RECT& side : sides) FillRect(hdc, &side, brush);
    DeleteObject(brush);
}
}

void BeginLayout() {
    g_frames.clear();
}

const std::vector<Frame>& Frames() {
    return g_frames;
}

int OpenMain(const std::string& uid, int y, int clientW) {
    const TaskGroup* group = g_store.FindGroup(uid);
    DisplayItem header;
    header.isHeader = true;
    header.groupUid = uid;
    if (group) header.headerText = group->name;
    header.rect = { 10, y, clientW - 10, y + kHeaderHeight };

    Frame frame;
    frame.rect = { header.rect.left, y, header.rect.right, y };
    frame.uid = uid;
    frame.collapsed = group && group->collapsed;
    g_frames.push_back(std::move(frame));
    g_displayItems.push_back(std::move(header));
    return y + kHeaderHeight + kMainPadding - 2;
}

bool AddMainTask() {
    ++g_frames.back().taskCount;
    return !g_frames.back().collapsed;
}

int CloseMain(int y) {
    RECT& rect = g_frames.back().rect;
    rect.bottom = g_frames.back().collapsed ? rect.top + kHeaderHeight : y - MAIN_GAP + kMainPadding;
    return rect.bottom + kMainSpacing;
}

void ToggleCollapsed(const std::string& uid) {
    const TaskGroup* group = g_store.FindGroup(uid);
    if (!group) return;
    const int selectedId = g_selectedIndex >= 0 && g_selectedIndex < static_cast<int>(g_displayItems.size())
        ? g_displayItems[g_selectedIndex].task.id : 0;
    g_store.SetGroupCollapsed(uid, !group->collapsed);
    RecalculateLayout();

    int header = -1;
    int selected = -1;
    for (size_t i = 0; i < g_displayItems.size(); ++i) {
        if (g_displayItems[i].groupUid == uid) header = static_cast<int>(i);
        if (!g_displayItems[i].isHeader && g_displayItems[i].task.id == selectedId) selected = static_cast<int>(i);
    }
    if (!Selection::Count()) g_selectedIndex = selected; // AfterLayout did it for a multi-selection.
    EnsureVisible(header); // The list may have become shorter than the scroll position.
    InvalidateRect(g_hWnd, nullptr, FALSE);
}

int OpenPin(const std::string& uid, int y, int miniW) {
    Frame frame;
    frame.rect = { 6, y, miniW - 6, y };
    frame.uid = uid;
    g_frames.push_back(std::move(frame));
    return y + kPinPadding;
}

int ClosePin(int y) {
    RECT& rect = g_frames.back().rect;
    rect.bottom = y - PIN_GAP + kPinPadding;
    return rect.bottom + kPinSpacing;
}

bool IsOverPlus(const DisplayItem& item, int x) {
    return !item.groupUid.empty() && x >= item.rect.right - PLUS_WIDTH;
}

void PaintMain(HDC hdc, int scrollY, const ThemeColors& th, const std::string& highlightUid,
    int listTop, int listBottom, std::vector<HoverTip::Region>& tips) {
    SetBkMode(hdc, TRANSPARENT);
    for (const Frame& frame : g_frames) {
        RECT rect = frame.rect;
        OffsetRect(&rect, 0, -scrollY);
        const bool isTarget = frame.uid == GroupTarget::Uid();
        const COLORREF color = RowFlash::TintHeader(frame.uid,
            frame.uid == highlightUid || isTarget ? th.borderCardSelected : th.groupFrame);
        DrawBorder(hdc, rect, kMainBorder, color);

        RECT header = { rect.left, rect.top, rect.right, rect.top + kHeaderHeight };
        HBRUSH brush = CreateSolidBrush(color);
        FillRect(hdc, &header, brush);
        DeleteObject(brush);

        const TaskGroup* group = g_store.FindGroup(frame.uid);
        if (!group) continue;
        if (g_hoverButtonType == ARROW_HOVER && g_hoverItemIndex >= 0 &&
            g_hoverItemIndex < static_cast<int>(g_displayItems.size()) &&
            g_displayItems[g_hoverItemIndex].groupUid == frame.uid) {
            HBRUSH hoverBrush = CreateSolidBrush(MixColors(color, th.groupHeaderText, 20));
            HPEN hoverPen = CreatePen(PS_SOLID, 1, MixColors(color, th.groupHeaderText, 60));
            HGDIOBJ oldBrush = SelectObject(hdc, hoverBrush);
            HGDIOBJ oldPen = SelectObject(hdc, hoverPen);
            RoundRect(hdc, header.left + 3, header.top + 1, header.left + 21, header.bottom - 1, 5, 5);
            SelectObject(hdc, oldBrush);
            SelectObject(hdc, oldPen);
            DeleteObject(hoverBrush);
            DeleteObject(hoverPen);
        }
        DrawChevronIcon(hdc, { header.left + 2, header.top, header.left + 22, header.bottom },
            th.groupHeaderText, frame.collapsed);

        // The +: faint at rest, a pressed shade while it is the target.
        const bool plusHovered = g_hoverButtonType == PLUS_HOVER && g_hoverItemIndex >= 0 &&
            g_hoverItemIndex < static_cast<int>(g_displayItems.size()) &&
            g_displayItems[g_hoverItemIndex].groupUid == frame.uid;
        const RECT plus = { header.right - PLUS_WIDTH, header.top, header.right, header.bottom };
        const RECT plusIcon = { plus.left + 2, plus.top, plus.left + 22, plus.top + 20 }; // 20x20, like the arrow.
        if (plusHovered || isTarget) {
            HBRUSH plusBrush = CreateSolidBrush(MixColors(color, th.groupHeaderText, isTarget ? 35 : 20));
            HPEN plusPen = CreatePen(PS_SOLID, 1, MixColors(color, th.groupHeaderText, 60));
            HGDIOBJ oldBrush = SelectObject(hdc, plusBrush);
            HGDIOBJ oldPen = SelectObject(hdc, plusPen);
            RoundRect(hdc, plusIcon.left + 1, plusIcon.top + 1, plusIcon.right - 1, plusIcon.bottom - 1, 5, 5);
            SelectObject(hdc, oldBrush);
            SelectObject(hdc, oldPen);
            DeleteObject(plusBrush);
            DeleteObject(plusPen);
        }
        DrawSmoothPlusIcon(hdc, plusIcon,
            plusHovered || isTarget ? th.groupHeaderText : MixColors(color, th.groupHeaderText, 65));
        if (plus.bottom > listTop && plus.top < listBottom) {
            RECT tip = plus;
            tip.top = (std::max)(tip.top, static_cast<LONG>(listTop));
            tip.bottom = (std::min)(tip.bottom, static_cast<LONG>(listBottom));
            tips.push_back({ tip, isTarget ? L"Mégse ebbe a csoportba" : L"Új feladat ebbe a csoportba" });
        }

        SelectObject(hdc, g_hFontHeader);
        SetTextColor(hdc, th.groupHeaderText);
        // A long name is cut, the number after it is always shown.
        const std::wstring count = L" (" + std::to_wstring(frame.taskCount) + L")";
        constexpr UINT format = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX;
        RECT nameSize{}, countSize{};
        DrawTextW(hdc, group->name.c_str(), -1, &nameSize, format | DT_CALCRECT);
        DrawTextW(hdc, count.c_str(), -1, &countSize, format | DT_CALCRECT);
        RECT name = { header.left + NAME_LEFT, header.top,
            header.right - PLUS_WIDTH - kNameMargin - countSize.right, header.bottom };
        name.right = (std::min)(name.right, name.left + nameSize.right);
        DrawTextW(hdc, group->name.c_str(), -1, &name, format | DT_END_ELLIPSIS);
        RECT number = { name.right, header.top, header.right, header.bottom };
        DrawTextW(hdc, count.c_str(), -1, &number, format);
    }
}

void PaintPin(HDC hdc, const ThemeColors& th) {
    const COLORREF color = g_themeMode == ThemeMode::Pink ? RGB(0, 0, 0)
        : (g_themeMode == ThemeMode::Dark ? RGB(0xAA, 0xAA, 0xAA) : th.groupFrame);
    for (const Frame& frame : g_frames) DrawBorder(hdc, frame.rect, 1, color);
}
}
