// SPDX-License-Identifier: MIT
// Windows draws no title bar here: the window paints its own. The left, right
// and bottom resize borders stay native (and invisible on Windows 10), so the
// shadow, snapping and the system menu keep working on Windows 10 and 11.
namespace frame {

inline bool is_button(WPARAM code) { return code == HTMINBUTTON || code == HTMAXBUTTON || code == HTCLOSE; }

LRESULT nccalcsize(HWND hwnd, WPARAM wp, LPARAM lp) {
    RECT *proposed = wp ? &reinterpret_cast<NCCALCSIZE_PARAMS *>(lp)->rgrc[0] : reinterpret_cast<RECT *>(lp);
    const RECT window = *proposed;
    const LRESULT result = DefWindowProcW(hwnd, WM_NCCALCSIZE, wp, lp);
    // A maximized window overhangs its monitor by the border width.
    const LONG border = proposed->left - window.left;
    proposed->top = window.top + (IsZoomed(hwnd) ? border : 0);
    return result;
}

LRESULT hit_test(HWND hwnd, LPARAM lp, const Chrome &c) {
    POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    ScreenToClient(hwnd, &pt);
    RECT client;
    GetClientRect(hwnd, &client);
    if (!PtInRect(&client, pt)) {
        const LRESULT hit = DefWindowProcW(hwnd, WM_NCHITTEST, 0, lp);
        if (!c.resizable && hit >= HTLEFT && hit <= HTBOTTOMRIGHT) return HTBORDER;
        return hit;
    }
    const int edge = S(5);
    if (c.resizable && !IsZoomed(hwnd) && pt.y < edge)
        return pt.x < 2*edge ? HTTOPLEFT : pt.x >= client.right - 2*edge ? HTTOPRIGHT : HTTOP;
    if (PtInRect(&c.close, pt)) return HTCLOSE;
    if (PtInRect(&c.maximize, pt)) return HTMAXBUTTON;
    if (PtInRect(&c.minimize, pt)) return HTMINBUTTON;
    if (PtInRect(&c.icon, pt)) return HTSYSMENU;
    return pt.y < c.height ? HTCAPTION : HTCLIENT;
}

void redraw_buttons(HWND hwnd, const Chrome &c) {
    for (const RECT *r : {&c.minimize, &c.maximize, &c.close})
        if (!IsRectEmpty(r)) InvalidateRect(hwnd, r, FALSE);
}

// Hover, press and click for the painted caption buttons. A release must land
// on the button that was pressed, like the system's own.
bool button_message(HWND hwnd, Caption &state, const Chrome &c, UINT msg, WPARAM wp, LRESULT &result) {
    switch (msg) {
        case WM_NCMOUSEMOVE: {
            const int hot = is_button(wp) ? (int)wp : 0;
            const int down = GetKeyState(VK_LBUTTON) < 0 ? state.down : 0;
            if (hot != state.hot || down != state.down) {
                state.hot = hot;
                state.down = down;
                redraw_buttons(hwnd, c);
            }
            TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE | TME_NONCLIENT, hwnd, 0};
            TrackMouseEvent(&track);
            return false;
        }
        case WM_NCMOUSELEAVE:
            if (state.hot || state.down) {
                state.hot = state.down = 0;
                redraw_buttons(hwnd, c);
            }
            return false;
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
            if (!is_button(wp)) return false;
            state.hot = state.down = (int)wp;
            redraw_buttons(hwnd, c);
            result = 0;
            return true; // DefWindowProc would draw classic buttons over ours.
        case WM_NCLBUTTONUP: {
            const bool click = is_button(wp) && state.down == (int)wp;
            if (state.down) {
                state.down = state.hot = 0;
                redraw_buttons(hwnd, c);
            }
            if (!is_button(wp)) return false;
            if (click)
                SendMessageW(hwnd, WM_SYSCOMMAND, wp == HTCLOSE ? SC_CLOSE : wp == HTMINBUTTON ? SC_MINIMIZE :
                             IsZoomed(hwnd) ? SC_RESTORE : SC_MAXIMIZE, 0);
            result = 0;
            return true;
        }
        default:
            return false;
    }
}

// Thin glyphs on a 10 unit square, like the system caption buttons.
void glyph(G::Graphics &g, int code, bool zoomed, float cx, float cy, COLORREF color) {
    const float unit = app.dpi / 96.f;
    const float line = std::max(1.f, std::floor(unit + .25f));
    const float half = std::floor(5 * unit + .5f);
    const float x = std::floor(cx), y = std::floor(cy);
    const RECT square = {(LONG)(x - half), (LONG)(y - half), (LONG)(x + half), (LONG)(y + half)};
    if (code == HTMINBUTTON) {
        G::SolidBrush brush(gdip(color));
        g.FillRectangle(&brush, x - half, y, 2 * half, line);
    } else if (code == HTMAXBUTTON && !zoomed) {
        box(g, square, 1.5f * unit, CLR_INVALID, color, line);
    } else if (code == HTMAXBUTTON) {
        const LONG shift = (LONG)std::floor(2 * unit + .5f);
        box(g, {square.left, square.top + shift, square.right - shift, square.bottom}, 1.5f * unit, CLR_INVALID, color, line);
        G::Pen pen(gdip(color), line);
        const float inset = line / 2;
        G::PointF back[] = {{(float)(square.left + shift) + inset, (float)(square.top + shift)},
                            {(float)(square.left + shift) + inset, square.top + inset},
                            {square.right - inset, square.top + inset},
                            {square.right - inset, (float)(square.bottom - shift) - inset},
                            {(float)(square.right - shift), (float)(square.bottom - shift) - inset}};
        g.DrawLines(&pen, back, 5);
    } else {
        G::Pen pen(gdip(color), 1.1f * unit);
        g.DrawLine(&pen, x - half, y - half, x + half, y + half);
        g.DrawLine(&pen, x + half, y - half, x - half, y + half);
    }
}

