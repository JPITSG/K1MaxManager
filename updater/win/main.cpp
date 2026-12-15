// SPDX-License-Identifier: GPL-2.0-or-later
// K1 Max Manager: one window, bundled keyboard and radio images.
// Device work runs on a worker thread; this file owns the UI and the state.
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shlobj.h>
#include <uxtheme.h>
#include "appearance.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>
#include "bundle.h"
#include "device.h"
#include "service_control.h"
#include "../service/solar_clock.h"
#include "owner.h"
#include "bluetooth.h"
#include "k1core.h"
#include "resource.h"

using namespace ui;

namespace {

enum : UINT { WM_APP_LOG = WM_APP + 1, WM_APP_PROGRESS, WM_APP_PROBE, WM_APP_DONE, WM_APP_BLE_DONE, WM_APP_STAGE_PROGRESS, WM_APP_RESTART, WM_SERVICE_REPORT, WM_PROBE_DEFERRED };
enum { ID_FLASH_KB = 100, ID_FLASH_RADIO, ID_KEEP, ID_HELP, ID_RESCAN, ID_LOG, ID_LIGHT, ID_DARK, ID_CONFIRM, ID_BLE, ID_RGB_OFF, ID_RGB_ON, ID_STAGE, ID_INSTALL, ID_RADIO_BT, ID_COPY_LOG, ID_SERVICE, ID_MANAGE, ID_SOLAR, ID_SOLAR_READ, ID_SOLAR_SAVE, ID_SOLAR_CLEAR, ID_SVC_FIRST=400, ID_SVC_LAST=409 };
enum { TIMER_SCAN = 1, TIMER_COPY };
enum Job { JOB_NONE, JOB_PROBE, JOB_KEYBOARD, JOB_RADIO, JOB_BLE, JOB_SERVICE };
enum Stage { STAGE_ERASE, STAGE_WRITE, STAGE_VERIFY, STAGE_TRANSFER };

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
    const uint8_t *keyboard = nullptr, *radio = nullptr, *wireless = nullptr, *setup = nullptr, *packed = nullptr;
    size_t keyboard_size = 0, keyboard_body = 0, radio_size = 0, wireless_size = 0, setup_size = 0, setup_body = 0, packed_size = 0;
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
    else if (!resource(IDR_WIRELESS_IMAGE, &b.wireless, &b.wireless_size) || b.wireless_size != K1_BUNDLE_BT_SIZE ||
             !digest_is(b.wireless, b.wireless_size, K1_BUNDLE_BT_SHA256))
        problem = "Bundled wireless image is damaged";
    else if (!resource(IDR_PACKED_IMAGE, &b.packed, &b.packed_size) || b.packed_size != K1_PACKED_SIZE ||
             !digest_is(b.packed, b.packed_size, K1_PACKED_SHA256))
        problem = "Bundled wireless radio package is damaged";
    else if (!resource(IDR_SETUP_IMAGE, &b.setup, &b.setup_size) || b.setup_size != K1_SETUP_SIZE ||
             !digest_is(b.setup, b.setup_size, K1_SETUP_SHA256))
        problem = "Bundled setup image is damaged";
    else if ((problem = k1_keyboard_image_check(b.setup, b.setup_size, &b.setup_body))) {
    } else if ((problem = k1_keyboard_image_check(b.keyboard, b.keyboard_size, &b.keyboard_body))) {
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
        std::wstring dir = std::wstring(base) + L"\\K1MaxManager";
        CreateDirectoryW(dir.c_str(), nullptr);
        dir += L"\\logs";
        CreateDirectoryW(dir.c_str(), nullptr);
        SYSTEMTIME t;
        GetLocalTime(&t);
        path = dir + format(L"\\session-%04u%02u%02u-%02u%02u%02u.log", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        file_ = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file_ == INVALID_HANDLE_VALUE) path.clear();
        else path = L"%LOCALAPPDATA%" + path.substr(wcslen(base));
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
    HWND solar_button = nullptr, solar_dialog = nullptr, service_dialog = nullptr;
    HWND copy_log = nullptr, svc_primary = nullptr, svc_manage = nullptr;
    lighting::Snapshot service;
    bool service_reading = false;
    unsigned service_serial = 0;
    ULONGLONG service_poll = 0;
    std::wstring activity;
    HWND light_mode = nullptr, dark_mode = nullptr;
    HWND ble = nullptr, rgb_off = nullptr, rgb_on = nullptr;
    BluetoothAction action = BluetoothAction::Test;
    BluetoothResult last_ble;
    HWND stage_button = nullptr, install = nullptr, radio_bt = nullptr;
    volatile LONG pause_stage = 0;
    bool stage_dialog = false, resume_stage = false, resume_radio = false, resume_install = false, stage_receiving = false;
    std::wstring stage_note;
    Tone stage_tone = Tone::Quiet;
    bool close_after_ble = false, setup = false;
    char last_bt_slot = 0;
    std::string last_bt_radio;
    UINT dpi = 96;
    bool dark_mode_on = false;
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
    Tone status_tone = Tone::Quiet;
    int permille = -1;
    bool keep_settings = true;
    ULONGLONG last_probe = 0;
    bool preview = false;
};

App app;
const Palette &colors() { return app.dark_mode_on ? dark : light; }

int S(int value) { return MulDiv(value, (int)app.dpi, 96); }

bool busy() { return app.job != JOB_NONE; }
bool installing() { return app.job == JOB_BLE && app.action == BluetoothAction::Install; }
bool radio_installing() { return app.job == JOB_BLE && app.action == BluetoothAction::Radio; }
bool staging() { return app.job == JOB_BLE && (app.action == BluetoothAction::Stage || installing() || radio_installing()); }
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
    Tone tone = Tone::Quiet;
    std::wstring installed = L"—", caption = L"Installed", bundled;
    std::wstring keys[3], values[3];
    std::wstring hint;
};

std::wstring image_summary(size_t size, const char *sha) {
    return grouped(size) + L" B · " + widen(std::string(sha, 8));
}

Card keyboard_card() {
    Card c;
    c.title = L"Keyboard";
    c.subtitle = L"STM32F401 · USB DFU";
    bool setup = app.job == JOB_KEYBOARD && app.setup;
    c.bundled = widen(setup ? K1_SETUP_VERSION : K1_BUNDLE_KB_VERSION);
    c.keys[0] = L"Mode";
    c.keys[2] = L"Image";
    c.keys[1] = L"Firmware";
    c.values[2] = setup ? image_summary(K1_SETUP_SIZE, K1_SETUP_SHA256)
                        : image_summary(K1_BUNDLE_KB_SIZE, K1_BUNDLE_KB_SHA256);
    std::string version = keyboard_version();
    if (app.dfu.count > 1 || app.kb.count > 1) {
        c.pill = L"Multiple";
        c.tone = Tone::Warning;
        c.values[0] = L"—";
        c.values[1] = L"—";
        c.hint = L"Connect only one K1 Max and disconnect any other STM32 bootloaders.";
    } else if (app.dfu.count == 1) {
        c.installed = app.last_keyboard_version.empty() ? L"—" : widen(app.last_keyboard_version);
        c.caption = app.last_keyboard_version.empty() ? L"Bootloader" : L"Before DFU";
        c.values[0] = L"Bootloader (0483:DF11)";
        c.keys[1] = L"Driver";
        if (app.dfu.driver_ok) {
            c.pill = L"DFU ready";
            c.tone = Tone::Info;
            c.values[1] = L"WinUSB";
            c.hint = app.keep_settings ? L"For Bluetooth updates, choose Set up via USB below. Flash keyboard installs the wired version."
                                       : L"Flashing will erase your VIA keymap and lighting settings, then restart the keyboard.";
        } else {
            c.pill = L"Driver needed";
            c.tone = Tone::Warning;
            c.values[1] = app.dfu.service.empty() ? L"None" : app.dfu.service;
            c.hint = L"Set STM32 BOOTLOADER to WinUSB in Device Manager. See Help for instructions.";
        }
    } else if (app.kb.count == 1) {
        c.installed = widen(version.empty() ? std::string("?") : version);
        int cmp = compare_versions(version, K1_BUNDLE_KB_VERSION);
        c.pill = cmp == 0 ? L"Current" : L"Update available";
        c.tone = cmp == 0 ? Tone::Success : Tone::Warning;
        c.values[0] = app.probed && app.probe_ok ? transport_name(app.probe.transport) : L"USB";
        c.values[1] = !app.probed ? L"Checking…" : app.probe.diag_protocol == 2 ? L"Custom · Maintenance v2"
                                                    : app.probe_ok ? L"Stock or early build" : L"No bridge reply";
        if (app.probed && app.probe_ok && app.probe.boot_slot)
            c.values[1] = format(L"Slot %lc · Maintenance v2", (wint_t)app.probe.boot_slot);
        c.hint = cmp == 0 ? L"Your keyboard is up to date. To reinstall, follow the DFU instructions in Help."
                 : app.probed && app.probe_ok && app.probe.boot_slot && version >= "0.0.5"
                 ? L"Use Keyboard via BT with the Windows account that enrolled this keyboard."
                 : L"Unplug USB. Hold reset under the Space keycap, reconnect USB and release after 2 seconds.";
    } else if (app.last_bt_slot || installing()) {
        c.subtitle = L"STM32F401 · Bluetooth";
        c.caption = L"Last BT check";
        c.values[0] = L"Bluetooth";
        c.values[2] = image_summary(K1_BUNDLE_BT_SIZE, K1_BUNDLE_BT_SHA256);
        if (installing()) {
            c.pill = L"Updating";
            c.tone = Tone::Info;
            c.values[1] = app.pause_stage == 2 ? L"Restarting" : L"Checking Slot B";
            c.hint = L"Stay on this BT slot and wait for verification before typing.";
        } else {
            c.pill = L"Verified";
            c.tone = Tone::Success;
            c.installed = c.bundled;
            c.values[1] = format(L"Slot %lc · SHA-256 verified", (wint_t)app.last_bt_slot);
            if (app.last_bt_slot == 'A') c.values[2] = image_summary(K1_BUNDLE_KB_SIZE, K1_BUNDLE_KB_SHA256);
            c.hint = L"The last Bluetooth check confirmed the installed version and firmware contents.";
        }
    } else {
        c.pill = L"USB offline";
        c.values[0] = L"—";
        c.values[1] = L"—";
        c.hint = L"Use Keyboard via BT after enrollment. For USB setup or recovery, see Help.";
    }
    if (radio_installing()) {
        c.hint = L"Keep power on and stay on this BT slot until the radio version is verified.";
    } else if (app.job == JOB_RADIO) {
        c.hint = L"Keep the keyboard connected while the radio updates. Controls will return afterward.";
    } else if (app.job == JOB_KEYBOARD) {
        c.tone = Tone::Info;
        c.pill = L"Updating";
        c.hint = L"Keep USB connected until verification finishes and the keyboard restarts.";
    }
    return c;
}

