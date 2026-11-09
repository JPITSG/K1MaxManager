// SPDX-License-Identifier: GPL-2.0-or-later
// K1 Max Firmware Updater: one window, bundled keyboard and radio images.
// Device work runs on a worker thread; this file owns the UI and the state.
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shlobj.h>
#include <uxtheme.h>
#include <gdiplus.h>
#include <cstdarg>
#include <cstdio>
#include <string>
#include "bundle.h"
#include "device.h"
#include "k1core.h"
#include "resource.h"

namespace G = Gdiplus;

namespace {

enum : UINT { WM_APP_LOG = WM_APP + 1, WM_APP_PROGRESS, WM_APP_PROBE, WM_APP_DONE };
enum { ID_FLASH_KB = 100, ID_FLASH_RADIO, ID_KEEP, ID_HELP, ID_RESCAN, ID_LOG };
enum { TIMER_SCAN = 1 };
enum Job { JOB_NONE, JOB_PROBE, JOB_KEYBOARD, JOB_RADIO };
enum Stage { STAGE_ERASE, STAGE_WRITE, STAGE_VERIFY, STAGE_TRANSFER };

namespace palette {
constexpr COLORREF bg = RGB(13, 15, 19), card = RGB(22, 26, 33), border = RGB(38, 44, 56), inset = RGB(29, 34, 43);
constexpr COLORREF text = RGB(233, 237, 244), text2 = RGB(154, 162, 180), muted = RGB(100, 108, 126);
constexpr COLORREF accent = RGB(77, 141, 255), accent_hot = RGB(108, 162, 255), accent_down = RGB(58, 116, 224);
constexpr COLORREF green = RGB(52, 211, 153), amber = RGB(251, 191, 36), red = RGB(248, 113, 113), blue = RGB(96, 165, 250);
} // namespace palette

COLORREF mix(COLORREF a, COLORREF b, float t) {
    auto c = [t](int x, int y) { return (BYTE)(x + (y - x) * t + 0.5f); };
    return RGB(c(GetRValue(a), GetRValue(b)), c(GetGValue(a), GetGValue(b)), c(GetBValue(a), GetBValue(b)));
}

std::wstring widen(const std::string &s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow_utf8(const std::wstring &w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring format(const wchar_t *fmt, ...) {
    wchar_t buffer[512];
    va_list args;
    va_start(args, fmt);
    vswprintf(buffer, 512, fmt, args);
    va_end(args);
    return buffer;
}

std::wstring grouped(unsigned long long value) {
    std::wstring digits = std::to_wstring(value), out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out += L',';
        out += digits[i];
    }
    return out;
}

/* ---- Bundled images -------------------------------------------------------- */

struct Bundle {
    const uint8_t *keyboard = nullptr, *radio = nullptr;
    size_t keyboard_size = 0, keyboard_body = 0, radio_size = 0;
    bool ok = false;
    std::wstring problem;
};

bool resource(int id, const uint8_t **data, size_t *size) {
    HRSRC found = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10)); // RT_RCDATA
    HGLOBAL loaded = found ? LoadResource(nullptr, found) : nullptr;
    if (!loaded) return false;
    *data = static_cast<const uint8_t *>(LockResource(loaded));
    *size = SizeofResource(nullptr, found);
    return *data != nullptr;
}

bool digest_is(const uint8_t *data, size_t size, const char *expect) {
    uint8_t digest[32];
    char hex[65];
    k1_sha256(data, size, digest);
    k1_hex(digest, 32, hex);
    return !strcmp(hex, expect);
}

Bundle load_bundle() {
    Bundle b;
    const char *problem = nullptr;
    if (!resource(IDR_KEYBOARD_IMAGE, &b.keyboard, &b.keyboard_size) || !resource(IDR_RADIO_IMAGE, &b.radio, &b.radio_size))
        problem = "Bundled firmware images are missing";
    else if (b.keyboard_size != K1_BUNDLE_KB_SIZE || !digest_is(b.keyboard, b.keyboard_size, K1_BUNDLE_KB_SHA256))
        problem = "Bundled keyboard image is damaged";
    else if (b.radio_size != K1_BUNDLE_RADIO_SIZE || !digest_is(b.radio, b.radio_size, K1_BUNDLE_RADIO_SHA256))
        problem = "Bundled radio image is damaged";
    else if ((problem = k1_keyboard_image_check(b.keyboard, b.keyboard_size, &b.keyboard_body))) {
    } else
        problem = k1_radio_image_check(b.radio, b.radio_size, K1_BUNDLE_RADIO_VERSION);
    b.ok = problem == nullptr;
    if (problem) b.problem = widen(problem);
    return b;
}

/* ---- Session log ------------------------------------------------------------- */

class Logger {
public:
    Logger() { InitializeCriticalSection(&lock_); }
    void open(HWND window) {
        window_ = window;
        wchar_t base[MAX_PATH];
        if (SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, base) != S_OK) return;
        std::wstring dir = std::wstring(base) + L"\\K1MaxUpdater";
        CreateDirectoryW(dir.c_str(), nullptr);
        dir += L"\\logs";
        CreateDirectoryW(dir.c_str(), nullptr);
        SYSTEMTIME t;
        GetLocalTime(&t);
        path = dir + format(L"\\session-%04u%02u%02u-%02u%02u%02u.log", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        file_ = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file_ == INVALID_HANDLE_VALUE) path.clear();
    }
    /* Any thread. Trace lines go to the file only. */
    void write(int level, const std::string &message) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        char stamp[16];
        snprintf(stamp, sizeof(stamp), "%02u:%02u:%02u", t.wHour, t.wMinute, t.wSecond);
        std::string line = std::string(stamp) + "  " + message;
        EnterCriticalSection(&lock_);
        if (file_ != INVALID_HANDLE_VALUE) {
            std::string out = line + "\r\n";
            DWORD written;
            WriteFile(file_, out.data(), (DWORD)out.size(), &written, nullptr);
        }
        LeaveCriticalSection(&lock_);
        if (level <= K1_LOG_DETAIL && window_) {
            auto *text = new std::wstring(widen(line));
            if (!PostMessageW(window_, WM_APP_LOG, (WPARAM)level, (LPARAM)text)) delete text;
        }
    }
    std::wstring path;

private:
    CRITICAL_SECTION lock_;
    HANDLE file_ = INVALID_HANDLE_VALUE;
    HWND window_ = nullptr;
};

