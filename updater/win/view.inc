// SPDX-License-Identifier: MIT
// The main window: title bar, component table, wireless panels and activity.

/* ---- Fonts and text ----------------------------------------------------------- */

HFONT make_font(float px, int weight, const wchar_t *face) {
    return CreateFontW(-(int)std::lround(px * app.dpi / 96.f), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}

void create_fonts() {
    Fonts &f = app.fonts;
    for (HFONT *font : {&f.title, &f.slash, &f.body, &f.small, &f.caption, &f.medium, &f.button, &f.name, &f.version,
                        &f.heading, &f.dialog, &f.large, &f.value, &f.field, &f.mono, &f.detail, &f.tag})
        if (*font) DeleteObject(*font);
    // The bundled fonts; Windows' own if they could not be loaded.
    const wchar_t *regular = app.own_fonts ? L"K1 Sans" : L"Segoe UI";
    const wchar_t *medium = app.own_fonts ? L"K1 Sans Medium" : L"Segoe UI";
    const wchar_t *bold = app.own_fonts ? L"K1 Sans SemiBold" : L"Segoe UI Semibold";
    const wchar_t *mono = app.own_fonts ? L"K1 Mono" : L"Consolas";
    f.title = make_font(13, 600, bold);
    f.slash = make_font(16, 400, regular);
    f.body = make_font(13, 400, regular);
    f.small = make_font(12, 400, regular);
    f.caption = make_font(11, 400, regular);
    f.medium = make_font(12, 500, medium);
    f.button = make_font(12.5f, 500, medium);
    f.name = make_font(13.5f, 600, bold);
    f.version = make_font(17, 600, bold);
    f.heading = make_font(13, 600, bold);
    f.dialog = make_font(17, 600, bold);
    f.large = make_font(19, 600, bold);
    f.value = make_font(15, 600, bold);
    f.field = make_font(14, 400, regular);
    f.mono = make_font(12, 400, mono);
    f.detail = make_font(11.5f, 400, mono);
    f.tag = make_font(11, 400, mono);
    if (app.mark) DestroyIcon(app.mark);
    app.mark = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, S(18), S(18), 0);
}

void text(HDC dc, HFONT font, COLORREF color, const std::wstring &s, RECT r, UINT flags) {
    SelectObject(dc, font);
    SetTextColor(dc, color);
    DrawTextW(dc, s.c_str(), (int)s.size(), &r, flags | DT_NOPREFIX);
}

int text_width(HDC dc, HFONT font, const std::wstring &s) {
    HGDIOBJ old = SelectObject(dc, font);
    SIZE size = {};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &size);
    SelectObject(dc, old);
    return size.cx;
}

constexpr UINT left_text = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;
constexpr UINT right_text = DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;
constexpr UINT center_text = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;

std::wstring window_text(HWND hwnd) {
    wchar_t buffer[96] = {};
    GetWindowTextW(hwnd, buffer, 96);
    return buffer;
}

int hairline() { return std::max(1, S(1)); }

// Logical coordinates to client pixels.
RECT area(int left, int top, int right, int bottom) { return {S(left), S(top), S(right), S(bottom)}; }

/* ---- Rows ---------------------------------------------------------------------- */

std::wstring image_summary(size_t size, const char *sha) {
    return grouped(size) + L" B · " + widen(std::string(sha, 8));
}

bool older(const std::string &installed, const char *bundled) { return compare_versions(installed, bundled) == -1; }

// Both transports can identify a running slot. The updater separately
// checks enrollment and the signing key before attempting an install.
bool bluetooth_updatable() {
    const bool slot = app.kb.count == 1 ? app.probed && app.probe_ok && app.probe.boot_slot :
                      !app.kb.count && !app.dfu.count && app.last_bt.slot;
    return slot && compare_versions(keyboard_version(), "0.0.5") >= 0;
}

bool checking_versions() { return app.job == JOB_BLE && app.action == BluetoothAction::Versions; }

void bluetooth_version(Row &row, const std::string &version, const char *bundled) {
    row.caption = L"Last BT check";
    row.installed = widen(version);
    int cmp = compare_versions(version, bundled);
    row.state = cmp == 0 ? L"Up to date" : cmp > 0 ? L"Newer" : L"Update available";
    row.tone = cmp == 0 ? Tone::Success : cmp > 0 ? Tone::Info : Tone::Warning;
    row.outdated = cmp == -1;
}

std::wstring joined(const std::wstring &first, const wchar_t *second) {
    return first.empty() ? second : first + L" " + second;
}

