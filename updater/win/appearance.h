// SPDX-License-Identifier: MIT
#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <cmath>
#include <initializer_list>
#include "icons.h" // Generated from updater/assets/icons.

namespace G = Gdiplus;

namespace ui {

// Store a role, never a resolved color, in long-lived status messages.
enum class Tone { Normal, Quiet, Info, Success, Warning, Error };

// Graphite: neutral surfaces and a near-black (or near-white) primary action.
struct Palette {
    COLORREF bg, sub, line, line2, frame;
    COLORREF text, secondary, muted;
    COLORREF primary, on_primary, primary_hot, hover, pressed;
    COLORREF success, warning, warn_bg, warn_line, error, info;

    COLORREF ink(Tone tone) const {
        switch (tone) {
            case Tone::Quiet: return muted;
            case Tone::Info: return info;
            case Tone::Success: return success;
            case Tone::Warning: return warning;
            case Tone::Error: return error;
            default: return text;
        }
    }
};

constexpr Palette light = {
    RGB(255, 255, 255), RGB(250, 250, 250), RGB(229, 229, 232), RGB(214, 214, 219), RGB(198, 198, 204),
    RGB(12, 12, 15), RGB(82, 82, 91), RGB(138, 138, 147),
    RGB(24, 24, 27), RGB(255, 255, 255), RGB(54, 54, 60), RGB(244, 244, 245), RGB(233, 233, 236),
    RGB(22, 163, 74), RGB(180, 83, 9), RGB(255, 250, 235), RGB(250, 226, 154), RGB(220, 38, 38), RGB(79, 70, 229),
};
constexpr Palette dark = {
    RGB(12, 12, 14), RGB(18, 18, 21), RGB(36, 36, 41), RGB(52, 52, 59), RGB(58, 58, 66),
    RGB(247, 247, 248), RGB(179, 179, 188), RGB(120, 120, 129),
    RGB(244, 244, 245), RGB(12, 12, 15), RGB(212, 212, 216), RGB(28, 28, 32), RGB(38, 38, 43),
    RGB(74, 222, 128), RGB(251, 191, 36), RGB(34, 26, 8), RGB(77, 60, 15), RGB(248, 113, 113), RGB(129, 140, 248),
};

inline COLORREF mix(COLORREF a, COLORREF b, float t) {
    auto c = [t](int x, int y) { return (BYTE)(x + (y - x) * t + 0.5f); };
    return RGB(c(GetRValue(a), GetRValue(b)), c(GetGValue(a), GetGValue(b)), c(GetBValue(a), GetBValue(b)));
}

inline G::Color gdip(COLORREF c, BYTE alpha = 255) { return G::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c)); }

// Pixel (x, y) covers [x, x+1), so filled edges on whole coordinates are sharp.
struct Canvas {
    G::Graphics g;
    explicit Canvas(HDC dc) : g(dc) {
        g.SetSmoothingMode(G::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(G::PixelOffsetModeHalf);
    }
};

inline void rounded_path(G::GraphicsPath &path, float x, float y, float w, float h, float radius) {
    float d = 2 * radius;
    if (d > h) d = h;
    if (d > w) d = w;
    if (d <= 0) {
        path.AddRectangle(G::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}

// A box with an inner border of whole pixels.
inline void box(G::Graphics &g, RECT r, float radius, COLORREF fill, COLORREF border = CLR_INVALID, float width = 1.f) {
    float x = (float)r.left, y = (float)r.top, w = (float)(r.right - r.left), h = (float)(r.bottom - r.top);
    if (border != CLR_INVALID && fill != CLR_INVALID) {
        G::GraphicsPath outer, inner;
        rounded_path(outer, x, y, w, h, radius);
        rounded_path(inner, x + width, y + width, w - 2 * width, h - 2 * width, radius - width);
        G::SolidBrush edge(gdip(border)), face(gdip(fill));
        g.FillPath(&edge, &outer);
        g.FillPath(&face, &inner);
    } else if (fill != CLR_INVALID) {
        G::GraphicsPath path;
        rounded_path(path, x, y, w, h, radius);
        G::SolidBrush brush(gdip(fill));
        g.FillPath(&brush, &path);
    } else if (border != CLR_INVALID) {
        G::GraphicsPath path;
        rounded_path(path, x + width / 2, y + width / 2, w - width, h - width, radius - width / 2);
        G::Pen pen(gdip(border), width);
        g.DrawPath(&pen, &path);
    }
}

// A strip rounded only along its top (or bottom) edge.
inline void band(G::Graphics &g, RECT r, float radius, bool top, COLORREF color) {
    const float x = (float)r.left, y = (float)r.top, w = (float)(r.right - r.left), h = (float)(r.bottom - r.top);
    const float d = 2 * radius;
    G::GraphicsPath path;
    if (top) {
        path.AddArc(x, y, d, d, 180, 90);
        path.AddArc(x + w - d, y, d, d, 270, 90);
        path.AddLine(x + w, y + h, x, y + h);
    } else {
        path.AddLine(x, y, x + w, y);
        path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
        path.AddArc(x, y + h - d, d, d, 90, 90);
    }
    path.CloseFigure();
    G::SolidBrush brush(gdip(color));
    g.FillPath(&brush, &path);
}

inline void fill(G::Graphics &g, RECT r, COLORREF color) {
    G::SolidBrush brush(gdip(color));
    g.FillRectangle(&brush, (INT)r.left, (INT)r.top, (INT)(r.right - r.left), (INT)(r.bottom - r.top));
}

inline void dot(G::Graphics &g, float cx, float cy, float diameter, COLORREF color) {
    G::SolidBrush brush(gdip(color));
    g.FillEllipse(&brush, cx - diameter / 2, cy - diameter / 2, diameter, diameter);
}

// A line icon from the generated table, drawn on its 24 unit grid.
inline void icon(G::Graphics &g, Icon symbol, float x, float y, float size, COLORREF color, float stroke = 1.75f) {
    const float *d = icon_paths[(int)symbol];
    const float s = size / 24.f;
    auto point = [&](const float *v) { return G::PointF(x + s * v[0], y + s * v[1]); };
    G::SolidBrush ink(gdip(color));
    G::GraphicsPath path;
    G::PointF at, start;
    for (;;) {
        const int op = (int)*d++;
        if (op == 0) {
            path.StartFigure();
            at = start = point(d);
            d += 2;
        } else if (op == 1) {
            const G::PointF to = point(d);
            path.AddLine(at, to);
            at = to;
            d += 2;
        } else if (op == 2) {
            const G::PointF to = point(d + 4);
            path.AddBezier(at, point(d), point(d + 2), to);
            at = to;
            d += 6;
        } else if (op == 3) {
            path.CloseFigure();
            at = start;
        } else if (op == 5) {
            const G::PointF center = point(d);
            const float width = stroke * s;
            g.FillEllipse(&ink, center.X - width / 2, center.Y - width / 2, width, width);
            d += 2;
        } else {
            break;
        }
    }
    G::Pen pen(&ink, stroke * s);
    pen.SetLineCap(G::LineCapRound, G::LineCapRound, G::DashCapRound);
    pen.SetLineJoin(G::LineJoinRound);
    g.DrawPath(&pen, &path);
}

} // namespace ui