Logger logger;

/* ---- Application state ------------------------------------------------------- */

enum class Radio { Unknown, Reading, Known, Failed };

struct App {
    HWND window = nullptr, log = nullptr, flash_kb = nullptr, flash_radio = nullptr, keep = nullptr, help = nullptr, rescan = nullptr;
    UINT dpi = 96;
    HFONT title = nullptr, subtitle = nullptr, label = nullptr, big = nullptr, mid = nullptr, body = nullptr, small = nullptr,
          button = nullptr, mono = nullptr;
    HBRUSH card_brush = nullptr;
    HICON header_icon = nullptr;
    Bundle bundle;
    KeyboardScan kb;
    DfuScan dfu;
    bool probed = false, probe_ok = false;
    std::wstring probed_path;
    k1_probe probe = {};
    std::string probe_error;
    Radio radio = Radio::Unknown;
    std::string radio_version, radio_error;
    bool radio_reread = false;
    std::string last_keyboard_version;
    Job job = JOB_NONE;
    std::wstring status = L"Ready";
    COLORREF status_color = palette::text2;
    int permille = -1;
    bool keep_settings = true;
    ULONGLONG last_probe = 0;
    bool preview = false;
};

App app;

int S(int value) { return MulDiv(value, (int)app.dpi, 96); }

bool busy() { return app.job != JOB_NONE; }
bool flashing() { return app.job == JOB_KEYBOARD || app.job == JOB_RADIO; }

std::string keyboard_version() {
    k1_version v;
    char text[12];
    if (app.kb.count != 1 || !k1_version_from_bcd(app.kb.bcd, &v)) return std::string();
    k1_version_format(v, text);
    return text;
}

int compare_versions(const std::string &installed, const char *bundled) {
    k1_version a, b;
    if (!k1_version_parse(installed.c_str(), &a) || !k1_version_parse(bundled, &b)) return -2;
    return k1_version_compare(a, b);
}

const wchar_t *transport_name(int transport) {
    switch (transport) {
        case K1_TRANSPORT_USB: return L"Cable (USB)";
        case K1_TRANSPORT_BT: return L"Bluetooth";
        case K1_TRANSPORT_P24G: return L"2.4 GHz";
        default: return L"Unknown";
    }
}

bool keyboard_flash_ready() { return !busy() && app.bundle.ok && app.dfu.count == 1 && app.dfu.driver_ok; }

bool radio_flash_ready() {
    return !busy() && app.bundle.ok && app.kb.count == 1 && app.dfu.count == 0 && app.probed && app.probe_ok &&
           app.probe.bridge && app.probe.transport == K1_TRANSPORT_BT && app.probe.usb_power && app.probe.diag_protocol == 2;
}

/* ---- Card content ------------------------------------------------------------ */

struct Card {
    const wchar_t *title, *subtitle;
    std::wstring pill;
    COLORREF pill_color = palette::muted;
    std::wstring installed = L"—", caption = L"installed", bundled;
    std::wstring keys[3], values[3];
    std::wstring hint;
};

std::wstring image_summary(size_t size, const char *sha) {
    return grouped(size) + L" B · " + widen(std::string(sha, 8));
}

Card keyboard_card() {
    Card c;
    c.title = L"KEYBOARD";
    c.subtitle = L"STM32F401 · USB DFU";
    c.bundled = widen(K1_BUNDLE_KB_VERSION);
    c.keys[0] = L"Mode";
    c.keys[1] = L"Image";
    c.keys[2] = L"Firmware";
    c.values[1] = image_summary(K1_BUNDLE_KB_SIZE, K1_BUNDLE_KB_SHA256);
    std::string version = keyboard_version();
    if (app.dfu.count > 1 || app.kb.count > 1) {
        c.pill = L"Multiple";
        c.pill_color = palette::amber;
        c.values[0] = L"—";
        c.values[2] = L"—";
        c.hint = L"More than one device detected. Connect a single K1 Max and disconnect other STM32 bootloaders.";
    } else if (app.dfu.count == 1) {
        c.installed = app.last_keyboard_version.empty() ? L"—" : widen(app.last_keyboard_version);
        c.caption = app.last_keyboard_version.empty() ? L"bootloader" : L"before DFU";
        c.values[0] = L"Bootloader (0483:DF11)";
        c.keys[2] = L"Driver";
        if (app.dfu.driver_ok) {
            c.pill = L"DFU ready";
            c.pill_color = palette::blue;
            c.values[2] = L"WinUSB";
            c.hint = app.keep_settings ? L"Bootloader detected. Flash writes and verifies the image, keeps VIA keymap and lighting, then restarts the keyboard."
                                       : L"Bootloader detected. Flash writes and verifies the image, resets all settings, then restarts the keyboard.";
        } else {
            c.pill = L"Driver needed";
            c.pill_color = palette::amber;
            c.values[2] = app.dfu.service.empty() ? L"None" : app.dfu.service;
            c.hint = L"Bind WinUSB: Device Manager › STM32 BOOTLOADER › Update driver › Browse › Let me pick › "
                     L"Universal Serial Bus devices › WinUsb Device. Details in Help.";
        }
    } else if (app.kb.count == 1) {
        c.installed = widen(version.empty() ? std::string("?") : version);
        int cmp = compare_versions(version, K1_BUNDLE_KB_VERSION);
        c.pill = cmp == 0 ? L"Current" : L"Update";
        c.pill_color = cmp == 0 ? palette::green : palette::amber;
        c.values[0] = app.probed && app.probe_ok ? transport_name(app.probe.transport) : L"USB";
        c.values[2] = !app.probed ? L"Checking…" : app.probe.diag_protocol == 2 ? L"Custom · maintenance v2"
                                                    : app.probe_ok ? L"Stock or early build" : L"No bridge reply";
        c.hint = L"To flash: unplug USB, remove the Space keycap, hold the reset button beneath it, plug in USB, release. "
                 L"Alt: hold Esc while plugging in (resets settings).";
    } else {
        c.pill = L"Not found";
        c.values[0] = L"—";
        c.values[2] = L"—";
        c.hint = L"Connect the keyboard by USB cable. To flash, plug it in while holding the reset button under the Space keycap.";
    }
    return c;
}