Row keyboard_row() {
    Row r;
    r.symbol = Icon::Keyboard;
    r.name = L"Keyboard";
    const bool setup = app.job == JOB_KEYBOARD && app.setup;
    const bool noted = app.note_for == NoteFor::Keyboard && !app.stage_note.empty();
    r.bundled = widen(setup ? K1_SETUP_VERSION : K1_BUNDLE_KB_VERSION);
    r.detail[0] = setup ? image_summary(K1_SETUP_SIZE, K1_SETUP_SHA256)
                        : image_summary(K1_BUNDLE_KB_SIZE, K1_BUNDLE_KB_SHA256);
    auto note = [&](const std::wstring &copy, Tone tone) {
        r.note = copy;
        r.note_tone = tone;
    };
    const std::string version = keyboard_version();
    std::wstring link = L"Not connected";
    if (app.dfu.count > 1 || app.kb.count > 1) {
        link = L"Several devices";
        r.state = L"Multiple devices";
        r.tone = Tone::Warning;
        note(L"Connect only one K1 Max and disconnect any other STM32 bootloaders.", Tone::Warning);
    } else if (app.dfu.count == 1) {
        link = L"DFU bootloader";
        if (!app.last_keyboard_version.empty()) {
            r.installed = widen(app.last_keyboard_version);
            r.caption = L"Before DFU";
        }
        if (app.dfu.driver_ok) {
            r.state = L"DFU ready";
            r.tone = Tone::Info;
            r.detail[1] = L"0483:DF11 · WinUSB";
            if (app.keep_settings)
                note(L"For Bluetooth updates, choose Set up via USB. Flash by USB installs the wired version.", Tone::Info);
            else
                note(L"Flashing will erase your VIA keymap and lighting settings, then restart the keyboard.", Tone::Warning);
        } else {
            r.state = L"Driver needed";
            r.tone = Tone::Warning;
            r.detail[1] = L"0483:DF11 · " + (app.dfu.service.empty() ? std::wstring(L"No driver") : app.dfu.service);
            note(L"Set STM32 BOOTLOADER to WinUSB in Device Manager. See Help for instructions.", Tone::Warning);
        }
    } else if (app.kb.count == 1) {
        link = !app.probed || !app.probe_ok ? L"USB" : app.probe.transport == K1_TRANSPORT_BT ? L"Bluetooth mode" :
               app.probe.transport == K1_TRANSPORT_P24G ? L"2.4 GHz mode" : L"Cable mode";
        r.installed = widen(version.empty() ? std::string("?") : version);
        const int cmp = compare_versions(version, K1_BUNDLE_KB_VERSION);
        // Stock firmware reports 1.0.0, so any other version is one to replace.
        r.state = cmp == 0 ? L"Up to date" : L"Update available";
        r.tone = cmp == 0 ? Tone::Success : Tone::Warning;
        r.outdated = cmp != 0;
        r.detail[1] = !app.probed ? L"Checking…" : app.probe.diag_protocol == 2 ? L"Custom · Maintenance v2"
                      : app.probe_ok ? L"Stock or early build" : L"No bridge reply";
        if (app.probed && app.probe_ok && app.probe.boot_slot)
            r.detail[1] = format(L"Slot %lc · Maintenance v2", (wint_t)app.probe.boot_slot);
        if (cmp != 0 && app.probed && !bluetooth_updatable())
            note(L"Unplug USB. Hold reset under the Space keycap, reconnect USB and release after 2 seconds.", Tone::Warning);
    } else if (checking_versions()) {
        link = L"Bluetooth";
        r.state = L"Checking…";
        r.tone = Tone::Info;
    } else if (app.last_bt.slot || installing()) {
        link = L"Bluetooth";
        r.detail[0] = image_summary(K1_BUNDLE_BT_SIZE, K1_BUNDLE_BT_SHA256);
        if (installing()) {
            r.state = L"Updating";
            r.tone = Tone::Info;
            r.detail[1] = app.pause_stage == 2 ? L"Restarting" : L"Checking Slot B";
        } else {
            bluetooth_version(r, version, K1_BUNDLE_KB_VERSION);
            if (app.last_bt.verified) r.state = L"Verified";
            r.detail[1] = format(L"Slot %lc", (wint_t)app.last_bt.slot);
            if (app.last_bt.verified) r.detail[1] += L" · SHA-256 verified";
            if (app.last_bt.slot == 'A') r.detail[0] = image_summary(K1_BUNDLE_KB_SIZE, K1_BUNDLE_KB_SHA256);
        }
    } else if (!app.last_bt.radio.empty()) {
        link = L"Bluetooth";
        r.state = L"Unavailable";
        note(older(app.last_bt.radio, "0.3.0") ? L"Connect USB to check the keyboard version with this radio."
                                              : L"Wake the keyboard and select Rescan, or connect USB to check its version.", Tone::Quiet);
    } else {
        r.state = L"USB offline";
        note(L"Use Bluetooth after enrollment. For USB setup or recovery, see Help.", Tone::Quiet);
    }
    r.subtitle = L"STM32F401 · " + link;
    if (installing())
        note(joined(noted ? app.stage_note : L"", L"Stay on this BT slot and wait for verification before typing."), Tone::Info);
    else if (radio_installing())
        note(L"Keep power on and stay on this BT slot until the radio version is verified.", Tone::Info);
    else if (app.job == JOB_RADIO)
        note(L"Keep the keyboard connected while the radio updates. Controls will return afterward.", Tone::Info);
    else if (app.job == JOB_KEYBOARD) {
        r.state = L"Updating";
        r.tone = Tone::Info;
        note(L"Keep USB connected until verification finishes and the keyboard restarts.", Tone::Info);
    } else if (noted) {
        note(app.stage_note, app.stage_tone);
    }
    return r;
}

