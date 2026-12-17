// SPDX-License-Identifier: MIT
// K1 Max Manager: one window, bundled keyboard and radio images.
// Device work runs on a worker thread; this file owns the UI and the state.
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <richedit.h>
#include <shlobj.h>
#include <uxtheme.h>
#include "view.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>
#include "bundle.h"
#include "device.h"
#include "service_control.h"
#include "manager_update.h"
#include <memory>
#include "../service/solar_clock.h"
#include "owner.h"
#include "bluetooth.h"
#include "ble_discovery.h"
#include "k1core.h"
#include "resource.h"

using namespace ui;

namespace {

enum : UINT { WM_APP_LOG = WM_APP + 1, WM_APP_PROGRESS, WM_APP_PROBE, WM_APP_DONE, WM_APP_BLE_DONE, WM_APP_STAGE_PROGRESS, WM_APP_RESTART, WM_SERVICE_REPORT, WM_PROBE_DEFERRED };
enum { ID_FLASH_KB = 100, ID_FLASH_RADIO, ID_KEEP, ID_HELP, ID_RESCAN, ID_LOG, ID_THEME, ID_BANNER, ID_CONFIRM, ID_BLE, ID_RGB_OFF, ID_RGB_ON, ID_STAGE, ID_INSTALL, ID_RADIO_BT, ID_COPY_LOG, ID_SERVICE, ID_MANAGE, ID_SOLAR, ID_TIMEOUTS, ID_SETTINGS_READ, ID_SETTINGS_SAVE, ID_SOLAR_CLEAR, ID_DEFAULTS, ID_UPDATES, ID_AUTOMATIC, ID_REOPEN, ID_IGNORE, ID_CHECK_APP, ID_APPLY_APP, ID_SVC_FIRST=400, ID_SVC_LAST=409 };
enum { TIMER_SCAN = 1, TIMER_COPY, TIMER_UPDATE, TIMER_HOURLY };
enum Job { JOB_NONE, JOB_PROBE, JOB_KEYBOARD, JOB_RADIO, JOB_BLE, JOB_SERVICE };
enum Stage { STAGE_ERASE, STAGE_WRITE, STAGE_VERIFY, STAGE_TRANSFER };
// Which row or panel an operation's messages belong to.
enum class NoteFor { Keyboard, Radio, Link };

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

// The interface's own fonts, from resources. Windows' fonts stand in if any
// of them fails to load.
bool load_fonts() {
    bool loaded = true;
    for (int id : {IDR_FONT_REGULAR, IDR_FONT_MEDIUM, IDR_FONT_SEMIBOLD, IDR_FONT_MONO}) {
        const uint8_t *data = nullptr;
        size_t size = 0;
        DWORD added = 0;
        if (!resource(id, &data, &size) ||
            !AddFontMemResourceEx(const_cast<uint8_t *>(data), (DWORD)size, nullptr, &added) || !added)
            loaded = false;
    }
    return loaded;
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
    HWND updates = nullptr;
    bool auto_update = true, reopen_update = false, checking_app = false, stopping_check = false;
    HWND timeout_button = nullptr, timeout_dialog = nullptr;
    HWND solar_button = nullptr, solar_dialog = nullptr, service_dialog = nullptr;
    HWND copy_log = nullptr, svc_primary = nullptr, svc_manage = nullptr;
    HWND theme_button = nullptr, banner_button = nullptr, tooltips = nullptr;
    lighting::Snapshot service;
    bool service_reading = false;
    unsigned service_serial = 0;
    ULONGLONG service_poll = 0;
    std::wstring activity;
    HWND ble = nullptr, rgb_off = nullptr, rgb_on = nullptr;
    BluetoothAction action = BluetoothAction::Test;
    BluetoothResult last_ble;
    HWND stage_button = nullptr, install = nullptr, radio_bt = nullptr;
    volatile LONG pause_stage = 0;
    bool stage_dialog = false, resume_stage = false, resume_radio = false, resume_install = false, stage_receiving = false;
    std::wstring stage_note;
    Tone stage_tone = Tone::Quiet;
    NoteFor note_for = NoteFor::Link;
    bool close_after_ble = false, setup = false;
    BluetoothVersions last_bt;
    ble::VersionScan version_scan;
    UINT dpi = 96;
    bool dark_mode_on = false;
    // What the window draws with, and where it put everything.
    ui::Fonts fonts;
    HBRUSH bg_brush = nullptr, sub_brush = nullptr;
    HICON mark = nullptr;
    bool own_fonts = false, rich_log = false, active = true;
    ui::Caption caption;
    ui::Layout layout;
    ui::Row rows[3];
    ui::Banner banner;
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
    if (!app.kb.count && !app.dfu.count) return app.last_bt.keyboard;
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

bool keyboard_flash_ready() { return !busy() && app.bundle.ok && app.dfu.count == 1 && app.dfu.driver_ok; }

bool radio_flash_ready() {
    return !busy() && app.bundle.ok && app.kb.count == 1 && app.dfu.count == 0 && app.probed && app.probe_ok &&
           app.probe.bridge && app.probe.transport == K1_TRANSPORT_BT && app.probe.usb_power && app.probe.diag_protocol == 2;
}

#include "frame.inc"
#include "view.inc"

bool bluetooth_ready() { return !busy() && !app.dfu.count && app.kb.count <= 1; }

/* ---- Button labels and states ------------------------------------------------ */

void set_label(HWND button, const wchar_t *label) {
    if (window_text(button) != label) SetWindowTextW(button, label);
}

// Tooltips name the buttons that show only an icon.
void tooltip(UINT message, HWND button, const wchar_t *label) {
    if (!app.tooltips) return;
    TOOLINFOW tool = {};
    tool.cbSize = sizeof(tool);
    tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    tool.hwnd = app.window;
    tool.uId = (UINT_PTR)button;
    tool.lpszText = const_cast<wchar_t *>(label);
    SendMessageW(app.tooltips, message, 0, (LPARAM)&tool);
}

void label_buttons() {
    set_label(app.install, app.dfu.count ? L"Set up via USB" : installing() ? (app.pause_stage == 2 ? L"Restarting…" : L"Pause")
                           : app.resume_install ? L"Resume"
                           : bluetooth_updatable() && older(keyboard_version(), K1_BUNDLE_KB_VERSION) ? L"Update" : L"Bluetooth");
    set_label(app.radio_bt, radio_installing() ? (app.pause_stage == 2 ? L"Installing…" : L"Pause")
                            : app.resume_radio ? L"Resume" : radio_update_ready() ? L"Update" : L"Bluetooth");
    const lighting::Action action = service_ui::primary();
    set_label(app.svc_primary, action == lighting::Action::Install ? L"Install" : action == lighting::Action::Update ? L"Update"
                               : action == lighting::Action::Start ? L"Start" : L"Check");
    set_label(app.stage_button, staging() && app.action == BluetoothAction::Stage ? L"Pause test"
                                : app.resume_stage ? L"Resume test" : L"Stage test");
    const wchar_t *theme = app.dark_mode_on ? L"Switch to light mode" : L"Switch to dark mode";
    if (window_text(app.theme_button) != theme) {
        SetWindowTextW(app.theme_button, theme);
        tooltip(TTM_UPDATETIPTEXTW, app.theme_button, theme);
    }
}

void refresh() {
    label_buttons();
    relayout();
    // A quick background probe is no reason to grey the buttons out.
    EnableWindow(app.updates, !app.stopping_check && (app.checking_app || !busy()));
    if (app.job != JOB_PROBE) {
        EnableWindow(app.flash_kb, keyboard_flash_ready());
        EnableWindow(app.flash_radio, radio_flash_ready());
        EnableWindow(app.keep, !busy());
        EnableWindow(app.solar_button, bluetooth_ready());
        EnableWindow(app.timeout_button, bluetooth_ready());
        EnableWindow(app.rescan, !flashing() && app.job != JOB_BLE && app.job != JOB_SERVICE);
        const lighting::Action action = service_ui::primary();
        const bool available = !busy() && (service_ui::installed() || app.service.status == lighting::Status::Absent);
        EnableWindow(app.svc_primary, available && (action != lighting::Action::Probe ||
                     (app.service.live && app.service.info.state != lighting::State::Checking)));
        EnableWindow(app.svc_manage, !busy() && service_ui::installed());
        const bool test = staging() && app.action == BluetoothAction::Stage;
        EnableWindow(app.stage_button, test ? !app.pause_stage : app.bundle.ok && bluetooth_ready());
        EnableWindow(app.radio_bt, radio_installing() ? !app.pause_stage : app.bundle.ok && bluetooth_ready());
        EnableWindow(app.install, app.dfu.count ? keyboard_flash_ready() :
                                  installing() ? !app.pause_stage : app.bundle.ok && bluetooth_ready());
        for (HWND w : {app.ble, app.rgb_off, app.rgb_on}) EnableWindow(w, bluetooth_ready());
        // The banner's button stands in for one in the table.
        const HWND target = app.banner.command == ID_INSTALL ? app.install
                          : app.banner.command == ID_RADIO_BT ? app.radio_bt : app.svc_primary;
        EnableWindow(app.banner_button, app.banner.command && IsWindowEnabled(target));
    }
    InvalidateRect(app.window, nullptr, FALSE);
    for (HWND w = GetWindow(app.window, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
        if (w != app.log) InvalidateRect(w, nullptr, FALSE);
}

/* ---- Activity log ------------------------------------------------------------- */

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

// Timestamps are muted; only the RichEdit control can show that.
bool stamped(const std::wstring &line) { return line.size() >= 8 && line[2] == L':' && line[5] == L':'; }

void log_color(COLORREF color) {
    CHARFORMAT2W look = {};
    look.cbSize = sizeof(look);
    look.dwMask = CFM_COLOR;
    look.crTextColor = color;
    SendMessageW(app.log, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&look);
}

void log_insert(const std::wstring &copy, COLORREF color) {
    if (app.rich_log) log_color(color);
    SendMessageW(app.log, EM_REPLACESEL, FALSE, (LPARAM)copy.c_str());
}

void update_log_scrollbar() {
    HDC dc = GetDC(app.log);
    HGDIOBJ old = SelectObject(dc, app.fonts.mono);
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(app.log, dc);
    RECT client;
    GetClientRect(app.log, &client);
    ShowScrollBar(app.log, SB_VERT, SendMessageW(app.log, EM_GETLINECOUNT, 0, 0) * tm.tmHeight > client.bottom);
}

void append_log(const std::wstring &line) {
    if (!app.activity.empty()) app.activity += L"\r\n";
    app.activity += line;
    if (GetWindowTextLengthW(app.log) > 60000) {
        // Drop whole lines from the top.
        const LRESULT row = SendMessageW(app.log, EM_LINEFROMCHAR, 20000, 0);
        SendMessageW(app.log, EM_SETSEL, 0, SendMessageW(app.log, EM_LINEINDEX, row + 1, 0));
        SendMessageW(app.log, EM_REPLACESEL, FALSE, (LPARAM)L"");
    }
    SendMessageW(app.log, EM_SETSEL, 0x7FFFFFFF, 0x7FFFFFFF);
    if (GetWindowTextLengthW(app.log)) log_insert(L"\r\n", colors().secondary);
    const size_t stamp = stamped(line) ? 8 : 0;
    if (stamp) log_insert(line.substr(0, stamp), colors().muted);
    log_insert(line.substr(stamp), colors().secondary);
    if (app.rich_log) SendMessageW(app.log, WM_VSCROLL, SB_BOTTOM, 0);
    else update_log_scrollbar();
}

// Recolor after a theme or font change, keeping the selection and position.
void color_log() {
    if (!app.rich_log) return;
    CHARRANGE selection = {};
    POINT scroll = {};
    SendMessageW(app.log, EM_EXGETSEL, 0, (LPARAM)&selection);
    SendMessageW(app.log, EM_GETSCROLLPOS, 0, (LPARAM)&scroll);
    SendMessageW(app.log, WM_SETREDRAW, FALSE, 0);
    SendMessageW(app.log, EM_SETSEL, 0, -1);
    log_color(colors().secondary);
    const LRESULT lines = SendMessageW(app.log, EM_GETLINECOUNT, 0, 0);
    for (LRESULT i = 0; i < lines; ++i) {
        const LONG at = (LONG)SendMessageW(app.log, EM_LINEINDEX, i, 0);
        wchar_t start[9] = {};
        TEXTRANGEW range = {{at, at + 8}, start};
        SendMessageW(app.log, EM_GETTEXTRANGE, 0, (LPARAM)&range);
        if (!stamped(start)) continue;
        SendMessageW(app.log, EM_SETSEL, at, at + 8);
        log_color(colors().muted);
    }
    SendMessageW(app.log, EM_EXSETSEL, 0, (LPARAM)&selection);
    SendMessageW(app.log, EM_SETSCROLLPOS, 0, (LPARAM)&scroll);
    SendMessageW(app.log, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(app.log, nullptr, TRUE);
}

// The log takes its font from the window, with 20 unit lines in RichEdit.
void style_log() {
    SendMessageW(app.log, WM_SETFONT, (WPARAM)app.fonts.mono, TRUE);
    if (!app.rich_log) {
        SendMessageW(app.log, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELONG(0, S(4)));
        update_log_scrollbar();
        return;
    }
    // Line spacing is in twips, which the control converts at the system DPI.
    HDC dc = GetDC(app.log);
    const int system_dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(app.log, dc);
    PARAFORMAT2 spacing = {};
    spacing.cbSize = sizeof(spacing);
    spacing.dwMask = PFM_LINESPACING;
    spacing.bLineSpacingRule = 4; // Exact.
    spacing.dyLineSpacing = MulDiv(S(20), 1440, system_dpi ? system_dpi : 96);
    SendMessageW(app.log, EM_SETSEL, 0, -1);
    SendMessageW(app.log, EM_SETPARAFORMAT, 0, (LPARAM)&spacing);
    SendMessageW(app.log, EM_SETSEL, 0x7FFFFFFF, 0x7FFFFFFF);
    color_log();
}

// A RichEdit control can color the timestamps; plain EDIT stands in without it.
HWND make_log(HWND parent) {
    const DWORD style = WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL;
    const HMENU id = (HMENU)(INT_PTR)ID_LOG;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    HWND log = nullptr;
    if (LoadLibraryExW(L"msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
        log = CreateWindowExW(0, MSFTEDIT_CLASS, L"", style, 0, 0, 10, 10, parent, id, instance, nullptr);
    app.rich_log = log != nullptr;
    if (!log) log = CreateWindowExW(0, L"EDIT", L"", style, 0, 0, 10, 10, parent, id, instance, nullptr);
    if (app.rich_log) {
        SendMessageW(log, EM_EXLIMITTEXT, 0, 1 << 20);
        // Keep the log's own font for every character.
        SendMessageW(log, EM_SETLANGOPTIONS, 0, SendMessageW(log, EM_GETLANGOPTIONS, 0, 0) & ~(LRESULT)IMF_AUTOFONT);
    } else {
        SendMessageW(log, EM_SETLIMITTEXT, 1 << 20, 0);
    }
    return log;
}

void set_status(const std::wstring &status, Tone tone, int permille) {
    app.status = status;
    app.status_tone = tone;
    app.permille = permille;
    RECT client;
    GetClientRect(app.window, &client);
    RECT header = {0, app.layout.activity.top, client.right, app.layout.log.top};
    InvalidateRect(app.window, &header, FALSE);
}

/* ---- Worker jobs --------------------------------------------------------------- */

struct Worker {
    Job job;
    HWND window;
    std::wstring path;
    bool read_radio = false, keep_settings = true, setup = false;
    BluetoothAction action = BluetoothAction::Test;
    std::string usb_radio;
    k1_settings_job settings{};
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
void notify_service(const k1_settings_job &job,bool verified) {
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
        logger.write(K1_LOG_INFO,"Lighting service · Refresh unavailable. Use Check to sync.");
}

DWORD WINAPI worker_main(void *param) {
    Worker *w = static_cast<Worker *>(param);
    lighting::DeviceLock lease;
    // Let an existing service check finish within its 20-second budget.
    // Hold the mutex through the entire update, including reboots and verification.
    const bool versions = w->job == JOB_BLE && w->action == BluetoothAction::Versions;
    if (!lease.acquire(w->job==JOB_PROBE ? 0 : versions ? 3000 : 25000)) {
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
                                                         &stage, begin_activation, app.bundle.ok ? app.bundle.keyboard + 0x3F18 : nullptr,
                                                         (w->action==BluetoothAction::Solar || w->action==BluetoothAction::Timeouts) ? &w->settings : nullptr));
        w->hid.close();
        const char *label = versions ? "Bluetooth versions: " :
                            w->action == BluetoothAction::Test ? "Link test: " :
                            w->action == BluetoothAction::Timeouts ? "Idle timeouts: " :
                            w->action == BluetoothAction::Solar ? "Solar settings: " :
                            w->action == BluetoothAction::Stage ? "Stage test: " :
                            w->action == BluetoothAction::Radio ? "Wireless radio: " :
                            w->action == BluetoothAction::Install ? "Wireless update: " : "RGB: ";
        logger.write(K1_LOG_INFO, label + result->message);
        lease.release();
        if (w->action==BluetoothAction::Solar) notify_service(w->settings,result->ble_ok);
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
    SecureZeroMemory(&w->settings,sizeof(w->settings));
    delete w;
    return 0;
}

void start_job(Job job, bool read_radio = false, const k1_settings_job *settings = nullptr) {
    auto *w = new Worker();
    if (settings) w->settings=*settings;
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
    const bool check_versions = app.version_scan.take(kb.count, dfu.count);
    if (!app.last_bt.radio.empty() && (kb.count || dfu.count || check_versions)) {
        app.last_bt = {};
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
    if (check_versions) {
        app.radio_version.clear();
        app.action = BluetoothAction::Versions;
        InterlockedExchange(&app.pause_stage, 0);
        start_job(JOB_BLE);
    } else if (changed) refresh();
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
            app.stage_note = app.setup ? L"Setup complete. Update the radio next, with Bluetooth in its row."
                                       : L"Enter DFU to set up wireless updates.";
            app.stage_tone = Tone::Info;
            app.note_for = NoteFor::Keyboard;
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
            app.note_for = NoteFor::Keyboard;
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

#include "dialogs.inc"
#include "service_ui.inc"
#include "settings_ui.inc"

// Where a Bluetooth operation's messages belong.
NoteFor note_target(BluetoothAction action) {
    return action == BluetoothAction::Radio ? NoteFor::Radio :
           action == BluetoothAction::Install ? NoteFor::Keyboard : NoteFor::Link;
}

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
    if (install || radio) app.last_bt = {};
    app.action = action;
    app.last_ble = {};
    app.stage_tone = Tone::Info;
    app.stage_receiving = false;
    app.stage_note = L"Finding the paired keyboard…";
    app.note_for = note_target(action);
    logger.write(K1_LOG_INFO, install ? "Starting Bluetooth keyboard update." :
                              radio ? "Starting Bluetooth radio update." : "Starting Stage test.");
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
    app.note_for = NoteFor::Keyboard;
    logger.write(K1_LOG_INFO, std::string("Flashing keyboard firmware ") + (setup ? K1_SETUP_VERSION : K1_BUNDLE_KB_VERSION)
                 + (app.keep_settings ? ", keeping settings" : ", resetting settings"));
    set_status(L"Opening bootloader", Tone::Normal, 0);
    start_job(JOB_KEYBOARD);
}

void flash_radio() {
    if (!radio_flash_ready() || !dialogs::confirm_radio() || app.preview) return;
    if (app.note_for == NoteFor::Radio) app.stage_note.clear(); // An earlier wireless result no longer applies.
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

// What Windows adds around the client area at a monitor's DPI. The title
// bar is painted inside it.
RECT window_frame(HWND hwnd, UINT dpi) {
    RECT frame = {};
    DWORD style = (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE), ex = (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    using Fn = BOOL(WINAPI *)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static Fn adjust = reinterpret_cast<Fn>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi")));
    if (adjust) adjust(&frame, style, FALSE, ex, dpi);
    else AdjustWindowRectEx(&frame, style, FALSE, ex);
    frame.top = 0;
    return frame;
}

RECT work_area(HWND hwnd, const RECT *suggested = nullptr) {
    HMONITOR monitor = suggested ? MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST)
                                 : MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &info.rcWork, 0);
    return info.rcWork;
}

void fit_window(HWND hwnd, UINT dpi, const RECT *suggested = nullptr) {
    // Scale the client area to the current monitor without putting controls
    // under the taskbar on short displays. The frame keeps its native DPI.
    const RECT frame = window_frame(hwnd, dpi);
    const int frame_w = frame.right-frame.left, frame_h = frame.bottom;
    const RECT work = work_area(hwnd, suggested);
    int max_w = (work.right-work.left-frame_w)*96/kWidth;
    int max_h = (work.bottom-work.top-frame_h)*96/kHeight;
    app.dpi = (UINT)std::clamp((int)dpi, 72, std::max(72, std::min(max_w, max_h)));
    if (suggested && IsZoomed(hwnd)) {
        SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                     suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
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

#include "manager_ui.inc"

void apply_theme() {
    if (app.bg_brush) DeleteObject(app.bg_brush);
    if (app.sub_brush) DeleteObject(app.sub_brush);
    app.bg_brush = CreateSolidBrush(colors().bg);
    app.sub_brush = CreateSolidBrush(colors().sub);
    const wchar_t *scheme = app.dark_mode_on ? L"DarkMode_Explorer" : L"Explorer";
    SetWindowTheme(app.log, scheme, nullptr);
    if (app.tooltips) SetWindowTheme(app.tooltips, scheme, nullptr);
    if (app.rich_log) SendMessageW(app.log, EM_SETBKGNDCOLOR, 0, colors().sub);
    color_log();
    frame::theme(app.window);
    RedrawWindow(app.window, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
}

void select_theme(bool dark_mode) {
    if (app.dark_mode_on == dark_mode) return;
    app.dark_mode_on = dark_mode;
    apply_theme();
    label_buttons();
    if (!app.preview) {
        DWORD value = dark_mode;
        if (RegSetKeyValueW(HKEY_CURRENT_USER, preference_key, L"DarkMode", REG_DWORD, &value, sizeof(value)) != ERROR_SUCCESS)
            logger.write(K1_LOG_DETAIL, "Could not save theme preference");
    }
}

void create_tooltips(HWND parent) {
    app.tooltips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
                                   CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, parent, nullptr,
                                   GetModuleHandleW(nullptr), nullptr);
    tooltip(TTM_ADDTOOLW, app.rescan, L"Rescan");
    tooltip(TTM_ADDTOOLW, app.help, L"Help");
    tooltip(TTM_ADDTOOLW, app.theme_button, L"");
}

LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            app.window = hwnd;
            fit_window(hwnd, window_dpi(hwnd));
            create_fonts();
            app.updates = make_button(hwnd, ID_UPDATES, L"App updates");
            app.timeout_button = make_button(hwnd, ID_TIMEOUTS, L"Timeouts");
            app.solar_button = make_button(hwnd, ID_SOLAR, L"Solar settings");
            app.rescan = make_button(hwnd, ID_RESCAN, L"Rescan");
            app.help = make_button(hwnd, ID_HELP, L"Help");
            app.theme_button = make_button(hwnd, ID_THEME, L"");
            app.banner_button = make_button(hwnd, ID_BANNER, L"");
            app.flash_kb = make_button(hwnd, ID_FLASH_KB, L"Flash by USB");
            app.install = make_button(hwnd, ID_INSTALL, L"Bluetooth");
            app.flash_radio = make_button(hwnd, ID_FLASH_RADIO, L"Flash by USB");
            app.radio_bt = make_button(hwnd, ID_RADIO_BT, L"Bluetooth");
            app.svc_manage = make_button(hwnd, ID_MANAGE, L"Manage");
            app.svc_primary = make_button(hwnd, ID_SERVICE, L"Install");
            app.keep = make_button(hwnd, ID_KEEP, L"Keep settings");
            app.rgb_off = make_button(hwnd, ID_RGB_OFF, L"RGB off");
            app.rgb_on = make_button(hwnd, ID_RGB_ON, L"RGB on");
            app.ble = make_button(hwnd, ID_BLE, L"Test link");
            app.stage_button = make_button(hwnd, ID_STAGE, L"Stage test");
            app.copy_log = make_button(hwnd, ID_COPY_LOG, L"Copy log");
            app.log = make_log(hwnd);
            create_tooltips(hwnd);
            style_log();
            apply_theme();
            frame::recalculate(hwnd);
            refresh();
            if (app.preview) return 0;
            logger.open(hwnd);
            logger.write(K1_LOG_INFO, std::string("Bundled keyboard ") + K1_BUNDLE_KB_VERSION + ", radio " + K1_BUNDLE_RADIO_VERSION);
            if (!app.bundle.ok) logger.write(K1_LOG_INFO, narrow_utf8(app.bundle.problem));
            SetTimer(hwnd, TIMER_SCAN, 1000, nullptr);
            PostMessageW(hwnd, WM_TIMER, TIMER_SCAN, 0);
            return 0;
        }
        case WM_NCCALCSIZE:
            return frame::nccalcsize(hwnd, wp, lp);
        case WM_NCHITTEST:
            return frame::hit_test(hwnd, lp, app.layout.chrome);
        case WM_NCACTIVATE: {
            app.active = wp != FALSE;
            RECT client;
            GetClientRect(hwnd, &client);
            const RECT title = {0, 0, client.right, app.layout.chrome.height};
            InvalidateRect(hwnd, &title, FALSE);
            return DefWindowProcW(hwnd, msg, wp, -1); // No classic caption over the painted one.
        }
        case WM_NCMOUSEMOVE:
        case WM_NCMOUSELEAVE:
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
        case WM_NCLBUTTONUP: {
            LRESULT result = 0;
            if (frame::button_message(hwnd, app.caption, app.layout.chrome, msg, wp, result)) return result;
            break;
        }
        case WM_GETMINMAXINFO: {
            if (!app.window) break;
            // Never smaller than the design, unless the screen is.
            auto *info = reinterpret_cast<MINMAXINFO *>(lp);
            const RECT frame = window_frame(hwnd, window_dpi(hwnd));
            const RECT work = work_area(hwnd);
            info->ptMinTrackSize.x = std::min<LONG>(S(kWidth) + frame.right - frame.left, work.right - work.left);
            info->ptMinTrackSize.y = std::min<LONG>(S(kHeight) + frame.bottom, work.bottom - work.top);
            return 0;
        }
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED && app.log) {
                app.caption = {};
                relayout();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_DPICHANGED: {
            fit_window(hwnd, HIWORD(wp), reinterpret_cast<const RECT *>(lp));
            create_fonts();
            style_log();
            refresh();
            return 0;
        }
        case WM_TIMER:
            if (wp == TIMER_UPDATE) manager_ui::poll();
            if (wp == TIMER_HOURLY && app.auto_update) manager_ui::start(true);
            if (wp == TIMER_SCAN) {
                manager_ui::prompt();
                if (!app.preview && (!app.stage_dialog || app.service_dialog || app.solar_dialog) && !busy() && !app.service_reading &&
                    GetTickCount64()>=app.service_poll) service_ui::launch(lighting::Action::Inspect);
                scan();
            }
            if (wp == TIMER_COPY) {
                KillTimer(hwnd, TIMER_COPY);
                set_label(app.copy_log, L"Copy log");
                refresh();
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
            app.note_for = note_target(app.action);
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
            app.note_for = note_target(app.action);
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
                    app.note_for = note_target(app.action);
                    app.stage_note = installing() ? L"Writing verified pages to Slot B." :
                                     radio_installing() ? L"Sending radio firmware to the keyboard." :
                                                          L"Test only. No installation or reboot.";
                    refresh();
                }
            }
            return 0;
        case WM_APP_BLE_DONE: {
            auto *result = reinterpret_cast<BluetoothResult *>(lp);
            if (app.action == BluetoothAction::Versions) {
                app.last_bt = result->versions;
            } else if (app.action==BluetoothAction::Timeouts && app.timeout_dialog) {
                app.job=JOB_NONE;
                SendMessageW(app.timeout_dialog,settings_ui::finished,0,(LPARAM)result);
            } else if (app.action==BluetoothAction::Solar && app.solar_dialog) {
                app.job=JOB_NONE;
                app.service.forget_details();
                app.service_poll=0;
                SendMessageW(app.solar_dialog,settings_ui::finished,0,(LPARAM)result);
                SecureZeroMemory(&result->settings,sizeof(result->settings));
            } else if (staging()) {
                app.stage_note = widen(result->message);
                app.note_for = note_target(app.action);
                bool paused = app.pause_stage == 1 && !result->ble_ok;
                if (paused) app.stage_note = L"Paused. Resume when ready.";
                bool resume = !result->ble_ok && (paused || app.stage_receiving) && app.pause_stage != 2;
                app.resume_stage = app.action == BluetoothAction::Stage && resume;
                app.resume_radio = radio_installing() && resume;
                app.resume_install = installing() && resume;
                if (result->ble_ok || installing() || radio_installing()) {
                    app.last_bt = result->versions;
                    app.probed_path.clear();
                    app.radio_reread = true;
                }
                app.stage_tone = result->ble_ok ? Tone::Success : paused ? Tone::Warning : Tone::Error;
                set_status(result->ble_ok ? (radio_installing() ? L"Radio version verified over Bluetooth" : installing() ? L"Running version verified over Bluetooth" : L"Signature and SHA-256 verified") :
                           paused ? L"Transfer paused" : (installing() || radio_installing()) ? L"Update unconfirmed · see the log" : L"Staging incomplete",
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
        case WM_COMMAND: {
            // Owner-drawn buttons also report double clicks; each click acts once.
            if (HIWORD(wp) != BN_CLICKED) return 0;
            const UINT id = LOWORD(wp) == ID_BANNER ? app.banner.command : LOWORD(wp);
            switch (id) {
                case ID_UPDATES: manager_ui::click(); break;
                case ID_TIMEOUTS: settings_ui::show(true); break;
                case ID_SOLAR: settings_ui::show(false); break;
                case ID_SERVICE: service_ui::perform(service_ui::primary()); break;
                case ID_MANAGE: service_ui::manage(); break;
                case ID_COPY_LOG:
                    set_label(app.copy_log, copy_activity() ? L"Copied" : L"Retry copy");
                    refresh();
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
                        app.action = id == ID_BLE ? BluetoothAction::Test :
                                     id == ID_RGB_ON ? BluetoothAction::On : BluetoothAction::Off;
                        app.last_ble = {};
                        start_job(JOB_BLE);
                    }
                    break;
                case ID_THEME: select_theme(!app.dark_mode_on); break;
                case ID_FLASH_KB: flash_keyboard(); break;
                case ID_FLASH_RADIO: flash_radio(); break;
                case ID_HELP: dialogs::help(); break;
                case ID_KEEP:
                    app.keep_settings = !app.keep_settings;
                    refresh();
                    break;
                case ID_RESCAN:
                    app.version_scan.pending = true;
                    app.radio_reread = true;
                    if (app.radio == Radio::Failed) app.radio = Radio::Unknown;
                    logger.write(K1_LOG_DETAIL, "Rescan");
                    scan();
                    break;
            }
            return 0;
        }
        case WM_DRAWITEM:
            draw_button(reinterpret_cast<DRAWITEMSTRUCT *>(lp));
            return TRUE;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
            if ((HWND)lp == app.log) {
                SetTextColor((HDC)wp, colors().secondary);
                SetBkColor((HDC)wp, colors().sub);
                return (LRESULT)app.sub_brush;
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
            if (app.job==JOB_SERVICE || manager_ui::applying) return 0;
            if (app.job == JOB_BLE && !app.preview) {
                if (app.action == BluetoothAction::Versions) InterlockedExchange(&app.pause_stage, 1);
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
            manager_ui::shutdown();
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
    if (manager::command(command_line,exit_code)) return (int)exit_code;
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
    controls.dwICC = ICC_STANDARD_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&controls);
    G::GdiplusStartupInput gdiplus_input;
    ULONG_PTR gdiplus = 0;
    G::GdiplusStartup(&gdiplus, &gdiplus_input, nullptr);
    app.bundle = load_bundle();
    app.own_fonts = load_fonts();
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
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"K1 Max Manager", WS_CLIPCHILDREN | WS_OVERLAPPEDWINDOW,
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
#ifdef K1_PREVIEW
    preview_open(command_line ? command_line : L"");
#else
    manager_ui::startup(command_line);
#endif
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    close_ble_ui();
    DeleteObject(app.bg_brush);
    DeleteObject(app.sub_brush);
    G::GdiplusShutdown(gdiplus);
    if (single) CloseHandle(single);
    return 0;
}
