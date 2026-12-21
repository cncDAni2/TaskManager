#include "Drawing.h"
#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <utility>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

COLORREF MixColors(COLORREF base, COLORREF over, int percent) {
    const auto mix = [percent](int a, int b) { return a + (b - a) * percent / 100; };
    return RGB(mix(GetRValue(base), GetRValue(over)), mix(GetGValue(base), GetGValue(over)),
        mix(GetBValue(base), GetBValue(over)));
}

void FillRoundRect(HDC hdc, const RECT& rc, COLORREF fill, COLORREF border, int radius) {
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldBrush = SelectObject(hdc, brush);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

void ApplyDarkModeTitleBar(HWND hWnd, bool dark) {
    BOOL useDark = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hWnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &useDark, sizeof(useDark));
}

namespace {
constexpr int kSize = 20;
constexpr int kScale = 4;
constexpr int kBig = kSize * kScale;

// GDI has no anti-aliasing: `drawShape` paints a white shape on an 80x80 black canvas, which is
// shrunk with HALFTONE averaging and used as coverage to blend `color` over the 20x20 target.
// `units`: the drawn size (the canvas is still 80x80, so 40 is drawn at 2x).
void DrawSmoothShape(HDC hdc, const RECT& rc, COLORREF color, void (*drawShape)(HDC), int units = kSize) {
    // Blended in real pixels, so the icon stays smooth at any display scale.
    const bool scaled = UiScale::IsScaled(hdc);
    UiScale::PixelScope pixels(hdc);
    const int size = scaled ? UiScale::Px(units) : units;
    const int unitsLeft = rc.left + (rc.right - rc.left - units) / 2;
    const int unitsTop = rc.top + (rc.bottom - rc.top - units) / 2;
    const int left = scaled ? UiScale::Px(unitsLeft) : unitsLeft;
    const int top = scaled ? UiScale::Px(unitsTop) : unitsTop;

    auto createDib = [hdc](int size, HDC& dc, DWORD*& bits) {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = size;
        bi.bmiHeader.biHeight = -size;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* raw = nullptr;
        HBITMAP bmp = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &raw, nullptr, 0);
        dc = CreateCompatibleDC(hdc);
        bits = static_cast<DWORD*>(raw);
        return std::make_pair(bmp, SelectObject(dc, bmp));
    };

    HDC bigDc = nullptr, maskDc = nullptr, destDc = nullptr;
    DWORD* bigBits = nullptr;
    DWORD* maskBits = nullptr;
    DWORD* destBits = nullptr;
    auto big = createDib(kBig, bigDc, bigBits);
    auto mask = createDib(size, maskDc, maskBits);
    auto dest = createDib(size, destDc, destBits);

    if (bigBits && maskBits && destBits) {
        drawShape(bigDc);

        SetStretchBltMode(maskDc, HALFTONE);
        SetBrushOrgEx(maskDc, 0, 0, nullptr);
        StretchBlt(maskDc, 0, 0, size, size, bigDc, 0, 0, kBig, kBig, SRCCOPY);
        GdiFlush();
        BitBlt(destDc, 0, 0, size, size, hdc, left, top, SRCCOPY);
        GdiFlush();

        const int r = GetRValue(color), g = GetGValue(color), b = GetBValue(color);
        for (int i = 0; i < size * size; ++i) {
            const int a = maskBits[i] & 0xFF;
            if (a == 0) continue;
            const DWORD px = destBits[i];
            const int db = px & 0xFF, dg = (px >> 8) & 0xFF, dr = (px >> 16) & 0xFF;
            destBits[i] = static_cast<DWORD>(((dr * (255 - a) + r * a) / 255) << 16 |
                ((dg * (255 - a) + g * a) / 255) << 8 | ((db * (255 - a) + b * a) / 255));
        }
        BitBlt(hdc, left, top, size, size, destDc, 0, 0, SRCCOPY);
    }

    auto release = [](HDC dc, const std::pair<HBITMAP, HGDIOBJ>& dib) {
        if (dc) {
            SelectObject(dc, dib.second);
            DeleteDC(dc);
        }
        if (dib.first) DeleteObject(dib.first);
    };
    release(bigDc, big);
    release(maskDc, mask);
    release(destDc, dest);
}
}