Card radio_card() {
    Card c;
    c.title = L"Radio";
    c.subtitle = L"LKBT51 · USB bridge";
    c.bundled = widen(K1_BUNDLE_RADIO_VERSION);
    c.keys[0] = L"Mode";
    c.keys[2] = L"Image";
    c.keys[1] = L"Bridge";
    c.values[2] = image_summary(K1_BUNDLE_RADIO_SIZE, K1_BUNDLE_RADIO_SHA256);
    if (!app.radio_version.empty()) c.installed = widen(app.radio_version);
    if (app.radio != Radio::Known && !app.radio_version.empty()) c.caption = L"Last read";
    if (app.dfu.count) {
        c.pill = L"Unavailable";
        c.values[0] = c.values[1] = L"—";
        c.hint = L"After the keyboard restarts, keep USB connected and switch to BT to access the radio.";
        return c;
    }
    if (radio_installing()) {
        c.subtitle = L"LKBT51 · Bluetooth";
        c.pill = L"Updating";
        c.tone = Tone::Info;
        c.values[0] = app.pause_stage == 2 ? L"Local SPI" : L"Bluetooth";
        c.values[1] = app.pause_stage == 2 ? L"Installing" : L"Checking image";
        c.hint = app.pause_stage == 2 ? L"Keep power on. Bluetooth will reconnect after the keyboard finishes installing the radio."
                                     : L"Keep this BT slot selected. Bluetooth will disconnect during installation.";
        return c;
    }
    if (app.last_bt_slot && !app.kb.count) {
        bool current = app.last_bt_radio == K1_BUNDLE_RADIO_VERSION;
        c.subtitle = L"LKBT51 · Bluetooth";
        c.caption = L"Last BT check";
        c.installed = widen(app.last_bt_radio);
        c.pill = current ? L"Current" : L"Update available";
        c.tone = current ? Tone::Success : Tone::Warning;
        c.values[0] = L"Bluetooth";
        c.values[1] = L"USB offline";
        c.hint = current ? L"The paired radio reported the bundled version over Bluetooth."
                         : L"Choose Radio via BT below to update this radio without a cable.";
        return c;
    }
    if (app.kb.count != 1) {
        c.pill = L"USB offline";
        c.values[0] = L"—";
        c.values[1] = L"—";
        c.hint = L"Install keyboard " + widen(K1_BUNDLE_KB_VERSION) + L" first. Then use Radio via BT with this PC’s BT slot selected.";
        return c;
    }
    if (!app.probed) {
        c.pill = L"Checking";
        c.tone = Tone::Info;
        c.values[0] = c.values[1] = L"…";
        c.hint = L"Querying the keyboard bridge.";
        return c;
    }
    c.values[0] = app.probe_ok ? transport_name(app.probe.transport) : L"—";
    c.values[1] = !app.probe_ok ? L"No reply" : app.probe.diag_protocol == 2 ? L"Maintenance v2"
                : app.probe.bridge ? L"No maintenance mode" : L"No reply";
    if (app.job == JOB_RADIO) {
        c.tone = Tone::Info;
        c.pill = L"Updating";
        c.hint = L"Leave the switch on BT and USB connected. Do not type until the update finishes.";
    } else if (!app.probe_ok || !app.probe.bridge) {
        c.pill = L"No bridge";
        c.tone = Tone::Error;
        c.hint = L"No response from the keyboard. Close VIA or other configurators and select Rescan.";
    } else if (app.probe.transport != K1_TRANSPORT_BT) {
        c.pill = L"Switch to BT";
        c.tone = Tone::Warning;
        c.hint = L"Keep USB connected and set the mode switch to BT to check or update the radio.";
    } else if (app.radio == Radio::Reading || app.radio == Radio::Unknown) {
        c.pill = L"Reading";
        c.tone = Tone::Info;
        c.hint = L"Querying the radio through the keyboard.";
    } else if (app.radio == Radio::Failed) {
        c.pill = L"No reply";
        c.tone = Tone::Error;
        c.hint = L"The radio did not respond. Select Rescan or reconnect USB and try again.";
    } else {
        int cmp = compare_versions(app.radio_version, K1_BUNDLE_RADIO_VERSION);
        c.pill = cmp == 0 ? L"Current" : cmp > 0 ? L"Newer" : L"Update available";
        c.tone = cmp == 0 ? Tone::Success : cmp > 0 ? Tone::Info : Tone::Warning;
        if (app.probe.diag_protocol != 2)
            c.hint = L"Flash the keyboard first. Radio updates require maintenance mode (protocol 2).";
        else if (cmp == 0)
            c.hint = L"Your radio is up to date. To reinstall, leave USB connected and the switch on BT.";
        else
            c.hint = L"Update the keyboard first if needed. Keep USB connected and the switch on BT.";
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
    app.title = make_font(31, FW_BOLD, L"Segoe UI");
    app.subtitle = make_font(19, FW_SEMIBOLD, L"Segoe UI");
    app.label = make_font(12, FW_SEMIBOLD, L"Segoe UI");
    app.big = make_font(24, FW_SEMIBOLD, L"Segoe UI");
    app.mid = make_font(17, FW_SEMIBOLD, L"Segoe UI");
    app.body = make_font(14, FW_NORMAL, L"Segoe UI");
    app.small = make_font(13, FW_NORMAL, L"Segoe UI");
    app.button = make_font(14, FW_SEMIBOLD, L"Segoe UI");
    app.mono = make_font(13, FW_NORMAL, L"Consolas");
    if (app.header_icon) DestroyIcon(app.header_icon);
    app.header_icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, S(38), S(38), 0);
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

constexpr int kWidth = 1222, kHeight = 822, kMargin = 26, kGap = 18, kToolbar = 66;
constexpr int kCardTop = 142, kCardHeight = 370, kCardWidth = (kWidth - kMargin * 2 - kGap*2) / 3;
constexpr int kBleTop = kCardTop + kCardHeight + 16;
constexpr int kLogTop = kBleTop + 150, kLogBottom = kHeight - 20;
constexpr int kThemeX = kWidth - kMargin - 168;
constexpr UINT left_text = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;
constexpr UINT right_text = DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;

RECT area(int left, int top, int right, int bottom) { return {S(left), S(top), S(right), S(bottom)}; }
int card_x(int i) { return kMargin + i * (kCardWidth + kGap); }

void panel(G::Graphics &g, RECT r) {
    const auto &p = colors();
    RECT shadow = r;
    OffsetRect(&shadow, 0, S(3));
    round_rect(g, shadow, S(16), mix(p.bg, RGB(26, 34, 73), .045f));
    round_rect(g, r, S(16), p.card, p.border);
}

void dot(G::Graphics &g, int x, int y, int radius, COLORREF ink) {
    G::SolidBrush b(gdip(ink));
    g.FillEllipse(&b, x - radius, y - radius, 2 * radius, 2 * radius);
}

void paint_header(HDC dc) {
    const auto &p = colors();
    std::wstring connection = L"USB disconnected";
    Tone tone = Tone::Quiet;
    if (app.kb.count > 1 || app.dfu.count > 1) {
        connection = L"Multiple devices";
        tone = Tone::Warning;
    } else if (app.dfu.count == 1) {
        connection = L"DFU mode";
        tone = Tone::Info;
    } else if (app.kb.count == 1) {
        connection = L"USB connected";
        tone = Tone::Success;
    }
    const std::wstring name = L"Keychron K1 Max";
    const int center = (kToolbar + kCardTop) / 2;
    const int split = S(kMargin + 20) + text_width(dc, app.title, name);
    const int status_x = S(kWidth - kMargin) - text_width(dc, app.button, connection);
    {
        G::Graphics g(dc);
        g.SetSmoothingMode(G::SmoothingModeAntiAlias);
        G::SolidBrush toolbar(gdip(p.card));
        g.FillRectangle(&toolbar, 0, 0, S(kWidth), S(kToolbar));
        G::Pen rule(gdip(p.border));
        g.DrawLine(&rule, 0, S(kToolbar), S(kWidth), S(kToolbar));
        g.DrawLine(&rule, S(kThemeX-18), S(21), S(kThemeX-18), S(45));
        round_rect(g, area(kThemeX, 14, kWidth-kMargin, 52), S(12), p.track);

        G::LinearGradientBrush wash(G::Point(0, S(kToolbar)), G::Point(0, S(kCardTop)),
                                    gdip(p.banner), gdip(p.bg));
        g.FillRectangle(&wash, 0, S(kToolbar)+1, S(kWidth), S(kCardTop)-S(kToolbar)-1);
        dot(g, status_x-S(14), S(center), S(7), mix(p.bg, p.ink(tone), .15f));
        dot(g, status_x-S(14), S(center), S(4), p.ink(tone));
        G::Pen divider(gdip(mix(p.bg, p.muted, .35f)));
        g.DrawLine(&divider, split, S(center-10), split, S(center+10));
    }
    if (app.header_icon) DrawIconEx(dc, S(kMargin-2), S(14), app.header_icon, S(38), S(38), 0, nullptr, DI_NORMAL);
    text(dc, app.subtitle, p.text, L"K1 Max Manager", area(kMargin+46, 12, 400, 54), left_text);
    text(dc, app.title, p.text, name, {S(kMargin), S(kToolbar), split-S(4), S(kCardTop)}, left_text);
    text(dc, app.body, p.secondary, L"ANSI   ·   87 keys   ·   RGB", {split+S(20), S(kToolbar), status_x-S(32), S(kCardTop)}, left_text);
    text(dc, app.button, p.ink(tone), connection, area(kWidth-260, kToolbar, kWidth-kMargin, kCardTop), right_text);
}

#include "service_card.inc"
#include "schedule_ui.inc"

void paint_card(HDC dc, int index, const Card &c) {
    const auto &p = colors();
    int x = card_x(index), y = kCardTop;
    auto box = [=](int l, int t, int r, int b) { return area(x+l, y+t, x+r, y+b); };
    const int end = kCardWidth - 20;
    const COLORREF color = index==2 ? (app.dark_mode_on ? RGB(74,219,192) : RGB(0,127,116)) : index ? p.violet : p.accent;
    const COLORREF status = p.ink(c.tone);
    RECT badge = box(0, 26, end, 52);
    badge.left = badge.right - text_width(dc, app.label, c.pill) - S(36);
    bool warning = !index && !app.keep_settings && !flashing();
    {
        G::Graphics g(dc);
        g.SetSmoothingMode(G::SmoothingModeAntiAlias);
        panel(g, box(0, 0, kCardWidth, kCardHeight));
        round_rect(g, box(20, 18, 62, 60), S(12), mix(p.card, color, .12f));
        icon(g, index==2 ? Icon::Bulb : index ? Icon::Radio : Icon::Keyboard, S(x+29), S(y+27), S(24), color);
        round_rect(g, badge, S(13), mix(p.card, status, app.dark_mode_on ? .14f : .105f));
        if (c.tone == Tone::Success)
            icon(g, Icon::Check, badge.left+S(9), S(y+32), S(14), status);
        else
            dot(g, badge.left+S(14), S(y+39), S(3), status);

        round_rect(g, box(20, 76, end, 147), S(11), p.inset);
        icon(g, Icon::Arrow, S(x+kCardWidth/2-10), S(y+102), S(20), mix(p.muted, p.inset, .26f));
        G::Pen rule(gdip(p.border));
        g.DrawLine(&rule, S(x+20), S(y+234), S(x+end), S(y+234));
        icon(g, Icon::Info, S(x+20), S(y+247), S(16), warning ? p.warning : p.muted);
        if (index==1) icon(g, Icon::Clock, S(x+20), S(y+325), S(17), p.muted);
    }
    text(dc, app.subtitle, p.text, c.title, box(74, 15, 230, 41), left_text);
    text(dc, app.small, p.muted, c.subtitle, box(74, 40, end, 62), left_text);
    badge.left += S(25);
    badge.right -= S(7);
    text(dc, app.label, status, c.pill, badge, left_text);

    auto version = [&](int center, const std::wstring &name, const std::wstring &value, COLORREF ink) {
        text(dc, app.small, p.muted, name, box(center-77, 84, center+77, 104), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        text(dc, app.big, ink, value, box(center-77, 102, center+77, 137), DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    };
    version(100, c.caption, c.installed, c.installed == L"—" ? p.muted : p.text);
    version(kCardWidth-100, L"Bundled", c.bundled, color);
    int top = 155;
    for (int i = 0; i < 3; ++i) {
        text(dc, app.small, p.muted, c.keys[i], box(20, top, 105, top+23), left_text);
        text(dc, i == 2 ? app.mono : app.small, p.secondary, c.values[i], box(105, top, end, top+23), right_text);
        top += 23;
    }
    text(dc, app.small, warning ? p.warning : p.secondary, c.hint, box(44, 246, end, 307), DT_WORDBREAK | DT_END_ELLIPSIS);
    if (index==1) text(dc, app.small, p.muted, L"About 2 minutes", box(45, 314, end-167, 353), left_text);
}

void paint_bluetooth(HDC dc) {
    const auto &p = colors();
    std::wstring line = L"Select the BT slot paired to this PC. RGB works without USB.";
    Tone tone = Tone::Quiet;
    if (app.job == JOB_BLE) {
        if ((installing() || radio_installing()) && app.pause_stage == 2) line = L"Waiting for the keyboard to reconnect…";
        else if (staging()) line = app.stage_receiving ? L"Transferring over Bluetooth. Keep this BT slot selected."
                                                       : L"Preparing the update. Keep this BT slot selected.";
        else if (app.close_after_ble) line = L"Finishing the Bluetooth request before closing…";
        else if (app.action == BluetoothAction::Solar) line = L"Accessing solar settings over Bluetooth…";
        else if (app.action == BluetoothAction::Test) line = L"Testing the link… Keep the keyboard connected.";
        else line = app.action == BluetoothAction::On ? L"Turning RGB on…" : L"Turning RGB off…";
        tone = Tone::Info;
    } else if (flashing() || app.dfu.count) {
        line = L"Available after the keyboard restarts.";
    } else if (app.kb.count > 1) {
        line = L"Connect just one K1 Max.";
        tone = Tone::Warning;
    } else if (!app.last_ble.message.empty()) {
        const auto &last = app.last_ble;
        line = (app.action == BluetoothAction::Test ? L"Last test: " : L"") + widen(last.message);
        tone = !last.ble_ok ? Tone::Error : last.usb_expected && !last.usb_ok ? Tone::Warning : Tone::Success;
    } else if (app.kb.count == 1 && (keyboard_version() != K1_BUNDLE_KB_VERSION ||
               (app.radio == Radio::Known && app.radio_version != K1_BUNDLE_RADIO_VERSION))) {
        line = app.radio == Radio::Known && app.radio_version == K1_BUNDLE_RADIO_VERSION
                   ? L"Radio is current. Select the BT slot paired to this PC."
                   : L"Check the installed versions before updating.";
    }
    const int top = kBleTop, right = kWidth-kMargin;
    {
        G::Graphics g(dc);
        g.SetSmoothingMode(G::SmoothingModeAntiAlias);
        panel(g, area(kMargin, top, right, top+134));
        G::Pen rule(gdip(p.border));
        g.DrawLine(&rule, S(kMargin+20), S(top+67), S(right-20), S(top+67));
        round_rect(g, area(kMargin+20, top+80, kMargin+60, top+120), S(12), mix(p.card, p.violet, .12f));
        icon(g, Icon::Upload, S(kMargin+29), S(top+89), S(22), p.violet);
        round_rect(g, area(kMargin+20, top+15, kMargin+60, top+55), S(12), mix(p.card, p.accent, .12f));
        icon(g, Icon::Bluetooth, S(kMargin+28), S(top+23), S(24), p.accent);
    }
    std::wstring note = app.stage_note.empty()
        ? L"Update the keyboard first, then the radio."
        : app.stage_note;
    if (app.dfu.count && !flashing()) note = L"Install " + widen(K1_SETUP_VERSION) + L" and enroll this PC.";
    text(dc, app.mid, p.text, L"Wireless updates", area(kMargin+74, top+74, right-488, top+99), left_text);
    text(dc, app.small, p.ink(app.dfu.count && !flashing() ? Tone::Quiet : app.stage_tone), note, area(kMargin+74, top+99, right-488, top+122), left_text);
    text(dc, app.mid, p.text, L"Bluetooth", area(kMargin+74, top+9, right-404, top+34), left_text);
    text(dc, app.small, p.ink(tone), line, area(kMargin+74, top+34, right-404, top+58), left_text);
}

void paint_activity(HDC dc) {
    const auto &p = colors();
    const int left = kMargin+20, right = kWidth-kMargin-20, top = kLogTop;
    const bool progress = app.permille >= 0;
    const bool failure = app.status_tone == Tone::Error || !app.bundle.ok;
    COLORREF status = failure ? p.error : p.ink(app.status_tone);
    const COLORREF progress_ink = failure ? p.error : app.status_tone == Tone::Success ? p.success : p.accent;
    const bool idle = !failure && !progress && !staging() && !logger.path.empty();
    int path_x = S(right) - text_width(dc, app.small, logger.path);
    if (path_x < S(left+252)) path_x = S(left+252);
    {
        G::Graphics g(dc);
        g.SetSmoothingMode(G::SmoothingModeAntiAlias);
        panel(g, area(kMargin, top, kWidth-kMargin, kLogBottom));
        icon(g, Icon::Activity, S(left), S(top+13), S(19), p.accent);
        RECT bar = area(left, top+42, right, top+47);
        if (progress) {
            round_rect(g, bar, S(3), p.track);
            bar.right = bar.left + MulDiv(bar.right-bar.left, app.permille, 1000);
            if (bar.right > bar.left) {
                round_rect(g, bar, S(3), progress_ink);
            }
        } else {
            G::Pen rule(gdip(p.border));
            g.DrawLine(&rule, (int)bar.left, (int)bar.top, (int)bar.right, (int)bar.top);
        }
        if (idle) icon(g, Icon::Folder, path_x-S(22), S(top+14), S(15), p.muted);
    }
    text(dc, app.mid, p.text, L"Activity", area(left+28, top, left+103, top+43), left_text);
    if (idle) {
        text(dc, app.small, p.muted, logger.path, {path_x, S(top), S(right), S(top+43)},
             DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_PATH_ELLIPSIS);
        return;
    }
    text(dc, app.button, status, app.bundle.ok ? app.status : app.bundle.problem,
         area(left+232, top, right-(progress ? 60 : 0), top+43), right_text);
    if (progress)
        text(dc, app.button, progress_ink, format(L"%d%%", app.permille/10),
             area(right-58, top, right, top+43), right_text);
}

void paint(HDC target, const RECT &client, const RECT &dirty) {
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, client.right, client.bottom);
    HGDIOBJ old_bitmap = SelectObject(dc, bitmap);
    SetBkMode(dc, TRANSPARENT);
    HBRUSH bg = CreateSolidBrush(colors().bg);
    FillRect(dc, &dirty, bg);
    DeleteObject(bg);
    // Progress reports only invalidate the activity strip.
    if (dirty.top < S(kLogTop)) {
        paint_header(dc);
        paint_card(dc, 0, keyboard_card());
        paint_card(dc, 1, radio_card());
        paint_card(dc, 2, service_ui::card());
        paint_bluetooth(dc);
    }
    if (dirty.bottom >= S(kLogTop)) paint_activity(dc);

    BitBlt(target, dirty.left, dirty.top, dirty.right-dirty.left, dirty.bottom-dirty.top, dc, dirty.left, dirty.top, SRCCOPY);
    SelectObject(dc, old_bitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

/* ---- Owner-drawn buttons ------------------------------------------------------ */

LRESULT CALLBACK button_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_SETCURSOR && IsWindowEnabled(hwnd)) {
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649)));
        return TRUE;
    }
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

