#pragma once

// Icons of the task context menu, drawn in the menu's text color on transparent bitmaps. They exist
// only while the menu is open. They sit in the check mark column, so there is no empty gap before
// the texts.

#include <windows.h>
#include <vector>

class MenuIcons {
public:
    enum Icon { Delete, Edit, Complete, Reopen, HiddenEye, Eye, EmptyBox, CheckedBox };

    explicit MenuIcons(HMENU menu);
    ~MenuIcons(); // After the menu has been destroyed or closed.
    MenuIcons(const MenuIcons&) = delete;
    MenuIcons& operator=(const MenuIcons&) = delete;

    void Set(UINT itemId, Icon icon);

private:
    HMENU menu;
    std::vector<HBITMAP> bitmaps;
};