void DrawSmoothIcon(HDC hdc, const RECT& rc, COLORREF color, void (*drawShape)(HDC)) {
    DrawSmoothShape(hdc, rc, color, drawShape);
}

// Two arcs chasing each other clockwise, each ending in an arrowhead.
void DrawRepeatIcon(HDC hdc, const RECT& rc, COLORREF color) {
    DrawSmoothShape(hdc, rc, color, [](HDC bigDc) {
        constexpr double pi = 3.14159265358979323846;
        constexpr double cx = 40.0, cy = 40.0, radius = 26.0;
        LOGBRUSH lb{ BS_SOLID, RGB(255, 255, 255), 0 };
        HPEN pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_FLAT, 9, &lb, 0, nullptr);
        HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
        HGDIOBJ oldPen = SelectObject(bigDc, pen);
        HGDIOBJ oldBrush = SelectObject(bigDc, white);
        // Angles grow clockwise on screen (y points down).
        for (double startDeg : { 195.0, 15.0 }) {
            const double endDeg = startDeg + 125.0;
            POINT arc[24];
            for (int i = 0; i < 24; ++i) {
                const double a = (startDeg + (endDeg - startDeg) * i / 23.0) * pi / 180.0;
                arc[i] = { static_cast<LONG>(std::lround(cx + radius * std::cos(a))),
                    static_cast<LONG>(std::lround(cy + radius * std::sin(a))) };
            }
            Polyline(bigDc, arc, 24);
            const double e = endDeg * pi / 180.0;
            const double ex = cx + radius * std::cos(e), ey = cy + radius * std::sin(e);
            const double tx = -std::sin(e), ty = std::cos(e); // Clockwise tangent.
            const double nx = std::cos(e), ny = std::sin(e);  // Outward normal.
            SelectObject(bigDc, GetStockObject(NULL_PEN));
            const POINT head[3] = {
                { static_cast<LONG>(std::lround(ex + tx * 16)), static_cast<LONG>(std::lround(ey + ty * 16)) },
                { static_cast<LONG>(std::lround(ex + nx * 14 - tx * 2)), static_cast<LONG>(std::lround(ey + ny * 14 - ty * 2)) },
                { static_cast<LONG>(std::lround(ex - nx * 14 - tx * 2)), static_cast<LONG>(std::lround(ey - ny * 14 - ty * 2)) } };
            Polygon(bigDc, head, 3);
            SelectObject(bigDc, pen);
        }
        SelectObject(bigDc, oldBrush);
        SelectObject(bigDc, oldPen);
        DeleteObject(white);
        DeleteObject(pen);
    });
}

namespace {
void DrawSpeakerBody(HDC bigDc) {
    HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
    HGDIOBJ oldBrush = SelectObject(bigDc, white);
    HGDIOBJ oldPen = SelectObject(bigDc, GetStockObject(NULL_PEN));
    const POINT body[] = { { 6, 28 }, { 22, 28 }, { 42, 10 }, { 42, 70 }, { 22, 52 }, { 6, 52 } };
    Polygon(bigDc, body, 6);
    SelectObject(bigDc, oldPen);
    SelectObject(bigDc, oldBrush);
    DeleteObject(white);
}

HPEN CreateRoundPen(int width) {
    LOGBRUSH lb{ BS_SOLID, RGB(255, 255, 255), 0 };
    return ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND, width, &lb, 0, nullptr);
}
}

