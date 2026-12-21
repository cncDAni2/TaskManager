#pragma once

// Group frames: Layout opens and closes them around the rows (the header is an isHeader row with
// groupUid; the PIN window gets a frame only), and they are painted under the cards.
// A collapsed group (TaskGroup::collapsed) has only its header row: its tasks are not in
// g_displayItems, so look for them in the order list.
// Renaming is StartGroupRename in InlineEdit (g_editingTaskId is -2 meanwhile).
// The + at the right end of the header picks the group for the new-task field (GroupTarget); the
// target's frame is highlighted like a dragged group's.

#include "AppTypes.h"
#include "HoverTip.h"
#include <string>
#include <vector>

// The frames of task groups: Layout builds them while it lays out the rows, Paint draws them.
// Rects are in list coordinates, like DisplayItem::rect.
namespace GroupView {
struct Frame {
    RECT rect{};
    std::string uid;
    int taskCount = 0;
    bool collapsed = false;
};

constexpr int MAIN_INSET = 7;  // Rows in a frame are this much narrower on both sides.
constexpr int MAIN_GAP = 3;    // Between rows in a frame.
constexpr int NAME_LEFT = 24;  // In the header; the collapse arrow is to the left of it.
constexpr int ARROW_HOVER = 7; // g_hoverButtonType over the collapse arrow.
constexpr int PLUS_WIDTH = 24; // The + at the right end of the header.
constexpr int PLUS_HOVER = 8;  // g_hoverButtonType over it.
constexpr int PIN_INSET = 3;
constexpr int PIN_GAP = 2;

void BeginLayout();
const std::vector<Frame>& Frames();

// Open*: starts a frame at `y` and returns the y of its first row. Close*: `y` is where the next
// row would come; returns where the row after the frame goes.
int OpenMain(const std::string& uid, int y, int clientW);
// Counts a task of the open frame; false when the group is collapsed, so it gets no row.
bool AddMainTask();
int CloseMain(int y);
// Opens or closes the group; the selected task stays selected if it is still shown.
void ToggleCollapsed(const std::string& uid);
int OpenPin(const std::string& uid, int y, int miniW);
int ClosePin(int y);

// True over the + of the header row `item`; `x` in list coordinates.
bool IsOverPlus(const DisplayItem& item, int x);

// Under the rows, so a frame never covers a card. `highlightUid`: the group being dragged.
// Adds the tooltips of the + buttons inside the list area (listTop..listBottom, client coordinates).
void PaintMain(HDC hdc, int scrollY, const ThemeColors& th, const std::string& highlightUid,
    int listTop, int listBottom, std::vector<HoverTip::Region>& tips);
void PaintPin(HDC hdc, const ThemeColors& th);
}
