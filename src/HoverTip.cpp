#include "HoverTip.h"
#include "AppState.h"
#include "Drawing.h"
#include "UiScale.h"
#include <algorithm>
#include <cmath>

namespace HoverTip {
    namespace {
        constexpr wchar_t kClassName[] = L"TaskManager_Hover_Tip_Class";
        constexpr UINT kDelayMs = 100;
        constexpr UINT_PTR kShowTimer = 1;
        constexpr UINT_PTR kFollowTimer = 2;
        constexpr UINT kFollowMs = 8;
        constexpr int kMaxTextWidth = 340;
        constexpr int kPaddingX = 10;
        constexpr int kPaddingY = 6;
        constexpr int kShadow = 5; // Around the box, part of the window.
        constexpr int kCorner = 6;
        constexpr int kCursorGapX = 12;
        constexpr int kCursorGapY = 18;

        struct Control {
            HWND hwnd;
            const wchar_t* text;
            std::wstring (*provider)(HWND);
        };

        struct Surface {
            HWND window;
            std::vector<Region> regions;
        };

        // What the cursor is on: a control, or an area of a window (`rect`). No window: nothing.
        struct Target {
            HWND window = nullptr;
            RECT rect{};

            bool operator==(const Target& other) const {
                return window == other.window && EqualRect(&rect, &other.rect);
            }
        };

        HWND g_tip = nullptr;
        std::vector<Surface> g_surfaces;
        std::vector<Control> g_controls;
        Target g_target;
        bool g_visible = false;
        bool g_dismissed = false;     // Pressed on this target: no tip until the cursor leaves it.
        ULONGLONG g_enteredAt = 0;
        LONGLONG g_movedAt = 0;       // Performance counter.
        bool g_followPending = false; // kFollowTimer will take the tip to where the cursor stopped.
        HWND g_tracked = nullptr;     // WM_MOUSELEAVE is requested from this window.
        POINT g_lastCursor{ LONG_MIN, LONG_MIN };
        std::wstring g_drawnText;     // What the window shows now, in this theme and scale.
        ThemeMode g_drawnTheme = ThemeMode::Dark;
        int g_drawnScale = 0;
        SIZE g_size{};

        void HideWindow() {
            if (!g_tip) return;
            KillTimer(g_tip, kShowTimer);
            if (g_followPending) KillTimer(g_tip, kFollowTimer);
            g_followPending = false;
            if (g_visible) ShowWindow(g_tip, SW_HIDE);
            g_visible = false;
        }

        const Surface* FindSurface(HWND window) {
            for (const Surface& surface : g_surfaces) {
                if (surface.window == window) return &surface;
            }
            return nullptr;
        }

        const Control* FindControl(HWND window) {
            for (const Control& control : g_controls) {
                if (control.hwnd == window) return &control;
            }
            return nullptr;
        }

        Target TargetAt(HWND window) {
            Target target;
            if (FindControl(window)) {
                target.window = IsWindowVisible(window) ? window : nullptr;
                return target;
            }
            const Surface* surface = FindSurface(window);
            if (!surface) return target;
            POINT cursor{};
            if (window == g_hWnd) {
                UiScale::CursorPos(window, &cursor);
            } else { // Windows scales the dialogs, and gives their coordinates accordingly.
                GetCursorPos(&cursor);
                ScreenToClient(window, &cursor);
            }
            for (const Region& region : surface->regions) {
                if (!PtInRect(&region.rect, cursor)) continue;
                target.window = window;
                target.rect = region.rect;
                break;
            }
            return target;
        }

        std::wstring TargetText() {
            if (const Control* control = FindControl(g_target.window)) {
                return control->provider ? control->provider(control->hwnd) : control->text;
            }
            if (const Surface* surface = FindSurface(g_target.window)) {
                for (const Region& region : surface->regions) {
                    if (EqualRect(&region.rect, &g_target.rect)) return region.text;
                }
            }
            return L"";
        }