// Speaker with sound waves, or crossed out when muted.
void DrawSpeakerIcon(HDC hdc, const RECT& rc, COLORREF color, bool muted) {
    DrawSmoothShape(hdc, rc, color, muted ? +[](HDC bigDc) {
        DrawSpeakerBody(bigDc);
        HPEN pen = CreateRoundPen(8);
        HGDIOBJ oldPen = SelectObject(bigDc, pen);
        MoveToEx(bigDc, 54, 28, nullptr);
        LineTo(bigDc, 74, 52);
        MoveToEx(bigDc, 54, 52, nullptr);
        LineTo(bigDc, 74, 28);
        SelectObject(bigDc, oldPen);
        DeleteObject(pen);
    } : +[](HDC bigDc) {
        DrawSpeakerBody(bigDc);
        HPEN pen = CreateRoundPen(7);
        HGDIOBJ oldPen = SelectObject(bigDc, pen);
        // Counterclockwise from lower right to upper right: the arcs open towards the speaker.
        for (int radius : { 14, 28 }) {
            const int offset = radius * 7 / 10;
            Arc(bigDc, 42 - radius, 40 - radius, 42 + radius, 40 + radius,
                42 + offset, 40 + offset, 42 + offset, 40 - offset);
        }
        SelectObject(bigDc, oldPen);
        DeleteObject(pen);
    });
}

// Six dots in two columns: the PIN window's move handle.
void DrawGripIcon(HDC hdc, const RECT& rc, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    HGDIOBJ oldBrush = SelectObject(hdc, brush);
    HGDIOBJ oldPen = SelectObject(hdc, GetStockObject(NULL_PEN));
    const int cx = rc.left + (rc.right - rc.left) / 2;
    const int cy = rc.top + (rc.bottom - rc.top) / 2;
    for (int row = -1; row <= 1; ++row) {
        for (int column : { -4, 4 }) {
            const int x = cx + column;
            const int y = cy + row * 5;
            Ellipse(hdc, x - 2, y - 2, x + 2, y + 2);
        }
    }
    SelectObject(hdc, oldPen);
    SelectObject(hdc, oldBrush);
    DeleteObject(brush);
}

HICON GenerateAppIcon() {
    int cx = 32;
    int cy = 32;
    HDC hdcScreen = GetDC(nullptr);
    HDC hdcMem = CreateCompatibleDC(hdcScreen);

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = cx;
    bi.bmiHeader.biHeight = -cy;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* pBits = nullptr;
    HBITMAP hBmpColor = CreateDIBSection(hdcMem, &bi, DIB_RGB_COLORS, &pBits, nullptr, 0);
    HBITMAP hBmpMask = CreateBitmap(cx, cy, 1, 1, nullptr);

    HGDIOBJ hOld = SelectObject(hdcMem, hBmpColor);

    HBRUSH hBrushBg = CreateSolidBrush(RGB(79, 70, 229));
    HPEN hPenBg = CreatePen(PS_SOLID, 1, RGB(67, 56, 202));
    SelectObject(hdcMem, hBrushBg);
    SelectObject(hdcMem, hPenBg);
    RoundRect(hdcMem, 2, 2, cx - 2, cy - 2, 10, 10);
    DeleteObject(hBrushBg);
    DeleteObject(hPenBg);

    HPEN hPenCheck = CreatePen(PS_SOLID, 3, RGB(255, 255, 255));
    SelectObject(hdcMem, hPenCheck);
    POINT pts[3] = { {8, 17}, {13, 23}, {24, 10} };
    Polyline(hdcMem, pts, 3);
    DeleteObject(hPenCheck);

    SelectObject(hdcMem, hOld);
    DeleteDC(hdcMem);
    ReleaseDC(nullptr, hdcScreen);

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = hBmpMask;
    ii.hbmColor = hBmpColor;
    HICON hIcon = CreateIconIndirect(&ii);

    DeleteObject(hBmpColor);
    DeleteObject(hBmpMask);
    return hIcon;
}

void DrawChevronIcon(HDC hdc, const RECT& rc, COLORREF color, bool pointsRight) {
    static const auto draw = [](HDC big, bool turned) {
        POINT points[3] = { { 22, 32 }, { 40, 50 }, { 58, 32 } };
        if (turned) for (POINT& point : points) std::swap(point.x, point.y);
        HPEN pen = CreateRoundPen(8);
        HGDIOBJ oldPen = SelectObject(big, pen);
        Polyline(big, points, 3);
        SelectObject(big, oldPen);
        DeleteObject(pen);
    };
    if (pointsRight) DrawSmoothIcon(hdc, rc, color, [](HDC big) { draw(big, true); });
    else DrawSmoothIcon(hdc, rc, color, [](HDC big) { draw(big, false); });
}