void paint_buttons(G::Graphics &g, HWND hwnd, const Caption &state, const Chrome &c, bool active) {
    const auto &p = colors();
    const bool zoomed = IsZoomed(hwnd);
    for (int code : {HTMINBUTTON, HTMAXBUTTON, HTCLOSE}) {
        const RECT &r = code == HTMINBUTTON ? c.minimize : code == HTMAXBUTTON ? c.maximize : c.close;
        if (IsRectEmpty(&r)) continue;
        const bool hot = state.hot == code, down = hot && state.down == code;
        COLORREF ink = active ? p.text : p.muted;
        if (code == HTCLOSE && hot) {
            fill(g, r, down ? RGB(178, 42, 26) : RGB(196, 43, 28));
            ink = RGB(255, 255, 255);
        } else if (hot) {
            fill(g, r, down ? p.pressed : p.hover);
        }
        glyph(g, code, zoomed, (r.left + r.right) / 2.f, (r.top + r.bottom) / 2.f, ink);
    }
}

// Windows 10 loses its top border with the title bar; draw one.
void paint_top_edge(G::Graphics &g, HWND hwnd, int width) {
    if (!IsZoomed(hwnd)) fill(g, {0, 0, width, 1}, colors().frame);
}

// Dark mode and, on Windows 11, the border color. Earlier builds ignore them.
void theme(HWND hwnd) {
    HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dwm) return;
    using Fn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    auto set = reinterpret_cast<Fn>(reinterpret_cast<void *>(GetProcAddress(dwm, "DwmSetWindowAttribute")));
    if (set) {
        BOOL on = app.dark_mode_on;
        if (FAILED(set(hwnd, 20, &on, sizeof(on)))) set(hwnd, 19, &on, sizeof(on));
        set(hwnd, 34, &colors().frame, sizeof(COLORREF));
        set(hwnd, 35, &colors().bg, sizeof(COLORREF));
    }
    FreeLibrary(dwm);
}

void recalculate(HWND hwnd) {
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

/* ---- Dialogs: a title header with a close button, and no resizing. ------- */

constexpr int dialog_header = 56;

Chrome dialog_chrome(HWND hwnd) {
    RECT client;
    GetClientRect(hwnd, &client);
    Chrome c;
    c.height = S(dialog_header);
    c.close = {client.right - S(kCaptionButton), 0, client.right, S(48)};
    return c;
}

// Returns true once handled; the dialog procedure then returns result.
bool dialog_message(HWND hwnd, Caption &state, bool &active, UINT msg, WPARAM wp, LPARAM lp, INT_PTR &result) {
    LRESULT value = 0;
    switch (msg) {
        case WM_NCCALCSIZE:
            value = nccalcsize(hwnd, wp, lp);
            break;
        case WM_NCHITTEST:
            value = hit_test(hwnd, lp, dialog_chrome(hwnd));
            break;
        case WM_NCACTIVATE: {
            active = wp != FALSE;
            value = DefWindowProcW(hwnd, WM_NCACTIVATE, wp, -1);
            const Chrome c = dialog_chrome(hwnd);
            redraw_buttons(hwnd, c);
            break;
        }
        default:
            if (!button_message(hwnd, state, dialog_chrome(hwnd), msg, wp, value)) return false;
    }
    SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, value);
    result = TRUE;
    return true;
}

// Size a dialog to a logical client area and center it over its owner.
void place_dialog(HWND hwnd, int width, int height, HWND owner) {
    theme(hwnd);
    // The resizing frame is only there for its shadow: offer no way to size it.
    RemoveMenu(GetSystemMenu(hwnd, FALSE), SC_SIZE, MF_BYCOMMAND);
    recalculate(hwnd);
    RECT window{}, client{}, over{};
    GetWindowRect(hwnd, &window);
    GetClientRect(hwnd, &client);
    GetWindowRect(owner, &over);
    const int w = width + window.right - window.left - client.right;
    const int h = height + window.bottom - window.top - client.bottom;
    SetWindowPos(hwnd, nullptr, (over.left + over.right - w) / 2, (over.top + over.bottom - h) / 2, w, h,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

// Header and footer of a dialog; the caller paints its content in between.
void paint_dialog(G::Graphics &g, HWND hwnd, const Caption &state, bool active, int footer_top) {
    const auto &p = colors();
    RECT client;
    GetClientRect(hwnd, &client);
    if (footer_top) {
        fill(g, {0, footer_top, client.right, client.bottom}, p.sub);
        fill(g, {0, footer_top, client.right, footer_top + std::max(1, S(1))}, p.line);
    }
    paint_top_edge(g, hwnd, client.right);
    paint_buttons(g, hwnd, state, dialog_chrome(hwnd), active);
}

} // namespace frame
