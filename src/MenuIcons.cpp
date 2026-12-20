#include "MenuIcons.h"
#include "UiScale.h"

namespace {
constexpr int kCanvas = 80; // White shapes on black, shrunk to the icon and used as its coverage.
constexpr int kSize = 16;   // Units.

struct Dib {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old = nullptr;
    DWORD* bits = nullptr;

    explicit Dib(int size) {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = size;
        info.bmiHeader.biHeight = -size;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void* raw = nullptr;
        dc = CreateCompatibleDC(nullptr);
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &raw, nullptr, 0);
        bits = static_cast<DWORD*>(raw);
        if (bitmap) old = SelectObject(dc, bitmap);
    }
    ~Dib() {
        if (old) SelectObject(dc, old);
        if (bitmap) DeleteObject(bitmap);
        DeleteDC(dc);
    }
    HBITMAP Release() {
        SelectObject(dc, old);
        old = nullptr;
        HBITMAP result = bitmap;
        bitmap = nullptr;
        return result;
    }
};

void Eye(HDC dc) {
    const POINT upper[4] = { { 6, 40 }, { 24, 10 }, { 56, 10 }, { 74, 40 } };
    const POINT lower[4] = { { 6, 40 }, { 24, 70 }, { 56, 70 }, { 74, 40 } };
    PolyBezier(dc, upper, 4);
    PolyBezier(dc, lower, 4);
    Ellipse(dc, 30, 30, 51, 51);
}

void Draw(HDC dc, MenuIcons::Icon icon) {
    switch (icon) {
    case MenuIcons::Delete:
        MoveToEx(dc, 16, 16, nullptr);
        LineTo(dc, 64, 64);
        MoveToEx(dc, 64, 16, nullptr);
        LineTo(dc, 16, 64);
        break;
    case MenuIcons::Edit: {
        const POINT pencil[] = { { 10, 70 }, { 14, 50 }, { 52, 12 }, { 68, 28 }, { 30, 66 }, { 10, 70 } };
        Polyline(dc, pencil, 6);
        MoveToEx(dc, 42, 22, nullptr);
        LineTo(dc, 58, 38);
        break;
    }
    case MenuIcons::Complete: {
        const POINT tick[] = { { 12, 42 }, { 32, 62 }, { 68, 20 } };
        Polyline(dc, tick, 3);
        break;
    }
    case MenuIcons::Reopen: { // An arrow turning back.
        const POINT head[] = { { 30, 10 }, { 12, 28 }, { 30, 46 } };
        Polyline(dc, head, 3);
        const POINT tail[] = { { 12, 28 }, { 46, 28 }, { 74, 28 }, { 74, 66 }, { 46, 66 }, { 40, 66 }, { 34, 66 }, { 28, 66 } };
        MoveToEx(dc, tail[0].x, tail[0].y, nullptr);
        LineTo(dc, tail[1].x, tail[1].y);
        PolyBezierTo(dc, tail + 2, 3);
        LineTo(dc, tail[7].x, tail[7].y);
        break;
    }
    case MenuIcons::HiddenEye:
        Eye(dc);
        MoveToEx(dc, 14, 68, nullptr);
        LineTo(dc, 66, 12);
        break;
    case MenuIcons::Eye:
        Eye(dc);
        break;
    case MenuIcons::CheckedBox: {
        const POINT tick[] = { { 25, 41 }, { 36, 53 }, { 56, 29 } };
        Polyline(dc, tick, 3);
        RoundRect(dc, 10, 10, 71, 71, 14, 14);
        break;
    }
    case MenuIcons::EmptyBox:
        RoundRect(dc, 10, 10, 71, 71, 14, 14);
        break;
    }
}

HBITMAP Render(MenuIcons::Icon icon) {
    const int size = UiScale::Px(kSize);
    Dib canvas(kCanvas);
    Dib result(size);
    if (!canvas.bits || !result.bits) return nullptr;

    LOGBRUSH white{ BS_SOLID, RGB(255, 255, 255), 0 };
    HPEN pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND, 7, &white, 0, nullptr);
    HGDIOBJ oldPen = SelectObject(canvas.dc, pen);
    HGDIOBJ oldBrush = SelectObject(canvas.dc, GetStockObject(NULL_BRUSH));
    Draw(canvas.dc, icon);
    SelectObject(canvas.dc, oldBrush);
    SelectObject(canvas.dc, oldPen);
    DeleteObject(pen);

    SetStretchBltMode(result.dc, HALFTONE);
    SetBrushOrgEx(result.dc, 0, 0, nullptr);
    StretchBlt(result.dc, 0, 0, size, size, canvas.dc, 0, 0, kCanvas, kCanvas, SRCCOPY);
    GdiFlush();
    const COLORREF color = GetSysColor(COLOR_MENUTEXT);
    for (int i = 0; i < size * size; ++i) { // Premultiplied, as menus need it.
        const DWORD alpha = result.bits[i] & 0xFF;
        result.bits[i] = alpha << 24 | (GetRValue(color) * alpha / 255) << 16 |
            (GetGValue(color) * alpha / 255) << 8 | (GetBValue(color) * alpha / 255);
    }
    return result.Release();
}
}

MenuIcons::MenuIcons(HMENU owner) : menu(owner) {
    MENUINFO info{ sizeof(info) };
    info.fMask = MIM_STYLE;
    info.dwStyle = MNS_CHECKORBMP;
    SetMenuInfo(menu, &info);
}

MenuIcons::~MenuIcons() {
    for (HBITMAP bitmap : bitmaps) DeleteObject(bitmap);
}

void MenuIcons::Set(UINT itemId, Icon icon) {
    HBITMAP bitmap = Render(icon);
    if (!bitmap) return;
    bitmaps.push_back(bitmap);
    MENUITEMINFOW item{ sizeof(item) };
    item.fMask = MIIM_BITMAP;
    item.hbmpItem = bitmap;
    SetMenuItemInfoW(menu, itemId, FALSE, &item);
}