void DrawSmoothPlusIcon(HDC hdc, const RECT& rc, COLORREF color) {
    DrawSmoothIcon(hdc, rc, color, [](HDC big) {
        // Two bars on whole output pixels (4 canvas units each), centered on the 80x80 canvas:
        // square ends, so no half-covered pixel fades at the tips.
        HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
        const RECT across = { 20, 36, 60, 44 };
        const RECT down = { 36, 20, 44, 60 };
        FillRect(big, &across, white);
        FillRect(big, &down, white);
        DeleteObject(white);
    });
}

void DrawSmoothCrossIcon(HDC hdc, const RECT& rc, COLORREF color) {
    DrawSmoothIcon(hdc, rc, color, [](HDC big) {
        // Mirror-symmetric around the canvas center, which falls on a pixel corner.
        LOGBRUSH lb{ BS_SOLID, RGB(255, 255, 255), 0 };
        HPEN pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_FLAT, 7, &lb, 0, nullptr);
        HGDIOBJ oldPen = SelectObject(big, pen);
        MoveToEx(big, 21, 21, nullptr);
        LineTo(big, 59, 59);
        MoveToEx(big, 59, 21, nullptr);
        LineTo(big, 21, 59);
        SelectObject(big, oldPen);
        DeleteObject(pen);
    });
}

void DrawMoreIcon(HDC hdc, const RECT& rc, COLORREF color) {
    int cx = rc.left + (rc.right - rc.left) / 2;
    int cy = rc.top + (rc.bottom - rc.top) / 2;
    HBRUSH brush = CreateSolidBrush(color);
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ oldBrush = SelectObject(hdc, brush);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    for (int offset : { -5, 0, 5 }) {
        Ellipse(hdc, cx - 2, cy + offset - 2, cx + 2, cy + offset + 2);
    }
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

void DrawSearchIcon(HDC hdc, const RECT& rc, COLORREF color) {
    int cx = rc.left + (rc.right - rc.left) / 2;
    int cy = rc.top + (rc.bottom - rc.top) / 2;
    HPEN pen = CreatePen(PS_SOLID, 2, color);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Ellipse(hdc, cx - 6, cy - 6, cx + 3, cy + 3);
    MoveToEx(hdc, cx + 2, cy + 2, nullptr);
    LineTo(hdc, cx + 6, cy + 6);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);
}

void DrawHiddenEyeIcon(HDC hdc, const RECT& rc, COLORREF color) {
    int cx = rc.left + (rc.right - rc.left) / 2;
    int cy = rc.top + (rc.bottom - rc.top) / 2;
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    const POINT upperLid[4] = { { cx - 7, cy }, { cx - 3, cy - 6 }, { cx + 3, cy - 6 }, { cx + 7, cy } };
    const POINT lowerLid[4] = { { cx - 7, cy }, { cx - 3, cy + 6 }, { cx + 3, cy + 6 }, { cx + 7, cy } };
    PolyBezier(hdc, upperLid, 4);
    PolyBezier(hdc, lowerLid, 4);
    Ellipse(hdc, cx - 2, cy - 2, cx + 3, cy + 3);
    HPEN slash = CreatePen(PS_SOLID, 2, color);
    SelectObject(hdc, slash);
    MoveToEx(hdc, cx - 6, cy + 6, nullptr);
    LineTo(hdc, cx + 6, cy - 6);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);
    DeleteObject(slash);
}

