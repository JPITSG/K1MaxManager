// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <initializer_list>

namespace G = Gdiplus;

namespace ui {

// Store a role, never a resolved color, in long-lived status messages.
enum class Tone { Normal, Quiet, Info, Success, Warning, Error };
struct Palette {
    COLORREF bg, banner, card, border, inset, track;
    COLORREF text, secondary, muted;
    COLORREF accent, violet, action, hot, down;
    COLORREF success, warning, error;

    COLORREF ink(Tone tone) const {
        switch (tone) {
            case Tone::Quiet: return muted;
            case Tone::Info: return accent;
            case Tone::Success: return success;
            case Tone::Warning: return warning;
            case Tone::Error: return error;
            default: return text;
        }
    }
};

constexpr Palette light = {
    RGB(244, 246, 251), RGB(229, 234, 255), RGB(255, 255, 255), RGB(221, 226, 237), RGB(244, 246, 252), RGB(231, 235, 244),
    RGB(24, 32, 54), RGB(65, 77, 103), RGB(95, 107, 133),
    RGB(61, 83, 212), RGB(124, 69, 207), RGB(68, 84, 224), RGB(52, 65, 206), RGB(44, 54, 179),
    RGB(0, 120, 87), RGB(158, 85, 6), RGB(185, 43, 62),
};
constexpr Palette dark = {
    RGB(16, 20, 31), RGB(33, 40, 73), RGB(28, 34, 49), RGB(49, 58, 79), RGB(37, 45, 65), RGB(46, 55, 75),
    RGB(243, 246, 255), RGB(198, 208, 229), RGB(157, 170, 197),
    RGB(146, 166, 255), RGB(194, 154, 255), RGB(79, 93, 231), RGB(90, 101, 240), RGB(62, 76, 202),
    RGB(88, 225, 180), RGB(255, 192, 106), RGB(255, 136, 151),
};

inline COLORREF mix(COLORREF a, COLORREF b, float t) {
    auto c = [t](int x, int y) { return (BYTE)(x + (y - x) * t + 0.5f); };
    return RGB(c(GetRValue(a), GetRValue(b)), c(GetGValue(a), GetGValue(b)), c(GetBValue(a), GetBValue(b)));
}

inline G::Color gdip(COLORREF c, BYTE alpha = 255) { return G::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c)); }

inline void round_rect(G::Graphics &g, RECT r, int radius, COLORREF fill, COLORREF border = CLR_INVALID, float thickness = 1.f) {
    G::GraphicsPath path;
    float x = (float)r.left, y = (float)r.top, w = (float)(r.right - r.left), h = (float)(r.bottom - r.top);
    float d = (float)(2 * radius);
    if (d > h) d = h;
    if (d > w) d = w;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
    if (fill != CLR_INVALID) {
        G::SolidBrush brush(gdip(fill));
        g.FillPath(&brush, &path);
    }
    if (border != CLR_INVALID) {
        G::Pen pen(gdip(border), thickness);
        g.DrawPath(&pen, &path);
    }
}

// One set of line icons for both palettes, independent of installed symbol fonts.
// All coordinates are on a 24 x 24 grid.
enum class Icon { Bluetooth, Keyboard, Radio, Sun, Moon, Help, Rescan, Upload, Arrow, Clock, Info, Check, Activity, Folder, Copy, Bulb, Controls, Remove };