Card radio_card() {
    Card c;
    c.title = L"RADIO";
    c.subtitle = L"LKBT51 · via keyboard USB bridge";
    c.bundled = widen(K1_BUNDLE_RADIO_VERSION);
    c.keys[0] = L"Mode";
    c.keys[1] = L"Image";
    c.keys[2] = L"Bridge";
    c.values[1] = image_summary(K1_BUNDLE_RADIO_SIZE, K1_BUNDLE_RADIO_SHA256);
    if (!app.radio_version.empty()) c.installed = widen(app.radio_version);
    c.caption = app.radio == Radio::Known ? L"installed" : app.radio_version.empty() ? L"installed" : L"last read";
    if (app.kb.count != 1 || app.dfu.count) {
        c.pill = L"Not found";
        c.values[0] = L"—";
        c.values[2] = L"—";
        c.hint = L"Needs the keyboard running its firmware on USB. Set the mode switch to BT to read and flash the radio.";
        return c;
    }
    if (!app.probed) {
        c.pill = L"Checking";
        c.pill_color = palette::blue;
        c.values[0] = c.values[2] = L"…";
        c.hint = L"Querying the keyboard bridge.";
        return c;
    }
    c.values[0] = app.probe_ok ? transport_name(app.probe.transport) : L"—";
    c.values[2] = !app.probe_ok ? L"No reply" : app.probe.diag_protocol == 2 ? L"Maintenance v2"
                : app.probe.bridge ? L"No maintenance mode" : L"No reply";
    if (!app.probe_ok || !app.probe.bridge) {
        c.pill = L"No bridge";
        c.pill_color = palette::red;
        c.hint = L"The keyboard did not answer the raw HID bridge. Close VIA or other configurators, then Rescan.";
    } else if (app.probe.transport != K1_TRANSPORT_BT) {
        c.pill = L"Switch to BT";
        c.pill_color = palette::amber;
        c.hint = L"Set the mode switch to BT and keep the USB cable connected. The radio is read and flashed in BT mode only.";
    } else if (app.radio == Radio::Reading || app.radio == Radio::Unknown) {
        c.pill = L"Reading";
        c.pill_color = palette::blue;
        c.hint = L"Querying the radio through the keyboard.";
    } else if (app.radio == Radio::Failed) {
        c.pill = L"No reply";
        c.pill_color = palette::red;
        c.hint = L"The radio did not answer. Press Rescan. If it persists, unplug and reconnect the keyboard.";
    } else {
        int cmp = compare_versions(app.radio_version, K1_BUNDLE_RADIO_VERSION);
        c.pill = cmp == 0 ? L"Current" : cmp > 0 ? L"Newer" : L"Update";
        c.pill_color = cmp == 0 ? palette::green : cmp > 0 ? palette::blue : palette::amber;
        c.hint = app.probe.diag_protocol != 2 ? L"Flash the keyboard first: radio updates need the keyboard's maintenance mode (protocol 2)."
                                              : L"BT mode, USB connected. Takes about 2 min; do not type or unplug. Flash the keyboard first if it shows Update.";
    }
    return c;
}

/* ---- Fonts and drawing helpers --------------------------------------------- */

HFONT make_font(int px, int weight, const wchar_t *face) {
    return CreateFontW(-S(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}

void create_fonts() {
    for (HFONT *f : {&app.title, &app.subtitle, &app.label, &app.big, &app.mid, &app.body, &app.small, &app.button, &app.mono})
        if (*f) DeleteObject(*f);
    app.title = make_font(22, FW_SEMIBOLD, L"Segoe UI");
    app.subtitle = make_font(13, FW_NORMAL, L"Segoe UI");
    app.label = make_font(12, FW_BOLD, L"Segoe UI");
    app.big = make_font(36, FW_SEMIBOLD, L"Segoe UI");
    app.mid = make_font(18, FW_SEMIBOLD, L"Segoe UI");
    app.body = make_font(13, FW_NORMAL, L"Segoe UI");
    app.small = make_font(12, FW_NORMAL, L"Segoe UI");
    app.button = make_font(13, FW_SEMIBOLD, L"Segoe UI");
    app.mono = make_font(12, FW_NORMAL, L"Consolas");
    if (app.header_icon) DestroyIcon(app.header_icon);
    app.header_icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, S(44), S(44), 0);
}

G::Color gdip(COLORREF c, BYTE alpha = 255) { return G::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c)); }

void round_rect(G::Graphics &g, RECT r, int radius, COLORREF fill, COLORREF border = CLR_INVALID) {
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
    G::SolidBrush brush(gdip(fill));
    g.FillPath(&brush, &path);
    if (border != CLR_INVALID) {
        G::Pen pen(gdip(border), 1.0f);
        g.DrawPath(&pen, &path);
    }
}

void text(HDC dc, HFONT font, COLORREF color, const std::wstring &s, RECT r, UINT flags) {
    SelectObject(dc, font);
    SetTextColor(dc, color);
    DrawTextW(dc, s.c_str(), (int)s.size(), &r, flags | DT_NOPREFIX);
}

int text_width(HDC dc, HFONT font, const std::wstring &s) {
    SelectObject(dc, font);
    SIZE size = {};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &size);
    return size.cx;
}

/* ---- Layout (logical pixels at 96 DPI, scaled by S) -------------------------- */

constexpr int kWidth = 840, kHeight = 690, kMargin = 24, kGap = 20, kCardTop = 100, kCardHeight = 338;
constexpr int kStatusTop = 456, kLogTop = 508;

RECT card_rect(int index) {
    int width = (kWidth - 2 * kMargin - kGap) / 2;
    int left = kMargin + index * (width + kGap);
    return {S(left), S(kCardTop), S(left + width), S(kCardTop + kCardHeight)};
}

RECT pill_rect(HDC dc, const RECT &card, const std::wstring &label) {
    int w = text_width(dc, app.label, label) + S(32);
    return {card.right - S(20) - w, card.top + S(18), card.right - S(20), card.top + S(18) + S(24)};
}