void DrawFocusIcon(HDC hdc, const RECT& rc, COLORREF color) {
    int cx = rc.left + (rc.right - rc.left) / 2;
    int cy = rc.top + (rc.bottom - rc.top) / 2;
    HPEN hPen = CreatePen(PS_SOLID, 2, color);
    HGDIOBJ hOldPen = SelectObject(hdc, hPen);
    HGDIOBJ hOldBrush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Ellipse(hdc, cx - 6, cy - 6, cx + 7, cy + 7);
    Ellipse(hdc, cx - 2, cy - 2, cx + 3, cy + 3);
    MoveToEx(hdc, cx, cy - 9, nullptr);
    LineTo(hdc, cx, cy - 6);
    MoveToEx(hdc, cx, cy + 6, nullptr);
    LineTo(hdc, cx, cy + 9);
    MoveToEx(hdc, cx - 9, cy, nullptr);
    LineTo(hdc, cx - 6, cy);
    MoveToEx(hdc, cx + 6, cy, nullptr);
    LineTo(hdc, cx + 9, cy);
    SelectObject(hdc, hOldBrush);
    SelectObject(hdc, hOldPen);
    DeleteObject(hPen);
}

void DrawPinIcon(HDC hdc, const RECT& rc, COLORREF color, bool /*isPinned*/) {
    int cx = rc.left + (rc.right - rc.left) / 2;
    int cy = rc.top + (rc.bottom - rc.top) / 2;

    HPEN hPen = CreatePen(PS_SOLID, 2, color);
    HBRUSH hBrush = CreateSolidBrush(color);
    HGDIOBJ hOldPen = SelectObject(hdc, hPen);
    HGDIOBJ hOldBrush = SelectObject(hdc, hBrush);

    // Needle pointing downwards
    HPEN hNeedlePen = CreatePen(PS_SOLID, 1, color);
    SelectObject(hdc, hNeedlePen);
    MoveToEx(hdc, cx, cy + 2, nullptr);
    LineTo(hdc, cx, cy + 8);
    SelectObject(hdc, hPen);
    DeleteObject(hNeedlePen);

    // Base collar
    MoveToEx(hdc, cx - 5, cy + 2, nullptr);
    LineTo(hdc, cx + 6, cy + 2);

    // Body (tapered)
    POINT bodyPts[4] = {
        { cx - 4, cy + 2 },
        { cx - 2, cy - 3 },
        { cx + 3, cy - 3 },
        { cx + 5, cy + 2 }
    };
    Polygon(hdc, bodyPts, 4);

    // Head cap
    RoundRect(hdc, cx - 5, cy - 6, cx + 6, cy - 2, 2, 2);

    // Top knob
    RoundRect(hdc, cx - 2, cy - 8, cx + 3, cy - 5, 2, 2);

    SelectObject(hdc, hOldBrush);
    SelectObject(hdc, hOldPen);
    DeleteObject(hBrush);
    DeleteObject(hPen);
}

void DrawCloudIcon(HDC hdc, const RECT& rc, COLORREF color, bool filled) {
    int cx = rc.left + (rc.right - rc.left) / 2;
    int cy = rc.top + (rc.bottom - rc.top) / 2;

    HPEN hPen = CreatePen(PS_SOLID, 1, color);
    HBRUSH hBrush = filled ? CreateSolidBrush(color) : (HBRUSH)GetStockObject(NULL_BRUSH);
    HGDIOBJ hOldPen = SelectObject(hdc, hPen);
    HGDIOBJ hOldBrush = SelectObject(hdc, hBrush);

    // Pill base
    RoundRect(hdc, cx - 7, cy, cx + 8, cy + 6, 4, 4);
    // Left puff
    Ellipse(hdc, cx - 6, cy - 3, cx + 1, cy + 4);
    // Center puff (taller)
    Ellipse(hdc, cx - 3, cy - 6, cx + 4, cy + 3);
    // Right puff
    Ellipse(hdc, cx + 1, cy - 2, cx + 8, cy + 4);

    SelectObject(hdc, hOldPen);
    SelectObject(hdc, hOldBrush);
    DeleteObject(hPen);
    if (filled) DeleteObject(hBrush);
}