inline void icon(G::Graphics &g, Icon symbol, int x, int y, int size, COLORREF color) {
    G::GraphicsState state = g.Save();
    g.TranslateTransform((float)x, (float)y);
    g.ScaleTransform(size / 24.f, size / 24.f);
    G::Pen pen(gdip(color), 1.9f);
    pen.SetLineCap(G::LineCapRound, G::LineCapRound, G::DashCapRound);
    pen.SetLineJoin(G::LineJoinRound);
    G::SolidBrush brush(gdip(color));
    auto line = [&](int a, int b, int c, int d) { g.DrawLine(&pen, a, b, c, d); };
    auto dot = [&](float cx, float cy, float r) { g.FillEllipse(&brush, cx-r, cy-r, 2*r, 2*r); };
    switch (symbol) {
        case Icon::Bulb:
            g.DrawArc(&pen, 5, 2, 14, 14, 125.f, 290.f);
            line(8,15,9,17); line(16,15,15,17); line(9,18,15,18); line(10,21,14,21);
            line(12,17,12,11); line(10,9,12,11); line(14,9,12,11);
            break;
        case Icon::Remove:
            line(3,6,21,6); line(9,3,15,3); line(6,7,7,21); line(7,21,17,21);
            line(17,21,18,7); line(10,10,10,17); line(14,10,14,17);
            break;
        case Icon::Controls:
            line(3,7,6,7); line(12,7,21,7); line(3,17,12,17); line(18,17,21,17);
            g.DrawEllipse(&pen,6,4,6,6); g.DrawEllipse(&pen,12,14,6,6);
            break;
        case Icon::Bluetooth:
            line(5, 6, 18, 17); line(18, 17, 12, 22); line(12, 22, 12, 2);
            line(12, 2, 18, 7); line(18, 7, 5, 18);
            break;
        case Icon::Keyboard:
            round_rect(g, {1, 5, 23, 19}, 3, CLR_INVALID, color, 1.9f);
            for (int i = 0; i < 5; ++i) for (int j = 0; j < 2; ++j) dot(5 + i*3.5f, 9 + j*3, 1);
            line(8, 15, 16, 15);
            break;
        case Icon::Radio:
            dot(12, 12, 2.4f);
            for (int angle : {-48, 132}) {
                g.DrawArc(&pen, 6, 6, 12, 12, (float)angle, 96.f);
                g.DrawArc(&pen, 2, 2, 20, 20, (float)angle, 96.f);
            }
            break;
        case Icon::Sun:
            g.DrawEllipse(&pen, 7, 7, 10, 10);
            line(12, 1, 12, 3); line(12, 21, 12, 23); line(1, 12, 3, 12); line(21, 12, 23, 12);
            line(4, 4, 6, 6); line(18, 18, 20, 20); line(4, 20, 6, 18); line(18, 6, 20, 4);
            break;
        case Icon::Moon: {
            G::GraphicsPath moon;
            moon.AddBezier(10, 2, -2, 5, 1, 22, 13, 21);
            moon.AddBezier(13, 21, 17, 21, 20, 18, 21, 15);
            moon.AddBezier(21, 15, 13, 17, 6, 10, 10, 2);
            moon.CloseFigure();
            g.DrawPath(&pen, &moon);
            break;
        }
        case Icon::Help:
            g.DrawEllipse(&pen, 2, 2, 20, 20);
            g.DrawBezier(&pen, 9, 9, 10, 5, 16, 6, 15, 10);
            g.DrawBezier(&pen, 15, 10, 15, 12, 12, 12, 12, 14);
            dot(12, 17, 1.1f);
            break;
        case Icon::Rescan:
            g.DrawArc(&pen, 3, 3, 18, 18, 190.f, 145.f);
            g.DrawArc(&pen, 3, 3, 18, 18, 10.f, 145.f);
            line(21, 3, 21, 8); line(21, 8, 16, 8);
            line(3, 21, 3, 16); line(3, 16, 8, 16);
            break;
        case Icon::Upload:
            line(12, 3, 12, 15); line(7, 8, 12, 3); line(12, 3, 17, 8);
            line(3, 15, 3, 20); line(3, 20, 21, 20); line(21, 20, 21, 15);
            break;
        case Icon::Arrow:
            line(3, 12, 21, 12); line(15, 6, 21, 12); line(21, 12, 15, 18);
            break;
        case Icon::Clock:
            g.DrawEllipse(&pen, 2, 2, 20, 20);
            line(12, 6, 12, 12); line(12, 12, 16, 14);
            break;
        case Icon::Info:
            g.DrawEllipse(&pen, 2, 2, 20, 20);
            dot(12, 8, 1.2f); line(12, 12, 12, 16);
            break;
        case Icon::Check:
            line(4, 12, 10, 18); line(10, 18, 21, 6);
            break;
        case Icon::Activity:
            line(1, 12, 6, 12); line(6, 12, 10, 3); line(10, 3, 14, 21); line(14, 21, 18, 12); line(18, 12, 23, 12);
            break;
        case Icon::Copy:
            round_rect(g, {8, 8, 21, 21}, 3, CLR_INVALID, color, 1.9f);
            line(4, 15, 3, 14); line(3, 14, 3, 5); line(3, 5, 5, 3);
            line(5, 3, 14, 3); line(14, 3, 15, 4);
            break;
        case Icon::Folder: {
            G::Point points[] = {{2, 5}, {9, 5}, {12, 8}, {22, 8}, {22, 20}, {2, 20}, {2, 5}};
            g.DrawLines(&pen, points, 7);
            break;
        }
    }
    g.Restore(state);
}

} // namespace ui