Row radio_row() {
    Row r;
    r.symbol = Icon::RadioTower;
    r.name = L"Radio";
    r.bundled = widen(K1_BUNDLE_RADIO_VERSION);
    r.detail[0] = image_summary(K1_BUNDLE_RADIO_SIZE, K1_BUNDLE_RADIO_SHA256);
    const bool noted = app.note_for == NoteFor::Radio && !app.stage_note.empty();
    std::wstring link = L"USB bridge";
    if (!app.radio_version.empty()) r.installed = widen(app.radio_version);
    if (app.radio != Radio::Known && !app.radio_version.empty()) r.caption = L"Last read";
    auto note = [&](const std::wstring &copy, Tone tone) {
        r.note = copy;
        r.note_tone = tone;
    };
    auto state = [&](const wchar_t *name, Tone tone) {
        r.state = name;
        r.tone = tone;
    };
    if (app.dfu.count) {
        link = L"Not available";
        state(L"Unavailable", Tone::Quiet);
        note(L"After the keyboard restarts, keep USB connected and switch to BT to access the radio.", Tone::Quiet);
    } else if (radio_installing()) {
        link = L"Bluetooth";
        state(L"Updating", Tone::Info);
        r.detail[1] = app.pause_stage == 2 ? L"Local SPI · Installing" : L"Bluetooth · Checking image";
        if (app.pause_stage == 2)
            note(L"Keep power on. Bluetooth will reconnect after the keyboard finishes installing the radio.", Tone::Info);
        else
            note(joined(noted ? app.stage_note : L"", L"Bluetooth will disconnect during installation."), Tone::Info);
    } else if (checking_versions()) {
        link = L"Bluetooth";
        state(L"Checking…", Tone::Info);
    } else if (!app.last_bt.radio.empty() && !app.kb.count) {
        link = L"Bluetooth";
        bluetooth_version(r, app.last_bt.radio, K1_BUNDLE_RADIO_VERSION);
        if (older(app.last_bt.radio, "0.3.0"))
            note(L"Connect USB to update this radio.", Tone::Info);
        else if (r.outdated && older(app.last_bt.keyboard, K1_BUNDLE_KB_VERSION))
            note(L"Update the keyboard first, then the radio.", Tone::Info);
    } else if (app.kb.count != 1) {
        link = L"Not connected";
        state(L"USB offline", Tone::Quiet);
        note(L"Install keyboard " + widen(K1_BUNDLE_KB_VERSION) +
                 L" first. Then use Bluetooth with this PC’s BT slot selected.", Tone::Quiet);
    } else if (!app.probed) {
        state(L"Checking", Tone::Info);
        r.detail[1] = L"Querying the keyboard bridge";
    } else {
        if (app.probe_ok && app.probe.transport == K1_TRANSPORT_BT) link = L"Bluetooth mode";
        r.detail[1] = !app.probe_ok ? L"No reply" : app.probe.diag_protocol == 2 ? L"Maintenance v2"
                      : app.probe.bridge ? L"No maintenance mode" : L"No reply";
        if (app.job == JOB_RADIO) {
            state(L"Updating", Tone::Info);
            note(L"Leave the switch on BT and USB connected. Do not type until the update finishes.", Tone::Info);
        } else if (!app.probe_ok || !app.probe.bridge) {
            state(L"No bridge", Tone::Error);
            note(L"No response from the keyboard. Close VIA or other configurators and select Rescan.", Tone::Error);
        } else if (app.probe.transport != K1_TRANSPORT_BT) {
            state(L"Switch to BT", Tone::Warning);
            note(L"Keep USB connected and set the mode switch to BT to check or update the radio.", Tone::Warning);
        } else if (app.radio == Radio::Reading || app.radio == Radio::Unknown) {
            state(L"Reading", Tone::Info);
        } else if (app.radio == Radio::Failed) {
            state(L"No reply", Tone::Error);
            note(L"The radio did not respond. Select Rescan or reconnect USB and try again.", Tone::Error);
        } else {
            const int cmp = compare_versions(app.radio_version, K1_BUNDLE_RADIO_VERSION);
            state(cmp == 0 ? L"Up to date" : cmp > 0 ? L"Newer" : L"Update available",
                  cmp == 0 ? Tone::Success : cmp > 0 ? Tone::Info : Tone::Warning);
            r.outdated = cmp < 0;
            if (app.probe.diag_protocol != 2)
                note(L"Flash the keyboard first. Radio updates require maintenance mode (protocol 2).", Tone::Warning);
            else {
                r.detail[1] = L"USB flash takes about 2 minutes";
                if (cmp < 0 && older(keyboard_version(), K1_BUNDLE_KB_VERSION))
                    note(L"Update the keyboard first, then the radio.", Tone::Info);
            }
        }
    }
    r.subtitle = L"LKBT51 · " + link;
    if (noted && !radio_installing()) note(app.stage_note, app.stage_tone);
    return r;
}

#include "service_card.inc"
#include "schedule_ui.inc"

/* ---- Recommended action ------------------------------------------------------- */

// The radio update over Bluetooth is the next step.
bool radio_update_ready() {
    return app.kb.count == 1
        ? compare_versions(keyboard_version(), K1_BUNDLE_KB_VERSION) == 0 && app.probed && app.probe_ok && app.probe.bridge &&
          app.probe.transport == K1_TRANSPORT_BT && app.probe.diag_protocol == 2 && app.radio == Radio::Known &&
          older(app.radio_version, K1_BUNDLE_RADIO_VERSION)
        : !app.kb.count && !app.dfu.count && app.last_bt.slot && app.last_bt.keyboard == K1_BUNDLE_KB_VERSION &&
          older(app.last_bt.radio, K1_BUNDLE_RADIO_VERSION);
}

Banner banner_model() {
    Banner b;
    const bool idle = app.job == JOB_NONE || app.job == JOB_PROBE;
    if (!app.bundle.ok || !idle || app.dfu.count || app.kb.count > 1) return b;
    const std::string keyboard = keyboard_version();
    if (app.resume_install)
        b = {ID_INSTALL, L"The keyboard update is paused.", L"Stay on the same BT slot and resume when ready.", L"Resume update"};
    else if (app.resume_radio)
        b = {ID_RADIO_BT, L"The radio update is paused.", L"Stay on the same BT slot and resume when ready.", L"Resume update"};
    else if (bluetooth_updatable() && older(keyboard, K1_BUNDLE_KB_VERSION))
        b = {ID_INSTALL, L"Keyboard " + widen(K1_BUNDLE_KB_VERSION) + L" is ready to install.",
             L"Use the Windows account that enrolled this keyboard, on the same BT slot.", L"Update over Bluetooth"};
    else if (radio_update_ready())
        b = {ID_RADIO_BT, L"Radio " + widen(K1_BUNDLE_RADIO_VERSION) + L" is ready to install.",
             L"Keep this PC’s BT slot selected and the keyboard powered.", L"Update over Bluetooth"};
    else if (service_ui::installed() && service_ui::primary() == lighting::Action::Update)
        b = {ID_SERVICE, L"Lighting service " + widen(K1_SERVICE_VERSION) + L" is ready to install.",
             L"Windows will ask for administrator approval.", L"Update service"};
    return b;
}

/* ---- Messages ------------------------------------------------------------------ */

struct Message {
    std::wstring text;
    Tone tone = Tone::Quiet;
};

Message connection_status() {
    if (app.kb.count > 1 || app.dfu.count > 1) return {L"Multiple devices", Tone::Warning};
    if (app.dfu.count == 1) return {L"DFU mode", Tone::Info};
    if (app.kb.count == 1) return {L"USB connected", Tone::Success};
    return {L"USB disconnected", Tone::Quiet};
}

Tone ble_tone(const BluetoothResult &r) {
    return !r.ble_ok ? Tone::Error : r.usb_expected && !r.usb_ok ? Tone::Warning : Tone::Success;
}