void DrawSettingsIcon(HDC hdc, const RECT& rc, COLORREF color, COLORREF backgroundColor) {
    constexpr int toothCount = 8;
    constexpr int verticesPerTooth = 5;
    constexpr double pi = 3.14159265358979323846;
    // Angles are relative to each tooth center: root-start, tip-start, tip-end, root-end, gap midpoint.
    constexpr double angleOffsets[verticesPerTooth] = { -19.0, -10.0, 10.0, 19.0, 22.5 };
    constexpr double radiusFactors[verticesPerTooth] = { 0.7, 1.0, 1.0, 0.7, 0.7 };

    const int cx = rc.left + (rc.right - rc.left) / 2;
    const int cy = rc.top + (rc.bottom - rc.top) / 2;
    const int width = rc.right - rc.left;
    const int height = rc.bottom - rc.top;
    const int diameter = width < height ? width : height;
    const double outerRadius = diameter / 2.0 - 4.0;

    POINT points[toothCount * verticesPerTooth]{};
    for (int tooth = 0; tooth < toothCount; ++tooth) {
        const double centerAngle = -90.0 + tooth * 360.0 / toothCount;
        for (int vertex = 0; vertex < verticesPerTooth; ++vertex) {
            const double angle = (centerAngle + angleOffsets[vertex]) * pi / 180.0;
            const double radius = outerRadius * radiusFactors[vertex];
            points[tooth * verticesPerTooth + vertex] = {
                static_cast<LONG>(cx + std::lround(std::cos(angle) * radius)),
                static_cast<LONG>(cy + std::lround(std::sin(angle) * radius))
            };
        }
    }

    HBRUSH hBrush = CreateSolidBrush(color);
    HGDIOBJ hOldPen = SelectObject(hdc, GetStockObject(NULL_PEN));
    HGDIOBJ hOldBrush = SelectObject(hdc, hBrush);
    Polygon(hdc, points, _countof(points));

    const int holeRadius = static_cast<int>(std::lround(outerRadius * 0.3));
    HBRUSH hHoleBrush = CreateSolidBrush(backgroundColor);
    SelectObject(hdc, hHoleBrush);
    Ellipse(hdc, cx - holeRadius, cy - holeRadius, cx + holeRadius + 1, cy + holeRadius + 1);

    SelectObject(hdc, hOldBrush);
    SelectObject(hdc, hOldPen);
    DeleteObject(hBrush);
    DeleteObject(hHoleBrush);
}

void DrawTimerIcon(HDC hdc, const RECT& rc, COLORREF color) {
    const int cx = rc.left + (rc.right - rc.left) / 2;
    const int cy = rc.top + (rc.bottom - rc.top) / 2 + 1;
    HPEN pen = CreatePen(PS_SOLID, 2, color);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Ellipse(hdc, cx - 7, cy - 7, cx + 8, cy + 8);
    MoveToEx(hdc, cx, cy, nullptr);
    LineTo(hdc, cx, cy - 4);
    MoveToEx(hdc, cx, cy, nullptr);
    LineTo(hdc, cx + 4, cy + 2);
    MoveToEx(hdc, cx - 3, cy - 10, nullptr);
    LineTo(hdc, cx + 3, cy - 10);
    MoveToEx(hdc, cx, cy - 10, nullptr);
    LineTo(hdc, cx, cy - 7);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);
}

