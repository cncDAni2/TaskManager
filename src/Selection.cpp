#include "Selection.h"
#include <algorithm>

namespace Selection {
namespace {
std::vector<int> g_ids; // Empty or at least two.
int g_anchorId = 0;
int g_focusId = 0;

bool IsTaskRow(const Rows& rows, int index) {
    return index >= 0 && index < static_cast<int>(rows.size()) && !rows[index].isHeader;
}

int RowOf(const Rows& rows, int taskId) {
    for (size_t i = 0; i < rows.size(); ++i) {
        if (!rows[i].isHeader && rows[i].task.id == taskId) return static_cast<int>(i);
    }
    return -1;
}

bool SameScope(const Rows& rows, int a, int b) {
    return rows[a].task.group_uid == rows[b].task.group_uid;
}

void SelectOnly(int index, int& focus) {
    Clear();
    focus = index;
}
}

void Clear() {
    g_ids.clear();
}

int Count() {
    return static_cast<int>(g_ids.size());
}

bool Contains(int taskId) {
    return std::find(g_ids.begin(), g_ids.end(), taskId) != g_ids.end();
}

void ExtendTo(const Rows& rows, int index, int& focus) {
    if (index < 0 || index >= static_cast<int>(rows.size())) return;
    const int anchor = g_ids.empty() ? focus : RowOf(rows, g_anchorId);
    if (!IsTaskRow(rows, anchor)) {
        if (IsTaskRow(rows, index)) SelectOnly(index, focus);
        return;
    }
    const bool clickedAnchor = index == anchor;
    while (index != anchor && !(IsTaskRow(rows, index) && SameScope(rows, anchor, index))) {
        index += index < anchor ? 1 : -1;
    }
    if (index == anchor) {
        if (clickedAnchor) SelectOnly(index, focus);
        return;
    }
    g_ids.clear();
    const int last = (std::max)(anchor, index);
    for (int i = (std::min)(anchor, index); i <= last; ++i) {
        if (IsTaskRow(rows, i) && SameScope(rows, anchor, i)) g_ids.push_back(rows[i].task.id);
    }
    g_anchorId = rows[anchor].task.id;
    g_focusId = rows[index].task.id;
    focus = index;
}

void Toggle(const Rows& rows, int index, int& focus) {
    if (!IsTaskRow(rows, index)) return;
    const int id = rows[index].task.id;
    if (g_ids.empty()) {
        if (focus == index) {
            focus = -1;
            return;
        }
        if (!IsTaskRow(rows, focus)) {
            focus = index;
            return;
        }
        if (!SameScope(rows, focus, index)) return;
        g_ids = { rows[focus].task.id, id };
    } else if (Contains(id)) {
        g_ids.erase(std::find(g_ids.begin(), g_ids.end(), id));
        if (g_focusId == id) g_focusId = g_ids.back();
        if (g_anchorId == id) g_anchorId = g_focusId;
        focus = RowOf(rows, g_focusId);
        if (g_ids.size() == 1) SelectOnly(RowOf(rows, g_ids[0]), focus);
        return;
    } else if (!SameScope(rows, index, RowOf(rows, g_focusId))) {
        return;
    } else {
        g_ids.push_back(id);
    }
    g_anchorId = id;
    g_focusId = id;
    focus = index;
}

void FocusRow(const Rows& rows, int index, int& focus) {
    if (!IsTaskRow(rows, index)) return;
    if (!Contains(rows[index].task.id)) {
        SelectOnly(index, focus);
        return;
    }
    g_focusId = rows[index].task.id;
    focus = index;
}

int Step(const Rows& rows, int index, int direction) {
    if (!IsTaskRow(rows, index)) return -1;
    for (int i = index + direction; i >= 0 && i < static_cast<int>(rows.size()); i += direction) {
        if (IsTaskRow(rows, i) && SameScope(rows, index, i)) return i;
    }
    return -1;
}

std::vector<int> TargetsOf(const Rows& rows, int index) {
    std::vector<int> ids;
    if (!IsTaskRow(rows, index)) return ids;
    if (!Contains(rows[index].task.id)) {
        ids.push_back(rows[index].task.id);
        return ids;
    }
    ids.reserve(g_ids.size());
    for (const DisplayItem& row : rows) {
        if (!row.isHeader && Contains(row.task.id)) ids.push_back(row.task.id);
    }
    return ids;
}

void AfterLayout(const Rows& rows, int& focus) {
    if (g_ids.empty()) return;
    if (focus == -1) { // Deselected by whoever changed the view.
        Clear();
        return;
    }
    int focusRow = RowOf(rows, g_focusId);
    for (size_t i = 0; focusRow == -1 && i < g_ids.size(); ++i) focusRow = RowOf(rows, g_ids[i]);
    if (focusRow == -1) { // All of them are gone; the caller keeps the index in range.
        Clear();
        return;
    }
    g_ids.erase(std::remove_if(g_ids.begin(), g_ids.end(), [&rows, focusRow](int id) {
        const int row = RowOf(rows, id);
        return row == -1 || !SameScope(rows, row, focusRow);
    }), g_ids.end());
    focus = focusRow;
    g_focusId = rows[focusRow].task.id;
    if (!Contains(g_anchorId)) g_anchorId = g_focusId;
    if (g_ids.size() < 2) Clear();
}
}