HWND make_button(HWND parent, int id, const wchar_t *label) {
    HWND b = CreateWindowExW(0, L"BUTTON", label, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 10, 10, parent,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SetWindowSubclass(b, button_proc, 1, 0);
    return b;
}

void draw_button(const DRAWITEMSTRUCT *di) {
    const auto &p = colors();
    UINT id = di->CtlID;
    bool theme = id == ID_LIGHT || id == ID_DARK;
    bool selected = theme && ((id == ID_DARK) == app.dark_mode_on);
    bool primary = id == ID_SOLAR_SAVE || id == ID_SERVICE || id == ID_INSTALL || id == ID_RADIO_BT || id == ID_FLASH_KB || id == ID_FLASH_RADIO || id == ID_CONFIRM;
    bool disabled = di->itemState & ODS_DISABLED, pressed = di->itemState & ODS_SELECTED;
    bool hot = !disabled && GetWindowLongPtrW(di->hwndItem, GWLP_USERDATA) != 0;
    bool focus = (di->itemState & ODS_FOCUS) && !(di->itemState & ODS_NOFOCUSRECT);
    int w = di->rcItem.right - di->rcItem.left, h = di->rcItem.bottom - di->rcItem.top;
    HDC dc = CreateCompatibleDC(di->hDC);
    HBITMAP bitmap = CreateCompatibleBitmap(di->hDC, w, h);
    HGDIOBJ old = SelectObject(dc, bitmap);
    SetBkMode(dc, TRANSPARENT);
    RECT box = {0, 0, w, h};
    HBRUSH brush = CreateSolidBrush(theme ? p.track : p.card);
    FillRect(dc, &box, brush);
    DeleteObject(brush);
    wchar_t label[64] = {};
    GetWindowTextW(di->hwndItem, label, 64);
    COLORREF ink = disabled ? p.muted : p.secondary;
    HFONT font = id == ID_KEEP ? app.body : app.button;
    int side = S(theme ? 16 : 17);
    int start = (w - side - S(8) - text_width(dc, font, label))/2;
    {
        G::Graphics g(dc);
        g.SetSmoothingMode(G::SmoothingModeAntiAlias);
        RECT inner = {1, 1, w-1, h-1};
        if (id == ID_KEEP) {
            int th = S(21), tw = S(37), ty = (h-th)/2;
            RECT track = {S(2), ty, S(2)+tw, ty+th};
            COLORREF fill = app.keep_settings ? (hot ? p.hot : p.action) : p.muted;
            round_rect(g, track, th/2, disabled ? mix(p.track, fill, .4f) : fill);
            int radius = (th-S(6))/2;
            dot(g, app.keep_settings ? track.right-th/2 : track.left+th/2, h/2, radius, RGB(255,255,255));
            box.left = S(48);
            if (hot) ink = p.accent;
        } else {
            Icon symbol = ((id == ID_INSTALL && installing()) || (id == ID_RADIO_BT && radio_installing())) ? Icon::Clock :
                          id == ID_SERVICE ? Icon::Bulb : id == ID_RADIO_BT ? Icon::Radio : Icon::Upload;
            if (primary) {
                COLORREF fill = disabled ? p.track : pressed ? p.down : hot ? p.hot : p.action;
                round_rect(g, inner, S(10), fill);
                if (!disabled) ink = RGB(255, 255, 255);
            } else if (theme) {
                symbol = id == ID_DARK ? Icon::Moon : Icon::Sun;
                if (selected || hot) round_rect(g, inner, S(9), selected ? p.card : mix(p.track, p.card, .55f));
                if (selected) ink = p.accent;
            } else {
                symbol = id == ID_SOLAR ? Icon::Sun : id == ID_SOLAR_READ ? Icon::Rescan :
                         id == ID_SOLAR_CLEAR ? Icon::Remove : id == ID_MANAGE ? Icon::Controls :
                         id == ID_SVC_FIRST+(int)lighting::Action::Probe ? Icon::Rescan :
                         id == ID_SVC_FIRST+(int)lighting::Action::Delayed ? Icon::Clock :
                         id == ID_SVC_FIRST+(int)lighting::Action::Restart ? Icon::Rescan :
                         id == ID_SVC_FIRST+(int)lighting::Action::Update ? Icon::Upload :
                         id == ID_SVC_FIRST+(int)lighting::Action::Remove ? Icon::Remove :
                         (id>=ID_SVC_FIRST && id<=ID_SVC_LAST) ? Icon::Arrow :
                         id == ID_COPY_LOG ? (!wcscmp(label, L"Copied") ? Icon::Check : Icon::Copy) :
                         id == ID_STAGE ? Icon::Activity : id == ID_RESCAN ? Icon::Rescan : id == ID_BLE ? Icon::Activity :
                         id == ID_RGB_ON ? Icon::Sun : id == ID_RGB_OFF ? Icon::Moon : Icon::Help;
                bool rgb = !disabled && (id == ID_RGB_ON || id == ID_RGB_OFF);
                if (rgb) ink = p.accent;
                COLORREF surface = rgb ? mix(p.card, p.accent, hot ? .17f : .09f) : hot ? p.inset : p.card;
                round_rect(g, inner, S(9), pressed ? p.track : surface, hot ? p.accent : p.border);
                if (hot) ink = p.accent;
            }
            if (id == IDCANCEL) {
                box.left = start + (side + S(8))/2;
            } else {
                icon(g, symbol, start, (h-side)/2, side, ink);
                box.left = start + side + S(8);
            }
        }
        if (focus) round_rect(g, {S(2), S(2), w-S(2), h-S(2)}, S(8), CLR_INVALID, primary ? ink : p.accent);
    }
    text(dc, font, ink, label, box, left_text);
    BitBlt(di->hDC, di->rcItem.left, di->rcItem.top, w, h, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

void update_log_scrollbar() {
    HDC dc = GetDC(app.log);
    HGDIOBJ old = SelectObject(dc, app.mono);
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(app.log, dc);
    RECT client;
    GetClientRect(app.log, &client);
    ShowScrollBar(app.log, SB_VERT, SendMessageW(app.log, EM_GETLINECOUNT, 0, 0) * tm.tmHeight > client.bottom);
}

void layout_children() {
    auto place = [](HWND w, RECT r) {
        MoveWindow(w, r.left, r.top, r.right-r.left, r.bottom-r.top, TRUE);
        SendMessageW(w, WM_SETFONT, (WPARAM)(w == app.log ? app.mono : app.button), TRUE);
    };
    int bottom = kCardTop + kCardHeight - 16;
    for (int i = 0; i < 2; ++i) {
        int end = card_x(i) + kCardWidth - 19;
        place(i ? app.flash_radio : app.flash_kb, area(end-167, bottom-42, end, bottom));
    }
    int svc_end=card_x(2)+kCardWidth-19;
    place(app.svc_primary, area(svc_end-194, bottom-42, svc_end, bottom));
    place(app.svc_manage, area(card_x(2)+19, bottom-42, svc_end-204, bottom));
    place(app.keep, area(kMargin+18, bottom-42, kMargin+184, bottom));
    place(app.solar_button, area(kThemeX-403, 15, kThemeX-234, 51));
    place(app.rescan, area(kThemeX-226, 15, kThemeX-123, 51));
    place(app.help, area(kThemeX-115, 15, kThemeX-35, 51));
    place(app.light_mode, area(kThemeX+3, 17, kThemeX+84, 49));
    place(app.dark_mode, area(kThemeX+84, 17, kThemeX+165, 49));
    int right = kWidth - kMargin - 19;
    place(app.ble, area(right-370, kBleTop+14, right-226, kBleTop+56));
    place(app.rgb_off, area(right-216, kBleTop+14, right-112, kBleTop+56));
    place(app.rgb_on, area(right-104, kBleTop+14, right, kBleTop+56));
    place(app.stage_button, area(right-460, kBleTop+79, right-330, kBleTop+121));
    place(app.install, area(right-320, kBleTop+79, right-150, kBleTop+121));
    place(app.radio_bt, area(right-140, kBleTop+79, right, kBleTop+121));
    place(app.copy_log, area(kMargin+122, kLogTop+5, kMargin+238, kLogTop+37));
    place(app.log, area(kMargin+20, kLogTop+53, kWidth-kMargin-20, kLogBottom-8));
    SendMessageW(app.log, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELONG(0, S(4)));
    update_log_scrollbar();
}

bool bluetooth_ready() { return !busy() && !app.dfu.count && app.kb.count <= 1; }

void refresh() {
    EnableWindow(app.flash_kb, keyboard_flash_ready());
    EnableWindow(app.flash_radio, radio_flash_ready());
    EnableWindow(app.keep, !busy() || app.job == JOB_PROBE);
    EnableWindow(app.solar_button, bluetooth_ready());
    EnableWindow(app.rescan, !flashing() && app.job != JOB_BLE && app.job != JOB_SERVICE);
    auto action=service_ui::primary();
    const wchar_t *caption=lighting::label(action);
    wchar_t current[64]{};
    GetWindowTextW(app.svc_primary,current,64);
    if (wcscmp(current,caption)) SetWindowTextW(app.svc_primary,caption);
    bool available=!busy() && (service_ui::installed() || app.service.status==lighting::Status::Absent);
    EnableWindow(app.svc_primary,available && (action!=lighting::Action::Probe ||
                 (app.service.live && app.service.info.state!=lighting::State::Checking)));
    EnableWindow(app.svc_manage,!busy() && service_ui::installed());
    bool test = staging() && app.action == BluetoothAction::Stage;
    SetWindowTextW(app.stage_button, test ? L"Pause test" : app.resume_stage ? L"Resume test" : L"Stage test");
    EnableWindow(app.stage_button, test ? !app.pause_stage : app.bundle.ok && bluetooth_ready());
    SetWindowTextW(app.radio_bt, radio_installing() ? (app.pause_stage == 2 ? L"Installing…" : L"Pause") :
                                 app.resume_radio ? L"Resume" : L"Radio via BT");
    EnableWindow(app.radio_bt, radio_installing() ? !app.pause_stage : app.bundle.ok && bluetooth_ready());
    SetWindowTextW(app.install, app.dfu.count ? L"Set up via USB" : installing() ? (app.pause_stage == 2 ? L"Restarting…" : L"Pause update") :
                                app.resume_install ? L"Resume update" : L"Keyboard via BT");
    EnableWindow(app.install, app.dfu.count ? keyboard_flash_ready() :
                              installing() ? !app.pause_stage : app.bundle.ok && bluetooth_ready());
    for (HWND w : {app.ble, app.rgb_off, app.rgb_on}) EnableWindow(w, bluetooth_ready());
    InvalidateRect(app.window, nullptr, FALSE);
    for (HWND w : {app.flash_kb, app.flash_radio, app.keep, app.rescan, app.ble, app.rgb_off, app.rgb_on, app.stage_button, app.install, app.radio_bt, app.svc_primary, app.svc_manage, app.solar_button}) InvalidateRect(w, nullptr, FALSE);
}

// Keep the full Activity transcript independently of the bounded edit
// control. Raw HID traces stay in the local diagnostic file.
bool copy_activity() {
    if (app.activity.empty()) return false;
    size_t bytes = (app.activity.size()+1)*sizeof(wchar_t);
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!data) return false;
    void *dst = GlobalLock(data);
    if (!dst) { GlobalFree(data); return false; }
    memcpy(dst, app.activity.c_str(), bytes);
    GlobalUnlock(data);
    bool copied = false;
    if (OpenClipboard(app.window)) {
        copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, data);
        CloseClipboard();
    }
    if (!copied) GlobalFree(data);
    return copied;
}

void append_log(const std::wstring &line) {
    if (!app.activity.empty()) app.activity += L"\r\n";
    app.activity += line;
    int length = GetWindowTextLengthW(app.log);
    if (length > 60000) {
        SendMessageW(app.log, EM_SETSEL, 0, 20000);
        SendMessageW(app.log, EM_REPLACESEL, FALSE, (LPARAM)L"");
        length = GetWindowTextLengthW(app.log);
    }
    SendMessageW(app.log, EM_SETSEL, length, length);
    std::wstring out = (length ? L"\r\n" : L"") + line;
    SendMessageW(app.log, EM_REPLACESEL, FALSE, (LPARAM)out.c_str());
    update_log_scrollbar();
}

void set_status(const std::wstring &status, Tone tone, int permille) {
    app.status = status;
    app.status_tone = tone;
    app.permille = permille;
    RECT strip = {0, S(kLogTop), S(kWidth), S(kLogTop + 48)};
    InvalidateRect(app.window, &strip, FALSE);
}

/* ---- Worker jobs --------------------------------------------------------------- */

struct Worker {
    Job job;
    HWND window;
    std::wstring path;
    bool read_radio = false, keep_settings = true, setup = false;
    BluetoothAction action = BluetoothAction::Test;
    std::string usb_radio;
    k1_solar_job solar{};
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

// 0 accepts a pause, 1 means paused, 2 commits to the restart and confirmation.
bool stage_pause_requested(void *) { return InterlockedCompareExchange(&app.pause_stage, 0, 0) == 1; }
bool begin_activation(void *ctx) {
    if (InterlockedCompareExchange(&app.pause_stage, 2, 0) != 0) return false;
    PostMessageW(static_cast<Worker *>(ctx)->window, WM_APP_RESTART, 0, 0);
    return true;
}
void stage_progress(void *ctx, uint32_t done, uint32_t total) {
    if (!done) InterlockedCompareExchange(&app.pause_stage, 0, 2);
    PostMessageW(static_cast<Worker *>(ctx)->window, WM_APP_STAGE_PROGRESS, done, total);
}

// A settings notification contains an operation only. The service must
// independently pull the keyboard record before it can report a match.
void notify_service(const k1_solar_job &job,bool verified) {
    using namespace lighting;
    Command command=Command::Probe;
    if (job.action==SOLAR_FETCH) {
        if (!verified) return;
        auto current=inspect(Command::Details);
        bool matches=current.detailed && matches_record(current.info,current.cache,job.value,job.invalid);
        current.forget_details();
        if (!current.live || current.info.solar==Solar::Legacy || matches) return;
    } else if (verified) {
        command=job.action==SOLAR_WRITE ? Command::Saved : Command::Cleared;
    }
    auto service=inspect(command);
    if (service.live && service.info.solar!=Solar::Legacy)
        logger.write(K1_LOG_INFO,"Lighting service · Keyboard refresh requested.");
    else if (service.status==Status::Running && !service.live)
        logger.write(K1_LOG_INFO,"Lighting service · Refresh unavailable. Use Check Bluetooth to sync.");
}

DWORD WINAPI worker_main(void *param) {
    Worker *w = static_cast<Worker *>(param);
    lighting::DeviceLock lease;
    // Let an existing service check finish within its 20-second budget.
    // Hold the mutex through the entire update, including reboots and verification.
    if (!lease.acquire(w->job==JOB_PROBE ? 0 : 25000)) {
        const char *why="Keyboard access busy or unavailable. Wait for the service check and retry.";
        logger.write(K1_LOG_INFO,why);
        if (w->job==JOB_PROBE) PostMessageW(w->window,WM_PROBE_DEFERRED,0,0);
        else if (w->job==JOB_BLE) {
            auto result=new BluetoothResult{false,false,false,why};
            if (!PostMessageW(w->window,WM_APP_BLE_DONE,0,(LPARAM)result)) delete result;
        } else {
            auto result=new DoneResult{w->job,false,why};
            if (!PostMessageW(w->window,WM_APP_DONE,0,(LPARAM)result)) delete result;
        }
        delete w;
        return 0;
    }
    k1_hid_io hid_io = {w, worker_write, worker_read, worker_sleep, worker_now, worker_log, worker_radio_progress};
    if (w->job == JOB_BLE) {
        bool usb = w->action == BluetoothAction::Test && !w->path.empty();
        k1_bridge bridge, *observer = nullptr;
        if (usb) {
            std::string error;
            k1_probe probe = {};
            k1_bridge_init(&bridge, &hid_io);
            if (w->hid.open(w->path, error) && k1_bridge_probe(&bridge, false, &probe) == K1_OK &&
                probe.transport == K1_TRANSPORT_BT && probe.usb_power && probe.diag_protocol == 2 && !probe.updating) {
                observer = &bridge;
            } else {
                if (!error.empty()) logger.write(K1_LOG_DETAIL, error);
                if (bridge.error[0]) logger.write(K1_LOG_DETAIL, bridge.error);
                logger.write(K1_LOG_INFO, "USB check unavailable. Use BT mode with a data cable and maintenance protocol 2.");
            }
        }
        k1_stage_job stage = {app.bundle.packed, app.bundle.packed_size, w, stage_pause_requested, stage_progress};
        if (w->action == BluetoothAction::Install) {
            stage.image = app.bundle.wireless;
            stage.size = app.bundle.wireless_size;
        }
        auto *result = new BluetoothResult(run_bluetooth(w->window, w->action, hid_io, usb, observer, w->usb_radio,
                                                         &stage, begin_activation, app.bundle.keyboard + 0x3F18,
                                                         w->action==BluetoothAction::Solar ? &w->solar : nullptr));
        w->hid.close();
        const char *label = w->action == BluetoothAction::Test ? "Link test: " :
                            w->action == BluetoothAction::Solar ? "Solar settings: " :
                            w->action == BluetoothAction::Stage ? "Stage test: " :
                            w->action == BluetoothAction::Radio ? "Wireless radio: " :
                            w->action == BluetoothAction::Install ? "Wireless update: " : "RGB: ";
        logger.write(K1_LOG_INFO, label + result->message);
        lease.release();
        if (w->action==BluetoothAction::Solar) notify_service(w->solar,result->ble_ok);
        else if (result->ble_ok && (w->action==BluetoothAction::Install || w->action==BluetoothAction::Radio))
            lighting::inspect(lighting::Command::Probe);
        else if (result->ble_ok && (w->action==BluetoothAction::On || w->action==BluetoothAction::Off)) {
            auto s=lighting::inspect();
            if (s.live && s.info.generation>=10 && s.info.solar==lighting::Solar::Ready &&
                compare_versions(narrow_utf8(s.version),"0.0.4")>=0)
                lighting::inspect(lighting::Command::Probe);
        }
        if (!PostMessageW(w->window, WM_APP_BLE_DONE, 0, (LPARAM)result)) delete result;
    } else if (w->job == JOB_PROBE) {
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
                OwnerKey owner;
                const uint8_t *src = w->setup ? app.bundle.setup : app.bundle.keyboard;
                size_t size = w->setup ? app.bundle.setup_size : app.bundle.keyboard_size;
                size_t body = w->setup ? app.bundle.setup_body : app.bundle.keyboard_body;
                std::vector<uint8_t> image(src, src+size);
                if (w->setup && !owner.enroll(image.data(),image.size())) result->message = owner.error;
                else {
                    if (w->setup) logger.write(K1_LOG_INFO, "Windows signing key verified. Enrolling its public key for Bluetooth updates.");
                    result->ok = k1_dfuse_flash(&io, &target, image.data(), body, w->keep_settings,
                                                message, sizeof(message)) == K1_OK;
                    result->message = message;
                }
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
        if ((w->job==JOB_KEYBOARD || w->job==JOB_RADIO) && result->ok) {
            lease.release();
            lighting::inspect(lighting::Command::Delayed);
        }
        if (!PostMessageW(w->window, WM_APP_DONE, 0, (LPARAM)result)) delete result;
    }
    SecureZeroMemory(&w->solar,sizeof(w->solar));
    delete w;
    return 0;
}

void start_job(Job job, bool read_radio = false, const k1_solar_job *solar = nullptr) {
    auto *w = new Worker();
    if (solar) w->solar=*solar;
    w->job = job;
    w->window = app.window;
    w->path = app.kb.raw_path;
    w->read_radio = read_radio;
    w->action = app.action;
    if (job == JOB_BLE && app.radio == Radio::Known) w->usb_radio = app.radio_version;
    w->keep_settings = app.keep_settings;
    w->setup = app.setup;
    app.job = job;
    HANDLE thread = CreateThread(nullptr, 0, worker_main, w, 0, nullptr);
    if (!thread) {
        delete w;
        app.job = JOB_NONE;
        set_status(L"Cannot start a worker thread", Tone::Error, -1);
        return;
    }
    CloseHandle(thread);
    refresh();
}

/* ---- Device polling ---------------------------------------------------------- */

void scan() {
    if (app.preview || busy() || app.stage_dialog) return;
    KeyboardScan kb;
    DfuScan dfu;
    scan_keyboard(kb);
    scan_dfu(dfu);
    bool changed = kb.count != app.kb.count || kb.raw_path != app.kb.raw_path || kb.bcd != app.kb.bcd || dfu.count != app.dfu.count ||
                   dfu.driver_ok != app.dfu.driver_ok || dfu.service != app.dfu.service;
    if (dfu.count != app.dfu.count && dfu.count == 1) logger.write(K1_LOG_INFO, dfu.driver_ok ? "STM32 bootloader detected (WinUSB)"
                                                                                               : "STM32 bootloader detected; WinUSB driver not bound");
    if (app.last_bt_slot && (kb.count || dfu.count)) {
        app.last_bt_slot = 0;
        app.stage_note.clear();
        app.stage_tone = Tone::Quiet;
    }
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
            app.last_keyboard_version = app.setup ? K1_SETUP_VERSION : K1_BUNDLE_KB_VERSION;
            set_status(L"Keyboard " + widen(app.last_keyboard_version) + L" written and verified · keyboard restarting", Tone::Success, 1000);
            logger.write(K1_LOG_INFO, "Keyboard firmware " + app.last_keyboard_version + " installed");
            app.stage_note = app.setup ? L"Setup complete. Choose Radio via BT."
                                       : L"Enter DFU to set up wireless updates.";
            app.stage_tone = Tone::Info;
        } else {
            set_status(L"Radio " + widen(K1_BUNDLE_RADIO_VERSION) + L" installed and running", Tone::Success, 1000);
            app.radio_version = K1_BUNDLE_RADIO_VERSION;
            app.radio = Radio::Known;
            logger.write(K1_LOG_INFO, std::string("Radio firmware ") + K1_BUNDLE_RADIO_VERSION + " installed");
        }
    } else {
        if (r->job == JOB_KEYBOARD) {
            app.stage_note = L"USB installation incomplete. See Activity.";
            app.stage_tone = Tone::Error;
        }
        set_status(L"Failed: " + widen(r->message), Tone::Error, app.permille < 0 ? 0 : app.permille);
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
    set_status(status, Tone::Normal, permille);
}

/* ---- Commands ------------------------------------------------------------------ */

void theme_caption(HWND hwnd);
#include "dialogs.inc"
#include "service_ui.inc"
#include "solar_ui.inc"

void stage_action(BluetoothAction action = BluetoothAction::Stage) {
    if (app.preview) return;
    if (staging()) {
        if (InterlockedCompareExchange(&app.pause_stage, 1, 0) != 0) return;
        app.stage_note = L"Pausing after the current Bluetooth operation…";
        refresh();
        return;
    }
    if (!bluetooth_ready() || !app.bundle.ok || app.stage_dialog) return;
    app.stage_dialog = true;
    bool install = action == BluetoothAction::Install;
    bool radio = action == BluetoothAction::Radio;
    bool accepted = install ? dialogs::confirm_install() : radio ? dialogs::confirm_wireless_radio() : dialogs::confirm_stage();
    app.stage_dialog = false;
    if (!accepted || !bluetooth_ready()) return;
    InterlockedExchange(&app.pause_stage, 0);
    if (install || radio) app.last_bt_slot = 0;
    app.action = action;
    app.last_ble = {};
    app.stage_tone = Tone::Info;
    app.stage_receiving = false;
    app.stage_note = L"Finding the paired keyboard…";
    logger.write(K1_LOG_INFO, install ? "Starting Keyboard via BT." : radio ? "Starting Radio via BT." : "Starting Stage test.");
    set_status(L"Finding the paired keyboard", Tone::Info, -1);
    start_job(JOB_BLE);
}

void flash_keyboard(bool setup = false) {
    if (!keyboard_flash_ready() || app.stage_dialog) return;
    app.stage_dialog = true;
    bool accepted = dialogs::confirm_keyboard(setup);
    app.stage_dialog = false;
    if (!accepted || app.preview || !keyboard_flash_ready()) return;
    app.setup = setup;
    app.resume_radio = app.resume_install = app.resume_stage = false;
    app.stage_tone = Tone::Info;
    app.stage_note = setup ? L"Enrolling this Windows account. Keep USB connected." : L"USB installation in progress.";
    logger.write(K1_LOG_INFO, std::string("Flashing keyboard firmware ") + (setup ? K1_SETUP_VERSION : K1_BUNDLE_KB_VERSION)
                 + (app.keep_settings ? ", keeping settings" : ", resetting settings"));
    set_status(L"Opening bootloader", Tone::Normal, 0);
    start_job(JOB_KEYBOARD);
}

void flash_radio() {
    if (!radio_flash_ready() || !dialogs::confirm_radio() || app.preview) return;
    logger.write(K1_LOG_INFO, std::string("Flashing radio firmware ") + K1_BUNDLE_RADIO_VERSION);
    set_status(L"Entering radio maintenance mode", Tone::Normal, 0);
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

void fit_window(HWND hwnd, UINT dpi, const RECT *suggested = nullptr) {
    // Scale the client area to the current monitor without putting controls
    // under the taskbar on short displays. The frame keeps its native DPI.
    RECT frame = {};
    DWORD style = (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE), ex = (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    using Fn = BOOL(WINAPI *)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static Fn adjust = reinterpret_cast<Fn>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi")));
    if (adjust) adjust(&frame, style, FALSE, ex, dpi);
    else AdjustWindowRectEx(&frame, style, FALSE, ex);
    const int frame_w = frame.right-frame.left, frame_h = frame.bottom-frame.top;
    HMONITOR monitor = suggested ? MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST)
                                 : MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &info.rcWork, 0);
    const RECT &work = info.rcWork;
    int max_w = (work.right-work.left-frame_w)*96/kWidth;
    int max_h = (work.bottom-work.top-frame_h)*96/kHeight;
    app.dpi = (UINT)std::clamp((int)dpi, 72, std::max(72, std::min(max_w, max_h)));
    int w = S(kWidth) + frame_w, h = S(kHeight) + frame_h;
    int left = suggested ? (int)suggested->left : (work.left+work.right-w)/2;
    int top = suggested ? (int)suggested->top : (work.top+work.bottom-h)/2;
    left = std::max((int)work.left, std::min(left, (int)work.right-w));
    top = std::max((int)work.top, std::min(top, (int)work.bottom-h));
    SetWindowPos(hwnd, nullptr, left, top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

constexpr wchar_t preference_key[] = L"Software\\K1MaxManager";

[[maybe_unused]] bool saved_dark_mode() {
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, preference_key, L"DarkMode", RRF_RT_REG_DWORD,
                     nullptr, &value, &size)==ERROR_SUCCESS) return value==1;
    size=sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\K1MaxUpdater", L"DarkMode", RRF_RT_REG_DWORD,
                        nullptr, &value, &size)==ERROR_SUCCESS && value==1;
}

