#pragma once

// The app's own tooltip: appears after a short rest on a target, moves with the cursor, and
// disappears the moment the cursor leaves the target or anything is pressed.
// - Targets: areas of a window that draws itself (Update, from its every paint) and child controls
//   (SetControl). A text that is longer than a line wraps; targets of closed windows are forgotten.
// - Mouse input comes from the message loops (Filter), which see the child controls' too: a dialog
//   with tooltips has to call it in its own loop.
// - One layered window, invisible to the mouse. It is drawn only when the text changes; following
//   the cursor just moves it.
// - Moving a window is the costly part (measured at 1000 mouse moves/s: 20% of a core here and 14%
//   in DWM), so it is moved at most every kFollowMs and by UpdateLayeredWindow, a third of the
//   price of SetWindowPos. Together: 2-4% and 7-9%. Nothing runs while the cursor rests.

#include <windows.h>
#include <string>
#include <vector>

namespace HoverTip {
    struct Region {
        RECT rect; // The window's own client coordinates (units in the main window).
        std::wstring text;
    };

    void Update(HWND window, const std::vector<Region>& regions);
    // `text` must be a literal. Calling it again for the same control replaces the text.
    void SetControl(HWND control, const wchar_t* text);
    // For a text that depends on the state when the tip appears; it gets the control.
    void SetControl(HWND control, std::wstring (*text)(HWND));

    void Filter(const MSG& msg);
    void Hide();
}