void DrawDownloadIcon(HDC hdc, const RECT& rc, COLORREF color) {
    const int size = (std::min)(rc.right - rc.left, rc.bottom - rc.top);
    const int cx = rc.left + (rc.right - rc.left) / 2;
    const int top = rc.top + (rc.bottom - rc.top - size) / 2;
    const int stroke = (std::max)(2, size / 12);

    HPEN pen = CreatePen(PS_SOLID, stroke, color);
    HBRUSH brush = CreateSolidBrush(color);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    HGDIOBJ oldBrush = SelectObject(hdc, brush);

    // Arrow: shaft and a filled head pointing down.
    const int headTop = top + size * 9 / 20;
    const int headBottom = top + size * 7 / 10;
    MoveToEx(hdc, cx, top + size / 10, nullptr);
    LineTo(hdc, cx, headTop);
    POINT head[3] = { { cx - size / 4, headTop }, { cx + size / 4, headTop }, { cx, headBottom } };
    Polygon(hdc, head, 3);

    // Tray below the arrow.
    const int trayTop = top + size * 7 / 10;
    const int trayBottom = top + size * 9 / 10;
    const int trayLeft = rc.left + (rc.right - rc.left - size) / 2 + size / 8;
    const int trayRight = trayLeft + size * 3 / 4;
    MoveToEx(hdc, trayLeft, trayTop, nullptr);
    LineTo(hdc, trayLeft, trayBottom);
    LineTo(hdc, trayRight, trayBottom);
    LineTo(hdc, trayRight, trayTop - 1);

    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

// Laura's sign: a green rounded L with a small tilted white bow (black outline and knot) on the
// left of its stem's top;
// `crossed` adds a red X (link switched off). Each color is a separate smooth layer.
void DrawLauraIcon(HDC hdc, const RECT& rc, int size, bool crossed) {
    DrawSmoothShape(hdc, rc, RGB(22, 163, 74), [](HDC bigDc) {
        HPEN pen = CreateRoundPen(15);
        HGDIOBJ oldPen = SelectObject(bigDc, pen);
        MoveToEx(bigDc, 30, 34, nullptr);
        LineTo(bigDc, 30, 66);
        LineTo(bigDc, 62, 66);
        SelectObject(bigDc, oldPen);
        DeleteObject(pen);
    }, size);
    static void (*const bowWings)(HDC, int) = [](HDC bigDc, int outline) {
        HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
        LOGBRUSH lb{ BS_SOLID, RGB(255, 255, 255), 0 };
        HPEN pen = outline > 0 ? ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_JOIN_ROUND, outline, &lb, 0, nullptr)
                               : nullptr;
        HGDIOBJ oldBrush = SelectObject(bigDc, white);
        HGDIOBJ oldPen = SelectObject(bigDc, pen ? pen : GetStockObject(NULL_PEN));
        // Small bow on the left of the stem's top, tilted 20° counterclockwise (y points down).
        constexpr double cx = 23.0, cy = 24.0;
        const double c = std::cos(20.0 * 3.14159265358979323846 / 180.0);
        const double s = std::sin(20.0 * 3.14159265358979323846 / 180.0);
        auto at = [&](double x, double y) {
            return POINT{ static_cast<LONG>(std::lround(cx + x * c + y * s)),
                static_cast<LONG>(std::lround(cy - x * s + y * c)) };
        };
        const POINT left[3] = { at(0, 0), at(-12, -7), at(-12, 7) };
        const POINT right[3] = { at(0, 0), at(12, -7), at(12, 7) };
        Polygon(bigDc, left, 3);
        Polygon(bigDc, right, 3);
        SelectObject(bigDc, oldPen);
        SelectObject(bigDc, oldBrush);
        if (pen) DeleteObject(pen);
        DeleteObject(white);
    };
    DrawSmoothShape(hdc, rc, RGB(0, 0, 0), [](HDC bigDc) {
        bowWings(bigDc, 5);
    }, size);
    DrawSmoothShape(hdc, rc, RGB(255, 255, 255), [](HDC bigDc) {
        bowWings(bigDc, 0);
    }, size);
    DrawSmoothShape(hdc, rc, RGB(0, 0, 0), [](HDC bigDc) {
        HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
        HGDIOBJ oldBrush = SelectObject(bigDc, white);
        HGDIOBJ oldPen = SelectObject(bigDc, GetStockObject(NULL_PEN));
        Ellipse(bigDc, 19, 20, 28, 29); // The knot, at the bow's center (23, 24).
        SelectObject(bigDc, oldPen);
        SelectObject(bigDc, oldBrush);
        DeleteObject(white);
    }, size);
    if (!crossed) return;
    DrawSmoothShape(hdc, rc, RGB(220, 38, 38), [](HDC bigDc) {
        HPEN pen = CreateRoundPen(10);
        HGDIOBJ oldPen = SelectObject(bigDc, pen);
        MoveToEx(bigDc, 14, 14, nullptr);
        LineTo(bigDc, 66, 66);
        MoveToEx(bigDc, 66, 14, nullptr);
        LineTo(bigDc, 14, 66);
        SelectObject(bigDc, oldPen);
        DeleteObject(pen);
    }, size);
}