void paint_card(G::Graphics *g, HDC dc, const RECT &r, const Card &c) {
    RECT hint = {r.left + S(16), r.top + S(214), r.right - S(16), r.top + S(214) + S(62)};
    if (g) {
        round_rect(*g, r, S(14), palette::card, palette::border);
        RECT pill = pill_rect(dc, r, c.pill);
        round_rect(*g, pill, S(12), mix(palette::card, c.pill_color, 0.16f), mix(palette::card, c.pill_color, 0.38f));
        G::SolidBrush dot(gdip(c.pill_color));
        g->FillEllipse(&dot, (float)pill.left + S(11), (float)(pill.top + pill.bottom) / 2 - S(3), (float)S(6), (float)S(6));
        round_rect(*g, hint, S(10), palette::inset);
        G::Pen divider(gdip(palette::border), 1.0f);
        float y = (float)(r.top + S(126));
        g->DrawLine(&divider, (float)r.left + S(20), y, (float)r.right - S(20), y);
        return;
    }
    int x = r.left + S(20), half = (r.left + r.right) / 2 + S(10);
    text(dc, app.label, palette::text, c.title, {x, r.top + S(16), r.right, r.top + S(32)}, DT_LEFT | DT_SINGLELINE);
    text(dc, app.small, palette::muted, c.subtitle, {x, r.top + S(34), r.right - S(120), r.top + S(50)}, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    RECT pill = pill_rect(dc, r, c.pill);
    pill.left += S(22);
    pill.right -= S(10);
    text(dc, app.label, c.pill_color, c.pill, pill, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    text(dc, app.big, palette::text, c.installed, {x - S(2), r.top + S(56), half - S(10), r.top + S(100)}, DT_LEFT | DT_SINGLELINE);
    text(dc, app.small, palette::muted, c.caption, {x, r.top + S(100), half, r.top + S(116)}, DT_LEFT | DT_SINGLELINE);
    text(dc, app.small, palette::muted, L"bundled", {half, r.top + S(70), r.right - S(20), r.top + S(86)}, DT_LEFT | DT_SINGLELINE);
    text(dc, app.mid, palette::text2, c.bundled, {half, r.top + S(86), r.right - S(20), r.top + S(112)}, DT_LEFT | DT_SINGLELINE);
    for (int i = 0; i < 3; ++i) {
        int y = r.top + S(138) + i * S(24);
        text(dc, app.small, palette::muted, c.keys[i], {x, y, x + S(80), y + S(20)}, DT_LEFT | DT_SINGLELINE);
        text(dc, app.body, palette::text2, c.values[i], {x + S(80), y - S(1), r.right - S(20), y + S(20)},
             DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    RECT inner = {hint.left + S(12), hint.top + S(9), hint.right - S(12), hint.bottom - S(6)};
    text(dc, app.small, palette::text2, c.hint, inner, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);
}

void paint(HDC target, const RECT &client) {
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, client.right, client.bottom);
    HGDIOBJ old_bitmap = SelectObject(dc, bitmap);
    SetBkMode(dc, TRANSPARENT);
    HBRUSH bg = CreateSolidBrush(palette::bg);
    FillRect(dc, &client, bg);
    DeleteObject(bg);

    Card cards[2] = {keyboard_card(), radio_card()};
    RECT log_card = {S(kMargin), S(kLogTop), S(kWidth - kMargin), client.bottom - S(kMargin)};
    RECT bar = {S(kMargin), S(kStatusTop + 30), S(kWidth - kMargin), S(kStatusTop + 36)};
    {
        G::Graphics g(dc);
        g.SetSmoothingMode(G::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(G::PixelOffsetModeHalf);
        G::LinearGradientBrush glow(G::Point(0, 0), G::Point(0, S(96)), gdip(RGB(24, 34, 58), 255), gdip(palette::bg, 255));
        g.FillRectangle(&glow, 0, 0, client.right, S(96));
        for (int i = 0; i < 2; ++i) paint_card(&g, dc, card_rect(i), cards[i]);
        round_rect(g, bar, S(3), palette::inset);
        if (app.permille >= 0) {
            RECT fill = bar;
            fill.right = bar.left + (int)((long long)(bar.right - bar.left) * app.permille / 1000);
            if (fill.right - fill.left >= S(6)) {
                COLORREF color = app.status_color == palette::red ? palette::red : app.permille >= 1000 ? palette::green : palette::accent;
                round_rect(g, fill, S(3), color);
            }
        }
        round_rect(g, log_card, S(14), palette::card, palette::border);
    }
    if (app.header_icon) DrawIconEx(dc, S(kMargin), S(26), app.header_icon, S(44), S(44), 0, nullptr, DI_NORMAL);
    text(dc, app.title, palette::text, L"K1 Max Firmware Updater", {S(82), S(24), S(kWidth - 220), S(54)}, DT_LEFT | DT_SINGLELINE);
    std::wstring subtitle = L"Bundled: keyboard " + widen(K1_BUNDLE_KB_VERSION) + L" · radio " + widen(K1_BUNDLE_RADIO_VERSION) +
                            L" · USB";
    if (!app.bundle.ok) subtitle = app.bundle.problem;
    text(dc, app.subtitle, app.bundle.ok ? palette::text2 : palette::red, subtitle, {S(82), S(54), S(kWidth - 220), S(74)},
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    for (int i = 0; i < 2; ++i) paint_card(nullptr, dc, card_rect(i), cards[i]);
    text(dc, app.body, app.status_color, app.status, {S(kMargin), S(kStatusTop), S(kWidth - 120), S(kStatusTop + 22)},
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (app.permille >= 0)
        text(dc, app.body, palette::text2, format(L"%d%%", app.permille / 10), {S(kWidth - 120), S(kStatusTop), S(kWidth - kMargin), S(kStatusTop + 22)},
             DT_RIGHT | DT_SINGLELINE);
    text(dc, app.label, palette::text, L"ACTIVITY", {log_card.left + S(18), log_card.top + S(12), log_card.left + S(200), log_card.top + S(28)},
         DT_LEFT | DT_SINGLELINE);
    if (!logger.path.empty())
        text(dc, app.small, palette::muted, logger.path, {log_card.left + S(200), log_card.top + S(12), log_card.right - S(18), log_card.top + S(28)},
             DT_RIGHT | DT_SINGLELINE | DT_PATH_ELLIPSIS);

    BitBlt(target, 0, 0, client.right, client.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old_bitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

/* ---- Owner-drawn buttons ------------------------------------------------------ */

enum Style { PRIMARY, GHOST, TOGGLE };

LRESULT CALLBACK button_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_MOUSEMOVE && !GetWindowLongPtrW(hwnd, GWLP_USERDATA)) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 1);
        TRACKMOUSEEVENT track = {};
        track.cbSize = sizeof(track);
        track.dwFlags = TME_LEAVE;
        track.hwndTrack = hwnd;
        TrackMouseEvent(&track);
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (msg == WM_MOUSELEAVE) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (msg == WM_ERASEBKGND) {
        return 1;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

HWND make_button(int id, const wchar_t *label) {
    HWND b = CreateWindowExW(0, L"BUTTON", label, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 10, 10, app.window,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SetWindowSubclass(b, button_proc, 1, 0);
    return b;
}

void draw_button(const DRAWITEMSTRUCT *di) {
    RECT r = di->rcItem;
    int w = r.right - r.left, h = r.bottom - r.top;
    HDC dc = CreateCompatibleDC(di->hDC);
    HBITMAP bitmap = CreateCompatibleBitmap(di->hDC, w, h);
    HGDIOBJ old = SelectObject(dc, bitmap);
    SetBkMode(dc, TRANSPARENT);
    Style style = di->CtlID == ID_KEEP ? TOGGLE : (di->CtlID == ID_HELP || di->CtlID == ID_RESCAN) ? GHOST : PRIMARY;
    COLORREF surface = style == GHOST ? palette::bg : palette::card;
    RECT box = {0, 0, w, h};
    HBRUSH brush = CreateSolidBrush(surface);
    FillRect(dc, &box, brush);
    DeleteObject(brush);
    bool disabled = di->itemState & ODS_DISABLED, pressed = di->itemState & ODS_SELECTED;
    bool hot = GetWindowLongPtrW(di->hwndItem, GWLP_USERDATA) != 0, focus = (di->itemState & ODS_FOCUS) && !(di->itemState & ODS_NOFOCUSRECT);
    wchar_t label[64] = {};
    GetWindowTextW(di->hwndItem, label, 64);
    COLORREF ink = palette::text;
    {
        G::Graphics g(dc);
        g.SetSmoothingMode(G::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(G::PixelOffsetModeHalf);
        RECT inner = {1, 1, w - 1, h - 1};
        if (style == PRIMARY) {
            COLORREF fill = disabled ? palette::inset : pressed ? palette::accent_down : hot ? palette::accent_hot : palette::accent;
            round_rect(g, inner, S(9), fill, disabled ? palette::border : CLR_INVALID);
            ink = disabled ? palette::muted : RGB(255, 255, 255);
        } else if (style == GHOST) {
            round_rect(g, inner, S(9), hot || pressed ? palette::inset : palette::bg, palette::border);
            ink = disabled ? palette::muted : palette::text2;
        } else {
            bool on = app.keep_settings;
            int th = S(20), tw = S(36), ty = (h - th) / 2;
            RECT track = {1, ty, 1 + tw, ty + th};
            round_rect(g, track, th / 2, disabled ? palette::inset : on ? palette::accent : palette::inset, on && !disabled ? CLR_INVALID : palette::border);
            float knob = (float)(th - S(6));
            float kx = on ? (float)(track.right - S(3)) - knob : (float)(track.left + S(3));
            G::SolidBrush white(gdip(disabled ? palette::muted : RGB(245, 247, 250)));
            g.FillEllipse(&white, kx, (float)(ty + S(3)), knob, knob);
            ink = disabled ? palette::muted : hot ? palette::text : palette::text2;
        }
        if (focus && style != TOGGLE) {
            G::Pen ring(gdip(palette::accent_hot, 160), 1.0f);
            g.DrawRectangle(&ring, 2.5f, 2.5f, (float)w - 5.0f, (float)h - 5.0f);
        }
    }
    RECT tr = box;
    if (style == TOGGLE) {
        tr.left = S(46);
        text(dc, app.body, ink, label, tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    } else {
        text(dc, app.button, ink, label, tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    BitBlt(di->hDC, r.left, r.top, w, h, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

void layout_children() {
    RECT kb = card_rect(0), radio = card_rect(1);
    int bh = S(38), bw = S(168), y = kb.bottom - S(20) - bh;
    MoveWindow(app.flash_kb, kb.right - S(20) - bw, y, bw, bh, TRUE);
    MoveWindow(app.keep, kb.left + S(20), y, S(170), bh, TRUE);
    MoveWindow(app.flash_radio, radio.right - S(20) - bw, y, bw, bh, TRUE);
    MoveWindow(app.help, S(kWidth - kMargin - 84), S(32), S(84), S(32), TRUE);
    MoveWindow(app.rescan, S(kWidth - kMargin - 84 - 10 - 92), S(32), S(92), S(32), TRUE);
    RECT client;
    GetClientRect(app.window, &client);
    MoveWindow(app.log, S(kMargin + 18), S(kLogTop + 36), S(kWidth - 2 * kMargin - 36), client.bottom - S(kMargin) - S(kLogTop + 36) - S(12), TRUE);
    for (HWND w : {app.flash_kb, app.keep, app.flash_radio, app.help, app.rescan, app.log})
        SendMessageW(w, WM_SETFONT, (WPARAM)(w == app.log ? app.mono : app.button), TRUE);
}

void refresh() {
    EnableWindow(app.flash_kb, keyboard_flash_ready());
    EnableWindow(app.flash_radio, radio_flash_ready());
    EnableWindow(app.keep, !busy() || app.job == JOB_PROBE);
    EnableWindow(app.rescan, !flashing());
    InvalidateRect(app.window, nullptr, FALSE);
    for (HWND w : {app.flash_kb, app.flash_radio, app.keep, app.rescan}) InvalidateRect(w, nullptr, FALSE);
}

void append_log(const std::wstring &line) {
    int length = GetWindowTextLengthW(app.log);
    if (length > 60000) {
        SendMessageW(app.log, EM_SETSEL, 0, 20000);
        SendMessageW(app.log, EM_REPLACESEL, FALSE, (LPARAM)L"");
        length = GetWindowTextLengthW(app.log);
    }
    SendMessageW(app.log, EM_SETSEL, length, length);
    std::wstring out = (length ? L"\r\n" : L"") + line;
    SendMessageW(app.log, EM_REPLACESEL, FALSE, (LPARAM)out.c_str());
}

void set_status(const std::wstring &status, COLORREF color, int permille) {
    app.status = status;
    app.status_color = color;
    app.permille = permille;
    RECT strip = {0, S(kStatusTop - 4), S(kWidth), S(kStatusTop + 40)};
    InvalidateRect(app.window, &strip, FALSE);
}

/* ---- Worker jobs --------------------------------------------------------------- */

struct Worker {
    Job job;
    HWND window;
    std::wstring path;
    bool read_radio = false, keep_settings = true;
    HidPort hid;
    DfuPort dfu;
};

struct ProbeResult {
    std::wstring path;
    bool opened = false;
    int status = K1_EFAIL;
    k1_probe probe = {};
    std::string error;
};

struct DoneResult {
    Job job;
    bool ok;
    std::string message;
};

void worker_log(void *, int level, const char *message) { logger.write(level, message); }
void worker_sleep(void *, unsigned ms) { Sleep(ms); }
uint64_t worker_now(void *) { return GetTickCount64(); }
int worker_write(void *ctx, const uint8_t *report, unsigned length) { return static_cast<Worker *>(ctx)->hid.write(report, length); }
int worker_read(void *ctx, uint8_t *report, unsigned capacity, int timeout) {
    return static_cast<Worker *>(ctx)->hid.read(report, capacity, timeout);
}
void post_progress(Worker *w, int stage, uint32_t done, uint32_t total) {
    PostMessageW(w->window, WM_APP_PROGRESS, (WPARAM)stage, (LPARAM)(((uint64_t)done << 32) | total));
}
void worker_radio_progress(void *ctx, uint32_t done, uint32_t total) { post_progress(static_cast<Worker *>(ctx), STAGE_TRANSFER, done, total); }
void worker_dfu_progress(void *ctx, int stage, uint32_t done, uint32_t total) { post_progress(static_cast<Worker *>(ctx), stage, done, total); }
int worker_control(void *ctx, uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint8_t *data, uint16_t length) {
    return static_cast<Worker *>(ctx)->dfu.control(type, request, value, index, data, length);
}

DWORD WINAPI worker_main(void *param) {
    Worker *w = static_cast<Worker *>(param);
    k1_hid_io hid_io = {w, worker_write, worker_read, worker_sleep, worker_now, worker_log, worker_radio_progress};
    if (w->job == JOB_PROBE) {
        auto *result = new ProbeResult();
        result->path = w->path;
        std::string error;
        if (w->hid.open(w->path, error)) {
            result->opened = true;
            k1_bridge bridge;
            k1_bridge_init(&bridge, &hid_io);
            result->status = k1_bridge_probe(&bridge, w->read_radio, &result->probe);
            result->error = bridge.error;
        } else {
            result->error = error;
        }
        w->hid.close();
        if (!PostMessageW(w->window, WM_APP_PROBE, 0, (LPARAM)result)) delete result;
    } else {
        auto *result = new DoneResult{w->job, false, std::string()};
        std::string error;
        if (w->job == JOB_KEYBOARD) {
            k1_dfu_target target = {};
            std::string layout;
            if (!w->dfu.open(error) || !w->dfu.read_target(target, layout, error)) {
                result->message = error;
            } else {
                logger.write(K1_LOG_DETAIL, "Bootloader layout " + layout);
                k1_dfu_io io = {w, worker_control, worker_sleep, worker_log, worker_dfu_progress};
                char message[200] = "";
                result->ok = k1_dfuse_flash(&io, &target, app.bundle.keyboard, app.bundle.keyboard_body, w->keep_settings, message,
                                            sizeof(message)) == K1_OK;
                result->message = message;
            }
            w->dfu.close();
        } else {
            if (!w->hid.open(w->path, error)) {
                result->message = error;
            } else {
                k1_bridge bridge;
                k1_bridge_init(&bridge, &hid_io);
                result->ok = k1_radio_update(&bridge, app.bundle.radio, app.bundle.radio_size, K1_BUNDLE_RADIO_VERSION) == K1_OK;
                result->message = bridge.error;
            }
            w->hid.close();
        }
        if (!PostMessageW(w->window, WM_APP_DONE, 0, (LPARAM)result)) delete result;
    }
    delete w;
    return 0;
}

void start_job(Job job, bool read_radio = false) {
    auto *w = new Worker();
    w->job = job;
    w->window = app.window;
    w->path = app.kb.raw_path;
    w->read_radio = read_radio;
    w->keep_settings = app.keep_settings;
    app.job = job;
    HANDLE thread = CreateThread(nullptr, 0, worker_main, w, 0, nullptr);
    if (!thread) {
        delete w;
        app.job = JOB_NONE;
        set_status(L"Cannot start a worker thread", palette::red, -1);
        return;
    }
    CloseHandle(thread);
    refresh();
}

/* ---- Device polling ---------------------------------------------------------- */

void scan() {
    if (app.preview || busy()) return;
    KeyboardScan kb;
    DfuScan dfu;
    scan_keyboard(kb);
    scan_dfu(dfu);
    bool changed = kb.count != app.kb.count || kb.raw_path != app.kb.raw_path || kb.bcd != app.kb.bcd || dfu.count != app.dfu.count ||
                   dfu.driver_ok != app.dfu.driver_ok || dfu.service != app.dfu.service;
    if (dfu.count != app.dfu.count && dfu.count == 1) logger.write(K1_LOG_INFO, dfu.driver_ok ? "STM32 bootloader detected (WinUSB)"
                                                                                               : "STM32 bootloader detected; WinUSB driver not bound");
    app.kb = kb;
    app.dfu = dfu;
    if (kb.count == 1) {
        app.last_keyboard_version = keyboard_version();
        bool new_device = kb.raw_path != app.probed_path;
        if (new_device) {
            app.probed = false;
            app.radio = Radio::Unknown;
            logger.write(K1_LOG_INFO, "Keyboard detected, firmware " + app.last_keyboard_version);
        }
        if (new_device || app.radio_reread || GetTickCount64() - app.last_probe > 3000) {
            /* The probe queries the radio only in BT mode; MCU queries are cheap. */
            bool read = app.radio_reread || !app.probed || app.radio == Radio::Unknown || app.radio == Radio::Reading;
            if (read && app.radio == Radio::Unknown) app.radio = Radio::Reading;
            app.radio_reread = false;
            start_job(JOB_PROBE, read);
            return;
        }
    } else if (app.probed || changed) {
        app.probed = false;
        app.probed_path.clear();
        app.radio = Radio::Unknown;
    }
    if (changed) refresh();
}

void on_probe(ProbeResult *r) {
    app.job = JOB_NONE;
    app.last_probe = GetTickCount64();
    app.probed = true;
    app.probed_path = r->path;
    int previous_transport = app.probe_ok ? app.probe.transport : 0;
    app.probe_ok = r->opened && r->status == K1_OK;
    app.probe = r->probe;
    if (app.probe_ok && previous_transport && previous_transport != r->probe.transport && app.radio == Radio::Failed)
        app.radio = Radio::Unknown; /* A mode change retries a radio that did not answer. */
    app.probe_error = r->error;
    if (!app.probe_ok && r->error != app.radio_error) logger.write(K1_LOG_DETAIL, "Keyboard bridge: " + r->error);
    if (r->probe.radio_read) {
        if (r->probe.radio_ok) {
            if (app.radio_version != r->probe.radio_version || app.radio != Radio::Known)
                logger.write(K1_LOG_INFO, std::string("Radio firmware ") + r->probe.radio_version);
            app.radio_version = r->probe.radio_version;
            app.radio = Radio::Known;
        } else {
            app.radio = Radio::Failed;
            logger.write(K1_LOG_INFO, "Radio did not answer: " + r->error);
        }
    } else if (app.radio == Radio::Reading) {
        app.radio = Radio::Unknown;
    }
    app.radio_error = r->error;
    delete r;
    refresh();
}

void on_done(DoneResult *r) {
    app.job = JOB_NONE;
    if (r->ok) {
        if (r->job == JOB_KEYBOARD) {
            set_status(L"Keyboard " + widen(K1_BUNDLE_KB_VERSION) + L" written and verified · keyboard restarting", palette::green, 1000);
            app.last_keyboard_version = K1_BUNDLE_KB_VERSION;
            logger.write(K1_LOG_INFO, std::string("Keyboard firmware ") + K1_BUNDLE_KB_VERSION + " installed");
        } else {
            set_status(L"Radio " + widen(K1_BUNDLE_RADIO_VERSION) + L" installed and running", palette::green, 1000);
            app.radio_version = K1_BUNDLE_RADIO_VERSION;
            app.radio = Radio::Known;
            logger.write(K1_LOG_INFO, std::string("Radio firmware ") + K1_BUNDLE_RADIO_VERSION + " installed");
        }
    } else {
        set_status(L"Failed: " + widen(r->message), palette::red, app.permille < 0 ? 0 : app.permille);
        logger.write(K1_LOG_INFO, "FAILED: " + r->message);
        if (r->job == JOB_RADIO) app.radio = Radio::Unknown;
    }
    app.probed = false;
    app.probed_path.clear();
    delete r;
    refresh();
    scan();
}

void on_progress(int stage, uint32_t done, uint32_t total) {
    if (!total) return;
    static const int base[] = {0, 150, 600, 30}, span[] = {150, 450, 400, 940};
    int permille = base[stage] + (int)((uint64_t)span[stage] * done / total);
    std::wstring status;
    switch (stage) {
        case STAGE_ERASE: status = format(L"Erasing sector %u of %u", done, total); break;
        case STAGE_WRITE: status = format(L"Writing %u / %u KiB", done / 1024, (total + 1023) / 1024); break;
        case STAGE_VERIFY: status = format(L"Verifying %u / %u KiB", done / 1024, (total + 1023) / 1024); break;
        default: status = L"Transferring block " + grouped(done) + L" / " + grouped(total); break;
    }
    set_status(status, palette::text, permille);
}

/* ---- Commands ------------------------------------------------------------------ */

void show_help() {
    MessageBoxW(app.window,
                L"KEYBOARD  (STM32 bootloader, USB DFU)\n"
                L"1. Unplug the USB cable.\n"
                L"2. Remove the Space keycap.\n"
                L"3. Hold the reset button beneath it and plug in USB. Release after 2 s.\n"
                L"    Alternative: hold Esc while plugging in (this resets settings).\n"
                L"4. The card shows \"DFU ready\". Press Flash keyboard.\n"
                L"The keyboard restarts by itself when the image is verified.\n"
                L"If a flash is interrupted, enter DFU again and repeat: the bootloader is in ROM.\n\n"
                L"Driver (once per PC): the bootloader \"STM32 BOOTLOADER\" (0483:DF11) needs WinUSB.\n"
                L"Device Manager › STM32 BOOTLOADER › Update driver › Browse my computer ›\n"
                L"Let me pick › Universal Serial Bus devices › WinUsb Device › Next.\n"
                L"Zadig (WinUSB) or QMK Toolbox (Install drivers) also work.\n\n"
                L"RADIO  (LKBT51, through the keyboard)\n"
                L"1. Flash the keyboard first if it shows Update.\n"
                L"2. Mode switch: BT. Keep the USB cable connected.\n"
                L"3. Press Flash radio. Takes about 2 minutes; do not type or unplug.\n"
                L"Uses the keyboard's maintenance mode (hardware reset, not a factory reset).\n\n"
                L"Logs: %LOCALAPPDATA%\\K1MaxUpdater\\logs",
                L"K1 Max Firmware Updater — Help", MB_OK | MB_ICONINFORMATION);
}

void flash_keyboard() {
    if (!keyboard_flash_ready()) return;
    std::wstring prompt = L"Write keyboard firmware " + widen(K1_BUNDLE_KB_VERSION) + L" (" + grouped(K1_BUNDLE_KB_SIZE) +
                          L" B) to the STM32 bootloader?\n\nSettings: " + (app.keep_settings ? L"kept (VIA keymap, lighting)" : L"reset to defaults") +
                          L"\n\nDo not unplug until the keyboard restarts.";
    if (MessageBoxW(app.window, prompt.c_str(), L"Flash keyboard", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) return;
    logger.write(K1_LOG_INFO, std::string("Flashing keyboard firmware ") + K1_BUNDLE_KB_VERSION + (app.keep_settings ? ", keeping settings" : ", resetting settings"));
    set_status(L"Opening bootloader", palette::text, 0);
    start_job(JOB_KEYBOARD);
}

void flash_radio() {
    if (!radio_flash_ready()) return;
    std::wstring prompt = L"Update the radio to " + widen(K1_BUNDLE_RADIO_VERSION) + L"?\n\nInstalled: " +
                          (app.radio_version.empty() ? std::wstring(L"unknown") : widen(app.radio_version)) +
                          L"\nMode switch BT, USB connected. Takes about 2 minutes.\nDo not type, switch modes or unplug.";
    if (MessageBoxW(app.window, prompt.c_str(), L"Flash radio", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) return;
    logger.write(K1_LOG_INFO, std::string("Flashing radio firmware ") + K1_BUNDLE_RADIO_VERSION);
    set_status(L"Entering radio maintenance mode", palette::text, 0);
    start_job(JOB_RADIO);
}

/* ---- Window ----------------------------------------------------------------- */

UINT window_dpi(HWND hwnd) {
    using Fn = UINT(WINAPI *)(HWND);
    static Fn fn = reinterpret_cast<Fn>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
    if (fn) return fn(hwnd);
    HDC dc = GetDC(hwnd);
    UINT dpi = (UINT)GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(hwnd, dc);
    return dpi ? dpi : 96;
}

void fit_window(HWND hwnd) {
    RECT r = {0, 0, S(kWidth), S(kHeight)};
    DWORD style = (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE), ex = (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    using Fn = BOOL(WINAPI *)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static Fn adjust = reinterpret_cast<Fn>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi")));
    if (adjust) adjust(&r, style, FALSE, ex, app.dpi);
    else AdjustWindowRectEx(&r, style, FALSE, ex);
    SetWindowPos(hwnd, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void dark_title_bar(HWND hwnd) {
    HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dwm) return;
    using Fn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    auto set = reinterpret_cast<Fn>(reinterpret_cast<void *>(GetProcAddress(dwm, "DwmSetWindowAttribute")));
    BOOL on = TRUE;
    if (set && FAILED(set(hwnd, 20, &on, sizeof(on)))) set(hwnd, 19, &on, sizeof(on));
}

LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            app.window = hwnd;
            app.dpi = window_dpi(hwnd);
            create_fonts();
            app.card_brush = CreateSolidBrush(palette::card);
            app.flash_kb = make_button(ID_FLASH_KB, L"Flash keyboard");
            app.flash_radio = make_button(ID_FLASH_RADIO, L"Flash radio");
            app.keep = make_button(ID_KEEP, L"Keep settings");
            app.help = make_button(ID_HELP, L"Help");
            app.rescan = make_button(ID_RESCAN, L"Rescan");
            app.log = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                      0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)ID_LOG, GetModuleHandleW(nullptr), nullptr);
            SetWindowTheme(app.log, L"DarkMode_Explorer", nullptr);
            SendMessageW(app.log, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELONG(0, S(4)));
            dark_title_bar(hwnd);
            fit_window(hwnd);
            layout_children();
            logger.open(hwnd);
            logger.write(K1_LOG_INFO, std::string("Bundled keyboard ") + K1_BUNDLE_KB_VERSION + ", radio " + K1_BUNDLE_RADIO_VERSION);
            if (!app.bundle.ok) logger.write(K1_LOG_INFO, narrow_utf8(app.bundle.problem));
            SetTimer(hwnd, TIMER_SCAN, 1000, nullptr);
            PostMessageW(hwnd, WM_TIMER, TIMER_SCAN, 0);
            refresh();
            return 0;
        }
        case WM_DPICHANGED: {
            app.dpi = HIWORD(wp);
            create_fonts();
            const RECT *suggested = reinterpret_cast<const RECT *>(lp);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                         suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            fit_window(hwnd);
            layout_children();
            refresh();
            return 0;
        }
        case WM_TIMER:
            if (wp == TIMER_SCAN) scan();
            return 0;
        case WM_DEVICECHANGE:
            SetTimer(hwnd, TIMER_SCAN, 1000, nullptr);
            PostMessageW(hwnd, WM_TIMER, TIMER_SCAN, 0);
            return TRUE;
        case WM_APP_LOG: {
            auto *line = reinterpret_cast<std::wstring *>(lp);
            append_log(*line);
            delete line;
            return 0;
        }
        case WM_APP_PROGRESS:
            on_progress((int)wp, (uint32_t)((uint64_t)lp >> 32), (uint32_t)lp);
            return 0;
        case WM_APP_PROBE:
            on_probe(reinterpret_cast<ProbeResult *>(lp));
            return 0;
        case WM_APP_DONE:
            on_done(reinterpret_cast<DoneResult *>(lp));
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case ID_FLASH_KB: flash_keyboard(); break;
                case ID_FLASH_RADIO: flash_radio(); break;
                case ID_HELP: show_help(); break;
                case ID_KEEP:
                    app.keep_settings = !app.keep_settings;
                    refresh();
                    break;
                case ID_RESCAN:
                    app.radio_reread = true;
                    if (app.radio == Radio::Failed) app.radio = Radio::Unknown;
                    logger.write(K1_LOG_DETAIL, "Rescan");
                    scan();
                    break;
            }
            return 0;
        case WM_DRAWITEM:
            draw_button(reinterpret_cast<DRAWITEMSTRUCT *>(lp));
            return TRUE;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
            if ((HWND)lp == app.log) {
                SetTextColor((HDC)wp, palette::text2);
                SetBkColor((HDC)wp, palette::card);
                return (LRESULT)app.card_brush;
            }
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT client;
            GetClientRect(hwnd, &client);
            paint(dc, client);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CLOSE:
            if (flashing()) {
                MessageBoxW(hwnd, L"A flash is in progress. Wait until it finishes; interrupting it can leave the device in update mode.",
                            L"Flash in progress", MB_OK | MB_ICONWARNING);
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

#ifdef K1_PREVIEW
#include "preview.inc"
#endif

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR command_line, int show) {
    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\K1MaxFirmwareUpdater");
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(L"K1MaxFirmwareUpdater", nullptr);
        if (other) {
            ShowWindow(other, SW_RESTORE);
            SetForegroundWindow(other);
        }
        return 0;
    }
    INITCOMMONCONTROLSEX controls = {};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&controls);
    G::GdiplusStartupInput gdiplus_input;
    ULONG_PTR gdiplus = 0;
    G::GdiplusStartup(&gdiplus, &gdiplus_input, nullptr);
    app.bundle = load_bundle();
#ifdef K1_PREVIEW
    app.preview = true;
#else
    (void)command_line;
#endif

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hIcon = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"K1MaxFirmwareUpdater";
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"K1 Max Firmware Updater", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                                CW_USEDEFAULT, CW_USEDEFAULT, 900, 760, nullptr, nullptr, instance, nullptr);
    if (!hwnd) return 1;
#ifdef K1_PREVIEW
    preview_state(command_line ? command_line : L"");
#endif
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    G::GdiplusShutdown(gdiplus);
    if (single) CloseHandle(single);
    return 0;
}