        LRESULT CALLBACK TipProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

        bool EnsureWindow() {
            if (g_tip) return true;
            UiScale::ContextScope native(true); // Sharp, also over the dialogs that Windows scales.
            HINSTANCE instance = GetModuleHandleW(nullptr);
            WNDCLASSW windowClass{};
            windowClass.lpfnWndProc = TipProc;
            windowClass.hInstance = instance;
            windowClass.lpszClassName = kClassName;
            RegisterClassW(&windowClass);
            g_tip = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                kClassName, L"", WS_POPUP, 0, 0, 0, 0, g_hWnd, nullptr, instance, nullptr);
            return g_tip != nullptr;
        }

        // Distance of a pixel's centre from the edge of the rounded box; negative inside.
        double EdgeDistance(int x, int y, int width, int height, double margin, double radius) {
            const double halfW = width / 2.0 - margin;
            const double halfH = height / 2.0 - margin;
            const double dx = std::fabs(x + 0.5 - width / 2.0) - (halfW - radius);
            const double dy = std::fabs(y + 0.5 - height / 2.0) - (halfH - radius);
            const double outside = std::hypot((std::max)(dx, 0.0), (std::max)(dy, 0.0));
            return outside + (std::min)((std::max)(dx, dy), 0.0) - radius;
        }

        double Clamp01(double value) {
            return (std::max)(0.0, (std::min)(1.0, value));
        }

        // Draws the box with smooth corners and a soft shadow, with the alpha of every pixel.
        bool Render(const std::wstring& text) {
            const int scale = UiScale::Px(100);
            if (text == g_drawnText && g_themeMode == g_drawnTheme && scale == g_drawnScale) return true;

            const ThemeColors theme = GetThemeColors(g_themeMode);
            const bool pink = g_themeMode == ThemeMode::Pink;
            const COLORREF background = g_themeMode == ThemeMode::Dark ? RGB(12, 14, 20) : theme.bgCard;
            const COLORREF border = pink ? theme.borderCard : MixColors(background, theme.borderCardSelected, 65);
            constexpr UINT format = DT_LEFT | DT_NOPREFIX | DT_WORDBREAK | DT_EDITCONTROL; // The last one also breaks long paths.

            HDC dc = CreateCompatibleDC(nullptr);
            if (!dc) return false;
            RECT textRect = { 0, 0, kMaxTextWidth, 0 };
            {
                UiScale::DrawScope units(dc);
                HGDIOBJ oldFont = SelectObject(dc, g_hFontSmall);
                DrawTextW(dc, text.c_str(), -1, &textRect, format | DT_CALCRECT);
                SelectObject(dc, oldFont);
            }
            const SIZE size = { UiScale::Px(textRect.right + 2 * (kPaddingX + kShadow)),
                UiScale::Px(textRect.bottom + 2 * (kPaddingY + kShadow)) };

            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(info.bmiHeader);
            info.bmiHeader.biWidth = size.cx;
            info.bmiHeader.biHeight = -size.cy;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            void* raw = nullptr;
            HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &raw, nullptr, 0);
            if (!bitmap) {
                DeleteDC(dc);
                return false;
            }
            HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
            auto* pixels = static_cast<DWORD*>(raw);
            const double margin = UiScale::Px(kShadow);
            const double radius = UiScale::Px(kCorner);
            const double line = (std::max)(1, UiScale::Px(1));
            const auto distanceAt = [&](int x, int y) { return EdgeDistance(x, y, size.cx, size.cy, margin, radius); };

