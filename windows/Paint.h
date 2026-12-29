#pragma once

#include <windows.h>
#include <string>

namespace summit::win {

// The colours of a window's chrome: light, dark, private and Tor windows.
struct Colors {
    COLORREF ink, soft, faint, bar, input, strip, over, accent, page;
};

Colors usualColors(bool dark, COLORREF accent);

// GDI helpers for the double-buffered chrome. Sizes are device pixels.
struct Painter {
    HDC dc;
    void fill(RECT r, COLORREF color, int radius = 0) const
    {
        SetDCBrushColor(dc, color);
        auto brush = GetStockObject(DC_BRUSH);
        if (!radius) {
            FillRect(dc, &r, static_cast<HBRUSH>(brush));
            return;
        }
        auto oldBrush = SelectObject(dc, brush);
        auto oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
        // A null pen leaves out the right and bottom edges.
        RoundRect(dc, r.left, r.top, r.right + 1, r.bottom + 1, radius * 2, radius * 2);
        SelectObject(dc, oldPen);
        SelectObject(dc, oldBrush);
    }
    void frame(RECT r, COLORREF color, int width) const
    {
        fill({ r.left, r.top, r.right, r.top + width }, color);
        fill({ r.left, r.bottom - width, r.right, r.bottom }, color);
        fill({ r.left, r.top, r.left + width, r.bottom }, color);
        fill({ r.right - width, r.top, r.right, r.bottom }, color);
    }
    void text(RECT r, HFONT face, COLORREF color, const wchar_t* caption, UINT alignment = DT_CENTER) const
    {
        SelectObject(dc, face);
        SetTextColor(dc, color);
        DrawTextW(dc, caption, -1, &r, alignment | DT_END_ELLIPSIS | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    }
    int width(HFONT face, const std::wstring& caption) const
    {
        SIZE size {};
        SelectObject(dc, face);
        GetTextExtentPoint32W(dc, caption.c_str(), int(caption.size()), &size);
        return size.cx;
    }
    // A 32-bit premultiplied bitmap of side x side pixels.
    void icon(HBITMAP bitmap, int side, int x, int y, BYTE alpha = 255) const
    {
        auto source = CreateCompatibleDC(dc);
        auto old = SelectObject(source, bitmap);
        GdiAlphaBlend(dc, x, y, side, side, source, 0, 0, side, side, { AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA });
        SelectObject(source, old);
        DeleteDC(source);
    }
};

inline COLORREF mix(COLORREF a, COLORREF b, int percent)
{
    auto part = [&](int x, int y) { return BYTE(x + (y - x) * percent / 100); };
    return RGB(part(GetRValue(a), GetRValue(b)), part(GetGValue(a), GetGValue(b)), part(GetBValue(a), GetBValue(b)));
}

} // namespace summit::win