Message backlight_message() {
    const bool rgb = app.action == BluetoothAction::On || app.action == BluetoothAction::Off;
    if (app.job == JOB_BLE && rgb) return {app.action == BluetoothAction::On ? L"Enabling RGB…" : L"Disabling RGB…", Tone::Info};
    if (flashing() || app.dfu.count) return {L"Available after the keyboard restarts.", Tone::Quiet};
    if (rgb && !app.last_ble.message.empty()) return {widen(app.last_ble.message), ble_tone(app.last_ble)};
    return {L"Sent over Bluetooth", Tone::Quiet};
}

Message link_message() {
    const bool staged = app.note_for == NoteFor::Link && !app.stage_note.empty();
    if (app.job == JOB_BLE) {
        if ((installing() || radio_installing()) && app.pause_stage == 2)
            return {L"Waiting for the keyboard to reconnect…", Tone::Info};
        if (staged && app.action == BluetoothAction::Stage) return {app.stage_note, app.stage_tone};
        if (staging())
            return {app.stage_receiving ? L"Transferring over Bluetooth. Keep this BT slot selected."
                                        : L"Preparing the update. Keep this BT slot selected.", Tone::Info};
        if (app.close_after_ble) return {L"Finishing the Bluetooth request before closing…", Tone::Info};
        if (checking_versions()) return {L"Checking installed versions over Bluetooth…", Tone::Info};
        if (app.action == BluetoothAction::Timeouts) return {L"Accessing idle timeouts over Bluetooth…", Tone::Info};
        if (app.action == BluetoothAction::Solar) return {L"Accessing solar settings over Bluetooth…", Tone::Info};
        if (app.action == BluetoothAction::Test) return {L"Testing the link… Keep the keyboard connected.", Tone::Info};
    } else if (flashing() || app.dfu.count) {
        return {L"Available after the keyboard restarts.", Tone::Quiet};
    } else if (app.kb.count > 1) {
        return {L"Connect just one K1 Max.", Tone::Warning};
    } else if (app.action == BluetoothAction::Test && !app.last_ble.message.empty()) {
        return {L"Last test: " + widen(app.last_ble.message), ble_tone(app.last_ble)};
    } else if (staged) {
        return {app.stage_note, app.stage_tone};
    }
    return {L"Select the BT slot paired to this PC", Tone::Quiet};
}

/* ---- Layout --------------------------------------------------------------------- */

int button_width(HDC dc, const std::wstring &label, int minimum = 0) {
    return std::max(S(minimum), S(11 + 15 + 7 + 11) + text_width(dc, app.fonts.button, label) + 2 * hairline());
}

Layout compute_layout(HDC dc) {
    Layout l;
    const Fonts &f = app.fonts;
    RECT client;
    GetClientRect(app.window, &client);
    const int width = client.right, height = client.bottom, bar = S(kTitle), line = hairline();

    Chrome &c = l.chrome;
    c.resizable = true;
    c.height = bar;
    c.close = {width - S(kCaptionButton), 0, width, bar};
    c.maximize = {c.close.left - S(kCaptionButton), 0, c.close.left, bar};
    c.minimize = {c.maximize.left - S(kCaptionButton), 0, c.maximize.left, bar};
    l.mark = {S(14), S(13), S(14) + S(18), S(13) + S(18)};
    c.icon = l.mark;
    int x = c.minimize.left - S(8);
    for (RECT *r : {&l.theme, &l.help, &l.rescan}) {
        *r = {x - S(30), S(7), x, S(37)};
        x = r->left - S(4);
    }
    x = l.rescan.left - S(12);
    l.solar = {x - button_width(dc, L"Solar settings"), S(7), x, S(37)};
    x = l.solar.left - S(4);
    l.timeouts = {x - button_width(dc, L"Timeouts"), S(7), x, S(37)};
    x = l.timeouts.left - S(4);
    l.updates = {x - button_width(dc, window_text(app.updates)), S(7), x, S(37)};
    const int link_right = l.updates.left - S(18);
    l.connection = {link_right - S(14) - text_width(dc, f.small, connection_status().text), 0, link_right, bar};

    const int left = S(20), right = width - S(20);
    int y = bar + S(18);
    if (app.banner.command) {
        l.banner = {left, y, right, y + S(50)};
        const int w = button_width(dc, app.banner.button);
        l.banner_button = {right - S(10) - w, y + S(10), right - S(10), y + S(40)};
        y = l.banner.bottom + S(14);
    }

    const int inner = left + line + S(16), end = right - line - S(16);
    l.head = {left + line, y + line, right - line, y + line + S(36)};
    int top = y;
    y = l.head.bottom;
    for (int i = 0; i < 3; ++i) {
        const int h = S(74) + (app.rows[i].note.empty() ? 0 : S(22));
        l.row[i] = {left + line, y + line, right - line, y + line + h};
        y = l.row[i].bottom;
    }
    l.foot = {left + line, y + line, right - line, y + line + S(44)};
    l.table = {left, top, right, l.foot.bottom + line};
    const int widths[] = {272, 94, 94, 150};
    l.column[0] = inner;
    for (int i = 1; i < 5; ++i) l.column[i] = l.column[i - 1] + S(widths[i - 1]);
    l.content_right = end;
    l.detail_right = end - S(248);

    auto pair = [&](const RECT &row, HWND second, RECT &second_box, HWND first, RECT &first_box) {
        const int t = row.top + S(22), b = t + S(30);
        second_box = {end - button_width(dc, window_text(second), 106), t, end, b};
        first_box = {second_box.left - S(6) - button_width(dc, window_text(first)), t, second_box.left - S(6), b};
    };
    pair(l.row[0], app.install, l.install, app.flash_kb, l.flash_kb);
    pair(l.row[1], app.radio_bt, l.radio_bt, app.flash_radio, l.flash_radio);
    pair(l.row[2], app.svc_primary, l.service, app.svc_manage, l.manage);
    l.keep = {inner - S(2), l.foot.top + S(8), inner + S(16 + 8 + 8) + text_width(dc, f.small, window_text(app.keep)),
              l.foot.top + S(36)};

    y = l.table.bottom + S(14);
    const int half = (right - left - S(14)) / 2;
    l.backlight = {left, y, left + half, y + S(62)};
    l.link = {l.backlight.right + S(14), y, right, y + S(62)};
    const int by = y + S(16);
    auto segment = [&](HWND button) { return S(13 + 15 + 7 + 13) + text_width(dc, f.button, window_text(button)); };
    l.rgb_on = {l.backlight.right - S(12) - segment(app.rgb_on), by, l.backlight.right - S(12), by + S(30)};
    l.rgb_off = {l.rgb_on.left + line - segment(app.rgb_off), by, l.rgb_on.left + line, by + S(30)};
    l.stage = {l.link.right - S(12) - button_width(dc, window_text(app.stage_button)), by, l.link.right - S(12), by + S(30)};
    l.test = {l.stage.left - S(8) - button_width(dc, window_text(app.ble)), by, l.stage.left - S(8), by + S(30)};

    y = l.link.bottom + S(14);
    l.activity = {left, y, right, std::max(height - S(20), y + S(110))};
    l.activity_head = {left + line, y + line, right - line, y + line + S(42)};
    const int after = l.activity_head.left + S(16) + text_width(dc, f.heading, L"Activity") + S(10);
    l.copy = {after, y + line + S(6), after + button_width(dc, window_text(app.copy_log)), y + line + S(36)};
    l.log = {left + line, l.activity_head.bottom + line, right - line, l.activity.bottom - line};
    return l;
}