            for (int y = 0; y < size.cy; ++y) {
                for (int x = 0; x < size.cx; ++x) {
                    const int edge = static_cast<int>(100 * Clamp01(distanceAt(x, y) + line + 0.5));
                    const COLORREF color = MixColors(background, border, edge);
                    pixels[y * size.cx + x] = GetRValue(color) << 16 | GetGValue(color) << 8 | GetBValue(color);
                }
            }
            {
                UiScale::DrawScope units(dc);
                HGDIOBJ oldFont = SelectObject(dc, g_hFontSmall);
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, theme.textPrimary);
                OffsetRect(&textRect, kPaddingX + kShadow, kPaddingY + kShadow);
                DrawTextW(dc, text.c_str(), -1, &textRect, format);
                SelectObject(dc, oldFont);
            }
            GdiFlush();
            for (int y = 0; y < size.cy; ++y) {
                for (int x = 0; x < size.cx; ++x) {
                    const double distance = distanceAt(x, y);
                    const double box = Clamp01(0.5 - distance);
                    const double fade = Clamp01(1.0 - distance / margin);
                    const double alpha = box + (1.0 - box) * 0.35 * fade * fade; // The shadow is black.
                    DWORD& pixel = pixels[y * size.cx + x];
                    const auto channel = [&](int shift) { return static_cast<DWORD>(((pixel >> shift) & 0xFF) * box) << shift; };
                    pixel = static_cast<DWORD>(alpha * 255) << 24 | channel(16) | channel(8) | channel(0);
                }
            }

            POINT source{};
            BLENDFUNCTION blend{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            SIZE windowSize = size;
            const bool drawn = UpdateLayeredWindow(g_tip, nullptr, nullptr, &windowSize, dc, &source, 0, &blend, ULW_ALPHA) != FALSE;
            SelectObject(dc, oldBitmap);
            DeleteObject(bitmap);
            DeleteDC(dc);
            if (!drawn) return false;
            g_drawnText = text;
            g_drawnTheme = g_themeMode;
            g_drawnScale = scale;
            g_size = size;
            return true;
        }

        // Below and right of the cursor, or on its other side at the edge of the screen.
        void MoveToCursor(bool show) {
            POINT cursor{};
            GetCursorPos(&cursor);
            MONITORINFO monitor{ sizeof(monitor) };
            GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor);
            const int shadow = UiScale::Px(kShadow);
            int x = cursor.x + UiScale::Px(kCursorGapX) - shadow;
            int y = cursor.y + UiScale::Px(kCursorGapY) - shadow;
            if (x + g_size.cx - shadow > monitor.rcWork.right) x = cursor.x - UiScale::Px(kCursorGapX / 2) - g_size.cx + shadow;
            if (y + g_size.cy - shadow > monitor.rcWork.bottom) y = cursor.y - UiScale::Px(kCursorGapX / 2) - g_size.cy + shadow;
            x = (std::max)(x, static_cast<int>(monitor.rcWork.left) - shadow);
            y = (std::max)(y, static_cast<int>(monitor.rcWork.top) - shadow);
            if (show) {
                SetWindowPos(g_tip, HWND_TOPMOST, x, y, 0, 0,
                    SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
            } else {
                POINT position{ x, y };
                UpdateLayeredWindow(g_tip, nullptr, &position, nullptr, nullptr, nullptr, 0, nullptr, 0);
            }
        }

        void Follow() {
            LARGE_INTEGER frequency{}, now{};
            QueryPerformanceFrequency(&frequency);
            QueryPerformanceCounter(&now);
            if (now.QuadPart - g_movedAt < frequency.QuadPart * kFollowMs / 1000) {
                if (!g_followPending) g_followPending = SetTimer(g_tip, kFollowTimer, kFollowMs, nullptr) != 0;
                return;
            }
            g_movedAt = now.QuadPart;
            UiScale::ContextScope native(true);
            MoveToCursor(false);
        }

        void ShowTip() {
            KillTimer(g_tip, kShowTimer);
            if (g_dismissed || !IsWindowVisible(g_target.window)) return;
            const std::wstring text = TargetText();
            UiScale::ContextScope native(true);
            if (text.empty() || !Render(text)) return;
            g_visible = true;
            MoveToCursor(true);
        }

        LRESULT CALLBACK TipProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            if (msg == WM_TIMER && wParam == kShowTimer) {
                ShowTip();
                return 0;
            }
            if (msg == WM_TIMER && wParam == kFollowTimer) {
                KillTimer(hWnd, kFollowTimer);
                g_followPending = false;
                if (g_visible) MoveToCursor(false);
                return 0;
            }
            if (msg == WM_NCDESTROY) {
                g_tip = nullptr;
                g_visible = false;
                g_drawnText.clear();
            }
            return DefWindowProcW(hWnd, msg, wParam, lParam);
        }

        void HandleMove(const MSG& msg) {
            const Target target = TargetAt(msg.hwnd);
            if (target.window && g_tracked != msg.hwnd) {
                TRACKMOUSEEVENT track{ sizeof(track), TME_LEAVE, msg.hwnd, 0 };
                if (TrackMouseEvent(&track)) g_tracked = msg.hwnd;
            }
            POINT cursor{};
            GetCursorPos(&cursor);
            const bool moved = cursor.x != g_lastCursor.x || cursor.y != g_lastCursor.y;
            g_lastCursor = cursor;

            if (!(target == g_target)) {
                HideWindow();
                g_target = target;
                g_dismissed = false;
                if (!target.window || !EnsureWindow()) return;
                g_enteredAt = GetTickCount64();
                SetTimer(g_tip, kShowTimer, kDelayMs, nullptr);
            }
            if (msg.wParam & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)) {
                g_dismissed = true;
                HideWindow();
            } else if (g_visible) {
                if (moved) Follow(); // Windows also sends moves when only the windows moved.
            } else if (g_target.window && !g_dismissed && GetTickCount64() - g_enteredAt >= kDelayMs) {
                ShowTip();
            }
        }

        void AddControl(const Control& control) {
            if (!control.hwnd) return;
            g_controls.erase(std::remove_if(g_controls.begin(), g_controls.end(),
                [](const Control& known) { return !IsWindow(known.hwnd); }), g_controls.end());
            for (Control& known : g_controls) {
                if (known.hwnd != control.hwnd) continue;
                known = control;
                return;
            }
            g_controls.push_back(control);
        }
    }

    void Update(HWND window, const std::vector<Region>& regions) {
        g_surfaces.erase(std::remove_if(g_surfaces.begin(), g_surfaces.end(),
            [](const Surface& surface) { return !IsWindow(surface.window); }), g_surfaces.end());
        auto surface = std::find_if(g_surfaces.begin(), g_surfaces.end(),
            [window](const Surface& candidate) { return candidate.window == window; });
        if (surface == g_surfaces.end()) surface = g_surfaces.insert(surface, { window, {} });

        const std::vector<Region>& old = surface->regions;
        const bool unchanged = std::equal(regions.begin(), regions.end(), old.begin(), old.end(),
            [](const Region& a, const Region& b) { return EqualRect(&a.rect, &b.rect) && a.text == b.text; });
        if (!unchanged) surface->regions = regions;

        // The picture changed under a resting cursor.
        const bool onControl = FindControl(g_target.window) != nullptr;
        if (!g_target.window || (!onControl && (unchanged || g_target.window != window))) return;
        if (!(TargetAt(g_target.window) == g_target)) Hide();
        else if (g_visible) ShowTip();
    }

    void SetControl(HWND control, const wchar_t* text) {
        AddControl({ control, text, nullptr });
    }

    void SetControl(HWND control, std::wstring (*text)(HWND)) {
        AddControl({ control, nullptr, text });
    }

    void Filter(const MSG& msg) {
        switch (msg.message) {
        case WM_MOUSEMOVE:
            HandleMove(msg);
            break;
        case WM_MOUSELEAVE:
            if (msg.hwnd != g_tracked) break; // Late: the cursor is already on the next window.
            g_tracked = nullptr;
            Hide();
            break;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_MOUSEWHEEL:
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            g_dismissed = true;
            HideWindow();
            break;
        }
    }

    void Hide() {
        HideWindow();
        g_target = {};
        g_dismissed = false;
    }
}