void theme_caption(HWND hwnd) {
    HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dwm) return;
    using Fn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    auto set = reinterpret_cast<Fn>(reinterpret_cast<void *>(GetProcAddress(dwm, "DwmSetWindowAttribute")));
    if (set) {
        BOOL on = app.dark_mode_on;
        if (FAILED(set(hwnd, 20, &on, sizeof(on)))) set(hwnd, 19, &on, sizeof(on));
        // Explicit caption colors on Windows 11. Earlier builds ignore them.
        const auto &p = colors();
        set(hwnd, 35, &p.card, sizeof(COLORREF));
        set(hwnd, 36, &p.text, sizeof(COLORREF));
    }
    FreeLibrary(dwm);
}

void apply_theme() {
    if (app.card_brush) DeleteObject(app.card_brush);
    app.card_brush = CreateSolidBrush(colors().card);
    SetWindowTheme(app.log, app.dark_mode_on ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    theme_caption(app.window);
    RedrawWindow(app.window, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
}

void select_theme(bool dark_mode) {
    if (app.dark_mode_on == dark_mode) return;
    app.dark_mode_on = dark_mode;
    apply_theme();
    if (!app.preview) {
        DWORD value = dark_mode;
        if (RegSetKeyValueW(HKEY_CURRENT_USER, preference_key, L"DarkMode", REG_DWORD, &value, sizeof(value)) != ERROR_SUCCESS)
            logger.write(K1_LOG_DETAIL, "Could not save theme preference");
    }
}

LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            app.window = hwnd;
            fit_window(hwnd, window_dpi(hwnd));
            create_fonts();
            app.solar_button = make_button(hwnd, ID_SOLAR, L"Solar settings");
            app.rescan = make_button(hwnd, ID_RESCAN, L"Rescan");
            app.help = make_button(hwnd, ID_HELP, L"Help");
            app.light_mode = make_button(hwnd, ID_LIGHT, L"Light");
            app.dark_mode = make_button(hwnd, ID_DARK, L"Dark");
            app.keep = make_button(hwnd, ID_KEEP, L"Keep settings");
            app.flash_kb = make_button(hwnd, ID_FLASH_KB, L"Flash keyboard");
            app.flash_radio = make_button(hwnd, ID_FLASH_RADIO, L"Flash radio");
            app.ble = make_button(hwnd, ID_BLE, L"Test Bluetooth");
            app.rgb_off = make_button(hwnd, ID_RGB_OFF, L"RGB off");
            app.rgb_on = make_button(hwnd, ID_RGB_ON, L"RGB on");
            app.stage_button = make_button(hwnd, ID_STAGE, L"Stage test");
            app.install = make_button(hwnd, ID_INSTALL, L"Keyboard via BT");
            app.radio_bt = make_button(hwnd, ID_RADIO_BT, L"Radio via BT");
            app.svc_manage = make_button(hwnd, ID_MANAGE, L"Manage");
            app.svc_primary = make_button(hwnd, ID_SERVICE, L"Install service");
            app.copy_log = make_button(hwnd, ID_COPY_LOG, L"Copy log");
            app.log = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                      0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)ID_LOG, GetModuleHandleW(nullptr), nullptr);
            apply_theme();
            layout_children();
            if (app.preview) return 0;
            logger.open(hwnd);
            logger.write(K1_LOG_INFO, std::string("Bundled keyboard ") + K1_BUNDLE_KB_VERSION + ", radio " + K1_BUNDLE_RADIO_VERSION);
            if (!app.bundle.ok) logger.write(K1_LOG_INFO, narrow_utf8(app.bundle.problem));
            SetTimer(hwnd, TIMER_SCAN, 1000, nullptr);
            PostMessageW(hwnd, WM_TIMER, TIMER_SCAN, 0);
            refresh();
            return 0;
        }
        case WM_DPICHANGED: {
            fit_window(hwnd, HIWORD(wp), reinterpret_cast<const RECT *>(lp));
            create_fonts();
            layout_children();
            refresh();
            return 0;
        }
        case WM_TIMER:
            if (wp == TIMER_SCAN) {
                if (!app.preview && (!app.stage_dialog || app.service_dialog || app.solar_dialog) && !busy() && !app.service_reading &&
                    GetTickCount64()>=app.service_poll) service_ui::launch(lighting::Action::Inspect);
                scan();
            }
            if (wp == TIMER_COPY) {
                KillTimer(hwnd, TIMER_COPY);
                SetWindowTextW(app.copy_log,L"Copy log");
                InvalidateRect(app.copy_log,nullptr,FALSE);
            }
            return 0;
        case WM_DEVICECHANGE:
            SetTimer(hwnd, TIMER_SCAN, 1000, nullptr);
            PostMessageW(hwnd, WM_TIMER, TIMER_SCAN, 0);
            return TRUE;
        case WM_PROBE_DEFERRED:
            app.job=JOB_NONE;
            app.last_probe=GetTickCount64();
            refresh();
            return 0;
        case WM_SERVICE_REPORT:
            service_ui::complete(reinterpret_cast<service_ui::Work *>(lp));
            return 0;
        case WM_APP_LOG: {
            auto *line = reinterpret_cast<std::wstring *>(lp);
            append_log(*line);
            delete line;
            return 0;
        }
        case WM_APP_PROGRESS:
            on_progress((int)wp, (uint32_t)((uint64_t)lp >> 32), (uint32_t)lp);
            return 0;
        case WM_K1_OPEN_BLE:
            if (app.job != JOB_BLE || app.preview || !lp) return E_ACCESSDENIED;
            return open_ble_on_ui(lp);
        case WM_K1_STEP: {
            if (!staging() || app.pause_stage) return 0;
            const unsigned done = LOWORD(lp), total = HIWORD(lp);
            std::wstring status;
            switch ((k1_update_step)wp) {
                case K1_FIND:     status = L"Finding the paired keyboard"; break;
                case K1_SERVICES: status = L"Discovering Bluetooth services"; break;
                case K1_IDENTITY: status = L"Checking keyboard identity"; break;
                case K1_WAKE:     status = L"Waking the keyboard over Bluetooth"; break;
                case K1_READY:    status = L"Checking installed firmware"; break;
                case K1_DIGEST:   status = format(L"Checking running image · %u of %u", done, total); break;
                case K1_SIGN:     status = L"Signing the update"; break;
                case K1_POWER:    status = L"Checking battery and transfer readiness"; break;
                case K1_HEADER:   status = format(L"Authorizing update · %u of %u blocks", done, total); break;
                case K1_ACCEPTED: status = L"Update authorized"; break;
                default: return 0;
            }
            // The first pass on B authorizes return to A. Its progress
            // must not hide the subsequent upload from the wired slot.
            app.stage_receiving = false;
            app.stage_note = wp == K1_WAKE ? L"Waiting for a fresh reply from the keyboard." :
                             wp == K1_POWER ? L"Checking power before writing any data." :
                             wp == K1_HEADER ? L"Sending the signed update header." :
                             L"Checking the paired keyboard…";
            set_status(status, Tone::Info, -1);
            refresh();
            return 0;
        }
        case WM_APP_RESTART:
            if (radio_installing()) {
                app.stage_receiving = false;
                app.stage_note = L"Keep power on. Bluetooth is offline.";
                set_status(L"Installing radio · waiting for reconnection", Tone::Info, -1);
                refresh();
            } else if (installing()) {
                app.stage_receiving = false;
                app.stage_note = L"Keep this BT slot selected during restart.";
                set_status(L"Reconnecting and checking the running version", Tone::Info, 995);
                refresh();
            }
            return 0;
        case WM_APP_STAGE_PROGRESS:
            if (staging() && lp > 0 && wp <= (WPARAM)lp) {
                std::wstring label = wp == (WPARAM)lp ? L"Verifying from keyboard storage" :
                    L"Received " + grouped(wp) + L" / " + grouped(lp) + L" bytes";
                // Only count metadata after the receiver accepts both signatures.
                const uint64_t header = K1_HEADER_BYTES;
                set_status(label, Tone::Info, (int)((wp+header)*990/(lp+header)));
                if (!app.pause_stage && !app.stage_receiving) {
                    app.stage_receiving = true;
                    app.stage_note = installing() ? L"Writing verified pages to Slot B." :
                                     radio_installing() ? L"Sending radio firmware to the keyboard." :
                                                          L"Test only. No installation or reboot.";
                    refresh();
                }
            }
            return 0;
        case WM_APP_BLE_DONE: {
            auto *result = reinterpret_cast<BluetoothResult *>(lp);
            if (app.action==BluetoothAction::Solar && app.solar_dialog) {
                app.job=JOB_NONE;
                app.service.forget_details();
                app.service_poll=0;
                SendMessageW(app.solar_dialog,solar_ui::finished,0,(LPARAM)result);
                SecureZeroMemory(&result->solar,sizeof(result->solar));
            } else if (staging()) {
                app.stage_note = widen(result->message);
                bool paused = app.pause_stage == 1 && !result->ble_ok;
                if (paused) app.stage_note = L"Paused. Resume when ready.";
                bool resume = !result->ble_ok && (paused || app.stage_receiving) && app.pause_stage != 2;
                app.resume_stage = app.action == BluetoothAction::Stage && resume;
                app.resume_radio = radio_installing() && resume;
                app.resume_install = installing() && resume;
                if (result->ble_ok || installing() || radio_installing()) {
                    app.last_bt_slot = result->confirmed_slot;
                    app.last_bt_radio = result->radio;
                    app.probed_path.clear();
                    app.radio_reread = true;
                }
                app.stage_tone = result->ble_ok ? Tone::Success : paused ? Tone::Warning : Tone::Error;
                set_status(result->ble_ok ? (radio_installing() ? L"Radio version verified over Bluetooth" : installing() ? L"Running version verified over Bluetooth" : L"Signature and SHA-256 verified") :
                           paused ? L"Transfer paused" : (installing() || radio_installing()) ? L"Update unconfirmed · see Activity" : L"Staging incomplete",
                           app.stage_tone, result->ble_ok ? 1000 : app.permille);
            } else app.last_ble = *result;
            delete result;
            app.job = JOB_NONE;
            if (app.close_after_ble) DestroyWindow(hwnd);
            else { refresh(); scan(); }
            return 0;
        }
        case WM_APP_PROBE:
            on_probe(reinterpret_cast<ProbeResult *>(lp));
            return 0;
        case WM_APP_DONE:
            on_done(reinterpret_cast<DoneResult *>(lp));
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case ID_SOLAR: solar_ui::show(); break;
                case ID_SERVICE: service_ui::perform(service_ui::primary()); break;
                case ID_MANAGE: service_ui::manage(); break;
                case ID_COPY_LOG:
                    SetWindowTextW(app.copy_log, copy_activity() ? L"Copied" : L"Retry copy");
                    InvalidateRect(app.copy_log,nullptr,FALSE);
                    SetTimer(hwnd, TIMER_COPY, 2000, nullptr);
                    break;
                case ID_STAGE: if (!staging() || app.action == BluetoothAction::Stage) stage_action(); break;
                case ID_RADIO_BT: if (!staging() || radio_installing()) stage_action(BluetoothAction::Radio); break;
                case ID_INSTALL:
                    if (app.dfu.count) flash_keyboard(true);
                    else if (!staging() || installing()) stage_action(BluetoothAction::Install);
                    break;
                case ID_RGB_OFF:
                case ID_RGB_ON:
                case ID_BLE:
                    if (!app.preview && bluetooth_ready()) {
                        app.action = LOWORD(wp) == ID_BLE ? BluetoothAction::Test :
                                     LOWORD(wp) == ID_RGB_ON ? BluetoothAction::On : BluetoothAction::Off;
                        app.last_ble = {};
                        start_job(JOB_BLE);
                    }
                    break;
                case ID_LIGHT: select_theme(false); break;
                case ID_DARK: select_theme(true); break;
                case ID_FLASH_KB: flash_keyboard(); break;
                case ID_FLASH_RADIO: flash_radio(); break;
                case ID_HELP: dialogs::help(); break;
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
                SetTextColor((HDC)wp, colors().secondary);
                SetBkColor((HDC)wp, colors().card);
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
            paint(dc, client, ps.rcPaint);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CLOSE:
            if (app.job==JOB_SERVICE) return 0;
            if (app.job == JOB_BLE && !app.preview) {
                if (staging()) stage_action();
                if ((installing() || radio_installing()) && app.pause_stage == 2) { dialogs::busy_notice(); return 0; }
                app.close_after_ble = true;
                refresh();
                return 0;
            }
            if (flashing()) {
                dialogs::busy_notice();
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
#ifndef K1_PREVIEW
    DWORD exit_code=0;
    if (command_line && lighting::admin_command(command_line,exit_code)) return (int)exit_code;
#endif
    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\K1MaxManager");
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(L"K1MaxManager", nullptr);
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
    app.dark_mode_on = command_line && wcsstr(command_line, L"--dark");
#else
    (void)command_line;
    app.dark_mode_on = saved_dark_mode();
#endif

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hIcon = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"K1MaxManager";
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"K1 Max Manager", WS_CLIPCHILDREN | WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                                CW_USEDEFAULT, CW_USEDEFAULT, 900, 760, nullptr, nullptr, instance, nullptr);
    if (!hwnd) return 1;
#ifdef K1_PREVIEW
    preview_state(command_line ? command_line : L"");
    if (command_line && wcsstr(command_line, L"--check")) {
        int result = check_preview() && (!wcsstr(command_line,L"--check-copy") || check_copy()) ? 0 : 1;
        DestroyWindow(hwnd);
        return result;
    }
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
    close_ble_ui();
    DeleteObject(app.card_brush);
    G::GdiplusShutdown(gdiplus);
    if (single) CloseHandle(single);
    return 0;
}