void place(HWND child, const RECT &r) {
    RECT now;
    GetWindowRect(child, &now);
    MapWindowPoints(nullptr, app.window, reinterpret_cast<POINT *>(&now), 2);
    if (!EqualRect(&now, &r)) MoveWindow(child, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
}

void place_children() {
    const Layout &l = app.layout;
    const std::pair<HWND, const RECT &> children[] = {
        {app.updates, l.updates}, {app.timeout_button, l.timeouts}, {app.solar_button, l.solar}, {app.rescan, l.rescan}, {app.help, l.help}, {app.theme_button, l.theme},
        {app.flash_kb, l.flash_kb}, {app.install, l.install}, {app.flash_radio, l.flash_radio}, {app.radio_bt, l.radio_bt},
        {app.svc_manage, l.manage}, {app.svc_primary, l.service}, {app.keep, l.keep}, {app.rgb_off, l.rgb_off},
        {app.rgb_on, l.rgb_on}, {app.ble, l.test}, {app.stage_button, l.stage}, {app.copy_log, l.copy},
    };
    for (const auto &child : children) place(child.first, child.second);
    if (app.banner.command) place(app.banner_button, l.banner_button);
    ShowWindow(app.banner_button, app.banner.command ? SW_SHOWNA : SW_HIDE);
    place(app.log, {l.log.left + S(15), l.log.top + S(8), l.log.right - S(4), l.log.bottom - S(8)});
}

// Rebuild what the window shows and move the controls to match.
void relayout() {
    app.rows[0] = keyboard_row();
    app.rows[1] = radio_row();
    app.rows[2] = service_ui::row();
    app.banner = banner_model();
    if (app.banner.command == ID_SERVICE) app.rows[2].note.clear(); // Said once, in the banner.
    if (app.banner.command) SetWindowTextW(app.banner_button, app.banner.button.c_str());
    HDC dc = GetDC(app.window);
    app.layout = compute_layout(dc);
    ReleaseDC(app.window, dc);
    place_children();
}

/* ---- Painting ------------------------------------------------------------------- */

void paint_title(HDC dc) {
    const auto &p = colors();
    const Layout &l = app.layout;
    const Fonts &f = app.fonts;
    const Message link = connection_status();
    const std::wstring name = L"K1 Max Manager", device = L"Keychron K1 Max", tag = L"ANSI · 87 · RGB";
    const int bar = S(kTitle), line = hairline();
    int x = l.mark.right + S(10);
    const RECT name_box = {x, 0, x + text_width(dc, f.title, name), bar};
    x = name_box.right + S(10);
    const RECT slash_box = {x, 0, x + text_width(dc, f.slash, L"/"), bar};
    x = slash_box.right + S(10);
    const RECT device_box = {x, 0, x + text_width(dc, f.body, device), bar};
    x = device_box.right + S(10);
    const RECT tag_box = {x, S(12), x + text_width(dc, f.tag, tag) + S(16), S(32)};
    RECT client;
    GetClientRect(app.window, &client);
    {
        Canvas canvas(dc);
        box(canvas.g, tag_box, (float)S(5), p.bg, p.line, (float)line);
        dot(canvas.g, l.connection.left + 3.5f * app.dpi / 96, bar / 2.f, (float)S(7),
            link.tone == Tone::Quiet ? p.muted : p.ink(link.tone));
        fill(canvas.g, {0, bar - line, client.right, bar}, p.line);
        frame::paint_buttons(canvas.g, app.window, app.caption, l.chrome, app.active);
    }
    if (app.mark) DrawIconEx(dc, l.mark.left, l.mark.top, app.mark, S(18), S(18), 0, nullptr, DI_NORMAL);
    if (app.dark_mode_on) { // Keep the graphite tile visible on a dark title bar.
        Canvas canvas(dc);
        box(canvas.g, l.mark, 4.f * app.dpi / 96, CLR_INVALID, p.line2);
    }
    text(dc, f.title, app.active ? p.text : p.muted, name, name_box, left_text);
    text(dc, f.slash, p.line2, L"/", slash_box, left_text);
    text(dc, f.body, app.active ? p.secondary : p.muted, device, device_box, left_text);
    text(dc, f.tag, p.muted, tag, tag_box, center_text);
    text(dc, f.small, p.secondary, link.text, {l.connection.left + S(14), 0, l.connection.right, bar}, left_text);
}

void paint_banner(HDC dc) {
    if (!app.banner.command) return;
    const auto &p = colors();
    const Layout &l = app.layout;
    {
        Canvas canvas(dc);
        box(canvas.g, l.banner, (float)S(10), p.warn_bg, p.warn_line, (float)hairline());
        icon(canvas.g, Icon::CircleArrowUp, (float)(l.banner.left + S(15)), (float)(l.banner.top + S(16)), (float)S(18), p.warning);
    }
    const int x = l.banner.left + S(15 + 18 + 12), end = l.banner_button.left - S(12);
    const int lead = std::min(text_width(dc, app.fonts.heading, app.banner.lead), end - x);
    text(dc, app.fonts.heading, p.text, app.banner.lead, {x, l.banner.top, x + lead, l.banner.bottom}, left_text);
    text(dc, app.fonts.body, p.text, app.banner.text, {x + lead + S(5), l.banner.top, end, l.banner.bottom}, left_text);
}

COLORREF state_ink(Tone tone) {
    return tone == Tone::Success || tone == Tone::Normal ? colors().text : colors().ink(tone);
}

COLORREF note_ink(Tone tone) {
    return tone == Tone::Warning || tone == Tone::Error || tone == Tone::Success ? colors().ink(tone) : colors().secondary;
}

void paint_table(HDC dc) {
    const auto &p = colors();
    const Layout &l = app.layout;
    const Fonts &f = app.fonts;
    const int line = hairline();
    {
        Canvas canvas(dc);
        auto &g = canvas.g;
        box(g, l.table, (float)S(10), p.bg, p.line, (float)line);
        band(g, l.head, (float)S(10) - line, true, p.sub);
        band(g, l.foot, (float)S(10) - line, false, p.sub);
        for (const RECT *r : {&l.row[0], &l.row[1], &l.row[2], &l.foot})
            fill(g, {r->left, r->top - line, r->right, r->top}, p.line);
        for (int i = 0; i < 3; ++i) {
            const Row &row = app.rows[i];
            const int center = l.row[i].top + S(37), x = l.column[0];
            box(g, {x, center - S(18), x + S(36), center + S(18)}, (float)S(8), p.bg, p.line, (float)line);
            icon(g, row.symbol, (float)(x + S(9)), (float)(center - S(9)), (float)S(18), p.text);
            dot(g, l.column[3] + 3.5f * app.dpi / 96, (float)center, (float)S(7),
                row.tone == Tone::Quiet ? p.muted : p.ink(row.tone));
            if (!row.note.empty()) {
                const Icon mark = row.note_tone == Tone::Warning || row.note_tone == Tone::Error ? Icon::TriangleAlert
                                : row.note_tone == Tone::Success ? Icon::CircleCheck : Icon::Info;
                const COLORREF ink = row.note_tone == Tone::Info ? p.info
                                   : row.note_tone == Tone::Quiet ? p.muted : note_ink(row.note_tone);
                icon(g, mark, (float)(x + S(49)), (float)(l.row[i].top + S(67)), (float)S(13), ink);
            }
        }
    }
    const wchar_t *headings[] = {L"Component", L"Installed", L"Bundled", L"Status", L"Details"};
    for (int i = 0; i < 5; ++i)
        text(dc, f.medium, p.muted, headings[i], {l.column[i], l.head.top, l.column[i] + S(150), l.head.bottom}, left_text);
    for (int i = 0; i < 3; ++i) {
        const Row &row = app.rows[i];
        const int center = l.row[i].top + S(37), x = l.column[0] + S(49);
        text(dc, f.name, p.text, row.name, {x, center - S(19), l.column[1] - S(8), center + S(1)}, left_text);
        text(dc, f.small, p.muted, row.subtitle, {x, center + S(1), l.column[1] - S(8), center + S(19)}, left_text);
        const COLORREF installed = row.installed == L"—" ? p.muted : row.outdated ? p.warning : p.text;
        if (row.caption.empty()) {
            text(dc, f.version, installed, row.installed, {l.column[1], center - S(12), l.column[2] - S(4), center + S(12)}, left_text);
        } else {
            text(dc, f.version, installed, row.installed, {l.column[1], center - S(19), l.column[2] - S(4), center + S(3)}, left_text);
            text(dc, f.caption, p.muted, row.caption, {l.column[1], center + S(3), l.column[2] - S(2), center + S(19)}, left_text);
        }
        text(dc, f.version, p.text, row.bundled, {l.column[2], center - S(12), l.column[3] - S(4), center + S(12)}, left_text);
        text(dc, f.button, state_ink(row.tone), row.state, {l.column[3] + S(15), center - S(12), l.column[4] - S(4), center + S(12)}, left_text);
        const int split = row.detail[1].empty() ? S(9) : 0;
        text(dc, f.detail, p.secondary, row.detail[0], {l.column[4], center - S(18) + split, l.detail_right - S(8), center + split}, left_text);
        text(dc, f.detail, p.muted, row.detail[1], {l.column[4], center, l.detail_right - S(8), center + S(18)}, left_text);
        if (!row.note.empty())
            text(dc, f.small, note_ink(row.note_tone), row.note, {x + S(19), l.row[i].top + S(63), l.content_right, l.row[i].top + S(83)}, left_text);
    }
    text(dc, f.small, p.muted, L"Flash by USB needs DFU mode. See Help.", {l.column[3], l.foot.top, l.content_right, l.foot.bottom}, right_text);
}

void paint_panels(HDC dc) {
    const auto &p = colors();
    const Layout &l = app.layout;
    {
        Canvas canvas(dc);
        box(canvas.g, l.backlight, (float)S(10), p.bg, p.line, (float)hairline());
        box(canvas.g, l.link, (float)S(10), p.bg, p.line, (float)hairline());
    }
    auto panel = [&](const RECT &r, int right, const wchar_t *title, const Message &m) {
        text(dc, app.fonts.heading, p.text, title, {r.left + S(17), r.top + S(12), right, r.top + S(31)}, left_text);
        text(dc, app.fonts.small, m.tone == Tone::Quiet ? p.muted : p.ink(m.tone), m.text,
             {r.left + S(17), r.top + S(31), right, r.top + S(50)}, left_text);
    };
    panel(l.backlight, l.rgb_off.left - S(10), L"Backlight", backlight_message());
    panel(l.link, l.test.left - S(10), L"Bluetooth link", link_message());
}

void paint_activity(HDC dc) {
    const auto &p = colors();
    const Layout &l = app.layout;
    const Fonts &f = app.fonts;
    const int line = hairline();
    const bool progress = app.permille >= 0;
    const bool failure = app.status_tone == Tone::Error || !app.bundle.ok;
    const bool idle = !failure && !progress && !staging() && !logger.path.empty();
    const COLORREF status = failure ? p.error : p.ink(app.status_tone);
    const RECT &head = l.activity_head;
    const int right = head.right - S(16), path_left = l.copy.right + S(16);
    const std::wstring percent = progress ? format(L"%d%%", app.permille / 10) : std::wstring();
    const int percent_width = progress ? text_width(dc, f.button, percent) + S(10) : 0;
    const int folder = std::max(path_left, right - S(20) - text_width(dc, f.detail, logger.path));
    {
        Canvas canvas(dc);
        auto &g = canvas.g;
        box(g, l.activity, (float)S(10), p.sub, p.line, (float)line);
        band(g, head, (float)S(10) - line, true, p.bg);
        fill(g, {head.left, head.bottom, head.right, head.bottom + line}, p.line);
        if (progress) {
            const RECT bar = {head.left, head.bottom + line - S(3),
                              head.left + MulDiv(head.right - head.left, app.permille, 1000), head.bottom + line};
            fill(g, bar, failure ? p.error : app.status_tone == Tone::Success ? p.success : p.info);
        }
        if (idle) icon(g, Icon::Folder, (float)folder, (float)((head.top + head.bottom) / 2 - S(7)), (float)S(14), p.muted);
    }
    text(dc, f.heading, p.text, L"Activity", {head.left + S(16), head.top, l.copy.left - S(4), head.bottom}, left_text);
    if (idle) {
        text(dc, f.detail, p.muted, logger.path, {folder + S(20), head.top, right, head.bottom},
             DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_PATH_ELLIPSIS);
        return;
    }
    text(dc, f.button, status, app.bundle.ok ? app.status : app.bundle.problem,
         {path_left, head.top, right - percent_width, head.bottom}, right_text);
    if (progress) text(dc, f.button, status, percent, {right - percent_width, head.top, right, head.bottom}, right_text);
}

void paint(HDC target, const RECT &client, const RECT &dirty) {
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, client.right, client.bottom);
    HGDIOBJ old_bitmap = SelectObject(dc, bitmap);
    SetBkMode(dc, TRANSPARENT);
    FillRect(dc, &dirty, app.bg_brush);
    // Progress reports only invalidate the activity header.
    if (dirty.top < app.layout.activity.top) {
        paint_title(dc);
        paint_banner(dc);
        paint_table(dc);
        paint_panels(dc);
    }
    paint_activity(dc);
    {
        Canvas canvas(dc);
        frame::paint_top_edge(canvas.g, app.window, client.right);
    }
    BitBlt(target, dirty.left, dirty.top, dirty.right - dirty.left, dirty.bottom - dirty.top, dc, dirty.left, dirty.top, SRCCOPY);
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

enum class Look { Button, Primary, Ghost, Glyph, Check, SegmentLeft, SegmentRight };

struct ButtonStyle {
    Look look = Look::Button;
    Icon symbol = Icon::Info;
    bool iconic = true;
};

ButtonStyle button_style(UINT id, const std::wstring &label) {
    switch (id) {
        case ID_UPDATES: return {Look::Ghost, app.checking_app ? Icon::Square : Icon::Download};
        case ID_AUTOMATIC:
        case ID_REOPEN: return {Look::Check, Icon::Check};
        case ID_IGNORE: return {Look::Ghost, Icon::X, false};
        case ID_CHECK_APP: return {Look::Button, app.checking_app ? Icon::Square : Icon::RefreshCw};
        case ID_APPLY_APP: return {Look::Primary, Icon::Download};
        case ID_TIMEOUTS: return {Look::Ghost, Icon::Clock};
        case ID_SOLAR: return {Look::Ghost, Icon::Sunset};
        case ID_RESCAN: return {Look::Glyph, Icon::RefreshCw};
        case ID_HELP: return {Look::Glyph, Icon::CircleQuestionMark};
        case ID_THEME: return {Look::Glyph, app.dark_mode_on ? Icon::Moon : Icon::Sun};
        case ID_BANNER: return {Look::Primary, Icon::Upload};
        case ID_FLASH_KB:
        case ID_FLASH_RADIO: return {Look::Button, Icon::Cable};
        case ID_INSTALL:
        case ID_RADIO_BT:
            return {label == L"Update" || label == L"Set up via USB" ? Look::Primary : Look::Button,
                    label == L"Pause" ? Icon::Pause : label == L"Resume" ? Icon::Play : label == L"Update" ? Icon::Upload :
                    label == L"Set up via USB" ? Icon::Cable : label == L"Bluetooth" ? Icon::Bluetooth : Icon::Clock};
        case ID_MANAGE: return {Look::Button, Icon::SlidersHorizontal};
        case ID_SERVICE:
            return {label == L"Update" ? Look::Primary : Look::Button,
                    label == L"Update" ? Icon::Upload : label == L"Install" ? Icon::Download :
                    label == L"Start" ? Icon::Play : Icon::RefreshCw};
        case ID_KEEP: return {Look::Check, Icon::Check};
        case ID_RGB_OFF: return {Look::SegmentLeft, Icon::Moon};
        case ID_RGB_ON: return {Look::SegmentRight, Icon::Sun};
        case ID_BLE: return {Look::Button, Icon::Activity};
        case ID_STAGE:
            return {Look::Button, label == L"Pause test" ? Icon::Pause : label == L"Resume test" ? Icon::Play : Icon::Upload};
        case ID_COPY_LOG: return {Look::Ghost, label == L"Copied" ? Icon::Check : Icon::Copy};
        case ID_CONFIRM: return {Look::Primary, Icon::Check, false};
        case IDCANCEL: return {Look::Button, Icon::X, false};
        case ID_SETTINGS_READ: return {Look::Button, Icon::RefreshCw};
        case ID_DEFAULTS: return {Look::Button, Icon::RotateCw};
        case ID_SOLAR_CLEAR: return {Look::Button, Icon::Trash2, label != L"Cancel"};
        case ID_SETTINGS_SAVE: return {Look::Primary, label == L"Confirm clear" ? Icon::Trash2 : Icon::Upload};
    }
    if (id >= ID_SVC_FIRST && id <= ID_SVC_LAST) {
        switch ((lighting::Action)(id - ID_SVC_FIRST)) {
            case lighting::Action::Probe: return {Look::Button, Icon::RefreshCw};
            case lighting::Action::Delayed: return {Look::Button, Icon::Clock};
            case lighting::Action::Stop: return {Look::Button, label == L"Start" ? Icon::Play : Icon::Square};
            case lighting::Action::Restart: return {Look::Button, Icon::RotateCw};
            case lighting::Action::Update: return {Look::Button, label == L"Reinstall" ? Icon::Download : Icon::Upload};
            case lighting::Action::Remove: return {Look::Button, Icon::Trash2};
            default: break;
        }
    }
    return {};
}

// The width of the icon and label, which the layout check also measures.
int button_content(HDC dc, const ButtonStyle &style, const std::wstring &label) {
    if (style.look == Look::Glyph) return S(16);
    if (style.look == Look::Check) return S(2 + 16 + 8) + text_width(dc, app.fonts.small, label);
    return (style.iconic ? S(15) + S(7) : 0) + text_width(dc, app.fonts.button, label);
}

// What the button sits on, for the corners outside its rounded shape.
COLORREF button_surface(UINT id) {
    const auto &p = colors();
    switch (id) {
        case ID_CHECK_APP:
        case ID_APPLY_APP:
        case ID_IGNORE:
        case ID_KEEP:
        case IDCANCEL:
        case ID_CONFIRM:
        case ID_SETTINGS_READ:
        case ID_SETTINGS_SAVE:
        case ID_DEFAULTS:
        case ID_SOLAR_CLEAR: return p.sub;
        case ID_BANNER: return p.warn_bg;
        default: return p.bg;
    }
}

void draw_button(const DRAWITEMSTRUCT *di) {
    const auto &p = colors();
    const UINT id = di->CtlID;
    const std::wstring label = window_text(di->hwndItem);
    const ButtonStyle style = button_style(id, label);
    const bool disabled = di->itemState & ODS_DISABLED, pressed = di->itemState & ODS_SELECTED;
    const bool hot = !disabled && GetWindowLongPtrW(di->hwndItem, GWLP_USERDATA) != 0;
    const bool focus = (di->itemState & ODS_FOCUS) && !(di->itemState & ODS_NOFOCUSRECT);
    const int w = di->rcItem.right - di->rcItem.left, h = di->rcItem.bottom - di->rcItem.top;
    HDC dc = CreateCompatibleDC(di->hDC);
    HBITMAP bitmap = CreateCompatibleBitmap(di->hDC, w, h);
    HGDIOBJ old = SelectObject(dc, bitmap);
    SetBkMode(dc, TRANSPARENT);
    const RECT r = {0, 0, w, h};
    HBRUSH brush = CreateSolidBrush(button_surface(id));
    FillRect(dc, &r, brush);
    DeleteObject(brush);

    const HFONT font = style.look == Look::Check ? app.fonts.small : app.fonts.button;
    const float line = (float)hairline(), radius = (float)S(6);
    const int size = S(style.look == Look::Glyph ? 16 : 15), gap = S(7);
    int x = (w - button_content(dc, style, label)) / 2;
    COLORREF ink = disabled ? p.muted : p.text;
    if (!disabled && app.checking_app && (id==ID_UPDATES || id==ID_CHECK_APP)) ink=p.error;
    const COLORREF face = disabled ? p.sub : pressed ? p.pressed : hot ? p.hover : p.bg;
    {
        Canvas canvas(dc);
        auto &g = canvas.g;
        switch (style.look) {
            case Look::Primary: {
                const COLORREF tile = disabled ? p.sub : pressed || hot ? p.primary_hot : p.primary;
                box(g, r, radius, tile, disabled ? p.line : tile, line);
                ink = disabled ? p.muted : p.on_primary;
                break;
            }
            case Look::Button:
                box(g, r, radius, face, disabled ? p.line : p.line2, line);
                break;
            case Look::Ghost:
            case Look::Glyph:
                if (hot || pressed) box(g, r, radius, face);
                if (style.look == Look::Glyph && !disabled) ink = hot ? p.text : p.secondary;
                break;
            case Look::Check: {
                const int side = S(16);
                const RECT mark = {S(2), (h - side) / 2, S(2) + side, (h - side) / 2 + side};
                if (id==ID_AUTOMATIC ? app.auto_update : id==ID_REOPEN ? app.reopen_update : app.keep_settings) {
                    box(g, mark, (float)S(4), disabled ? p.muted : p.primary);
                    icon(g, Icon::Check, (float)(mark.left + S(2)), (float)(mark.top + S(2)), (float)S(12), p.on_primary, 3.f);
                } else {
                    box(g, mark, (float)S(4), p.bg, p.line2, line);
                }
                x = mark.right + S(8);
                ink = disabled ? p.muted : hot ? p.text : p.secondary;
                break;
            }
            case Look::SegmentLeft:
            case Look::SegmentRight: {
                // Two buttons form one control: each paints its end of it.
                RECT whole = r;
                if (style.look == Look::SegmentLeft) whole.right += (LONG)(2 * radius);
                else whole.left -= (LONG)(2 * radius);
                box(g, whole, radius, face, p.line2, line);
                if (style.look == Look::SegmentLeft) fill(g, {w - (LONG)line, 0, w, h}, p.line2);
                else fill(g, {0, 0, (LONG)line, h}, p.line2);
                break;
            }
        }
        if (style.look != Look::Check && style.iconic)
            icon(g, style.symbol, (float)x, (float)((h - size) / 2), (float)size, ink);
        if (focus) {
            const LONG inset = (LONG)(2 * line);
            box(g, {inset, inset, w - inset, h - inset}, radius - line, CLR_INVALID, p.info, line);
        }
    }
    if (style.look != Look::Glyph) {
        const int start = style.look == Look::Check ? x : x + (style.iconic ? size + gap : 0);
        text(dc, font, ink, label, {start, 0, w, h}, left_text);
    }
    BitBlt(di->hDC, di->rcItem.left, di->rcItem.top, w, h, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
}
