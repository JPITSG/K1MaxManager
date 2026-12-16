// SPDX-License-Identifier: MIT
// Native modal dialogs. Use static controls for screen-reader access,
// and measure the wrapped copy with the same fonts used on the main window.
namespace dialogs {

struct Section {
    Icon symbol;
    Tone tone;
    std::wstring heading, body;
    int top = 0;
};

struct Dialog {
    const wchar_t *title;
    std::vector<Section> sections;
    const wchar_t *confirm = nullptr;
    int footer = 0;
    ui::Caption caption{};
    bool active = true;
};

enum { HEADING = 301, BODY, TITLE };

// A popup with a resizing frame, which dialog_message keeps at a fixed size
// and without a system title bar.
INT_PTR run(DLGPROC procedure, LPARAM param) {
    // Empty standard template followed by zero menu, class and title words.
    struct alignas(DWORD) { DLGTEMPLATE header; WORD menu, window_class, title; } layout = {};
    layout.header.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_CLIPCHILDREN;
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &layout.header, app.window, procedure, param);
}

int paragraph(HWND hwnd, int id, HFONT font, const std::wstring &copy, int x, int y, int width) {
    HDC dc = GetDC(hwnd);
    HGDIOBJ old = SelectObject(dc, font);
    RECT r = {0, 0, width, 0};
    DrawTextW(dc, copy.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(hwnd, dc);
    HWND label = CreateWindowExW(0, L"STATIC", copy.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
                                 x, y, width, r.bottom, hwnd, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(label, WM_SETFONT, (WPARAM)font, FALSE);
    return y + r.bottom;
}

void init(HWND hwnd, Dialog &d) {
    SetWindowTextW(hwnd, d.title);
    const int w = S(d.sections.size() > 2 ? 640 : 520);
    const int x = S(74), right = w - S(24);
    paragraph(hwnd, TITLE, app.fonts.dialog, d.title, S(24), S(14), w - S(80));
    int y = S(62);
    for (auto &section : d.sections) {
        section.top = y;
        int end = paragraph(hwnd, HEADING, app.fonts.name, section.heading, x, y, right - x);
        end = paragraph(hwnd, BODY, app.fonts.body, section.body, x, end + S(4), right - x);
        y = std::max(end, y + S(36)) + S(18);
    }
    d.footer = y + S(2);
    const int height = S(32), top = d.footer + S(14);
    int end = w - S(20);
    if (d.confirm) {
        HWND confirm = make_button(hwnd, ID_CONFIRM, d.confirm);
        HDC dc = GetDC(hwnd);
        const int width = std::max(S(96), text_width(dc, app.fonts.button, d.confirm) + S(36));
        ReleaseDC(hwnd, dc);
        MoveWindow(confirm, end - width, top, width, height, TRUE);
        end -= width + S(8);
    }
    HWND cancel = make_button(hwnd, IDCANCEL, d.confirm ? L"Cancel" : L"Close");
    MoveWindow(cancel, end - S(96), top, S(96), height, TRUE);
    frame::place_dialog(hwnd, w, d.footer + S(60), app.window);
    SendMessageW(hwnd, DM_SETDEFID, IDCANCEL, 0);
    SetFocus(cancel);
}

void paint(HWND hwnd, const Dialog &d) {
    const auto &p = colors();
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    FillRect(dc, &ps.rcPaint, app.bg_brush);
    {
        Canvas canvas(dc);
        auto &g = canvas.g;
        frame::paint_dialog(g, hwnd, d.caption, d.active, d.footer);
        for (const auto &s : d.sections) {
            const bool warning = s.tone == Tone::Warning;
            box(g, {S(24), s.top, S(60), s.top + S(36)}, (float)S(8), warning ? p.warn_bg : p.bg,
                warning ? p.warn_line : p.line, (float)hairline());
            icon(g, s.symbol, (float)S(33), (float)(s.top + S(9)), (float)S(18), warning ? p.warning : p.text);
        }
    }
    EndPaint(hwnd, &ps);
}

INT_PTR CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto *d = reinterpret_cast<Dialog *>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        init(hwnd, *reinterpret_cast<Dialog *>(lp));
        return FALSE; // init has set keyboard focus to Cancel.
    }
    if (!d) return FALSE;
    INT_PTR result = 0;
    if (frame::dialog_message(hwnd, d->caption, d->active, msg, wp, lp, result)) return result;
    switch (msg) {
        case WM_CTLCOLORSTATIC:
            SetBkColor((HDC)wp, colors().bg);
            SetTextColor((HDC)wp, GetDlgCtrlID((HWND)lp) == BODY ? colors().secondary : colors().text);
            return (INT_PTR)app.bg_brush;
        case WM_DRAWITEM:
            draw_button(reinterpret_cast<DRAWITEMSTRUCT *>(lp));
            return TRUE;
        case WM_ERASEBKGND:
            return TRUE;
        case WM_PAINT:
            paint(hwnd, *d);
            return TRUE;
        case WM_CLOSE:
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        case WM_COMMAND:
            if (LOWORD(wp) == ID_CONFIRM && d->confirm && HIWORD(wp) == BN_CLICKED &&
                lp && (HWND)lp == GetDlgItem(hwnd, ID_CONFIRM)) {
                EndDialog(hwnd, ID_CONFIRM);
                return TRUE;
            }
            if (LOWORD(wp) == IDCANCEL || LOWORD(wp) == IDOK) {
                EndDialog(hwnd, IDCANCEL);
                return TRUE;
            }
    }
    return FALSE;
}

bool show(Dialog dialog) { return run(proc, (LPARAM)&dialog) == ID_CONFIRM; }

void help() {
    show({L"K1 Max Manager — Help", {
        {Icon::Keyboard, Tone::Normal, L"Keyboard  ·  USB DFU",
         L"1. Unplug USB and remove the Space keycap.\n"
         L"2. Hold the reset button underneath, reconnect USB and release after 2 seconds.\n"
         L"3. Choose Set up via USB for Bluetooth updates or Flash by USB for wired recovery. Keep USB connected until restart.\n\n"
         L"If interrupted, enter DFU and retry. Holding Esc while connecting USB also enters DFU, but resets your settings."},
        {Icon::Info, Tone::Normal, L"WinUSB driver  ·  One-time setup",
         L"In Device Manager, find STM32 BOOTLOADER (0483:DF11). Choose Update driver › Browse my computer › Let me pick › "
         L"Universal Serial Bus devices › WinUsb Device › Next. You can also use Zadig (WinUSB) or QMK Toolbox (Install drivers)."},
        {Icon::RadioTower, Tone::Normal, L"Radio  ·  About 2 minutes by USB",
         L"1. Update the keyboard first if it shows Update available.\n"
         L"2. Set the mode switch to BT and leave USB connected.\n"
         L"3. Choose Flash by USB in the Radio row. Do not type, switch modes or unplug until it finishes. "
         L"Maintenance mode restarts the radio and keeps your pairings."},
        {Icon::Bluetooth, Tone::Normal, L"Wireless updates",
         L"Use your setup PC and Windows account. Choose Update or Bluetooth in the Keyboard row, then in the Radio row. "
         L"Keep power on during the Bluetooth outage. Stage test checks delivery only."},
        {Icon::Lightbulb, Tone::Normal, L"Lighting service",
         L"Solar settings previews local times and saves to the keyboard. Manual RGB changes last until the next switch. "
         L"Use Manage to check the schedule or stop the service."},
        {Icon::Folder, Tone::Normal, L"Session logs", L"%LOCALAPPDATA%\\K1MaxManager\\logs"},
    }});
}

void busy_notice() {
    show({L"Flash in progress", {
        {Icon::TriangleAlert, Tone::Warning, L"Wait for the update to finish",
         L"Keep the keyboard connected. Interrupting the transfer can leave the device in update mode."}
    }});
}

bool confirm_install() {
    return show({L"Wireless keyboard update", {
        {Icon::Bluetooth, Tone::Normal, L"Install keyboard " + widen(K1_BUNDLE_KB_VERSION) + L" via Bluetooth?",
         L"Use the PC and Windows account that set up wireless updates. The signed update replaces the previous staging copy or alternate image. Slot A and your settings are kept."},
        {Icon::TriangleAlert, Tone::Warning, L"Allow several minutes and multiple restarts",
         L"Charge to at least 30% or connect USB power. Stay on this BT slot and avoid typing. You can pause before activation. Wait for the running version check."}
    }, L"Install via Bluetooth"});
}

bool confirm_wireless_radio() {
    return show({L"Wireless radio update", {
        {Icon::RadioTower, Tone::Normal, L"Install radio " + widen(K1_BUNDLE_RADIO_VERSION) + L" over Bluetooth?",
         L"Install keyboard " + widen(K1_BUNDLE_KB_VERSION) + L" first. Use the same Windows account and BT slot. "
         L"Charge to at least 60% or use stable USB power. The keyboard checks the signed image before installation."},
        {Icon::TriangleAlert, Tone::Warning, L"Bluetooth will disconnect",
         L"Leave power on, avoid typing and do not change modes. The keyboard finishes locally. "
         L"Allow several minutes for Bluetooth to reconnect and verify the version."}
    }, L"Install via Bluetooth"});
}

bool confirm_stage() {
    return show({L"Wireless staging test", {
        {Icon::Bluetooth, Tone::Normal, L"Test delivery of radio " + widen(K1_BUNDLE_RADIO_VERSION) + L"?",
         L"Use the bundled keyboard firmware and the Windows account that enrolled it. This verifies a signed copy in keyboard storage."},
        {Icon::Info, Tone::Normal, L"No installation or reboot",
         L"Use at least 60% battery or stable USB power. Stay on this BT slot and avoid typing. A restart clears the part stored in RAM."}
    }, L"Stage test"});
}

bool confirm_keyboard(bool setup) {
    const Section settings = {app.keep_settings ? Icon::Info : Icon::TriangleAlert,
                              app.keep_settings ? Tone::Normal : Tone::Warning,
                              app.keep_settings ? L"Keep settings" : L"Reset all settings", L""};
    Section consequence = settings;
    if (setup) {
        consequence.body = app.keep_settings ? L"Keep USB connected until restart. Manager skips your VIA keymap and lighting settings."
                                             : L"This will erase your VIA keymap and lighting settings. Keep USB connected until restart.";
        return show({L"Set up wireless updates", {
            {Icon::Keyboard, Tone::Normal, L"Install keyboard " + widen(K1_SETUP_VERSION) + L" for USB setup?",
             L"This installs Slot A and enrolls a signing key for your Windows account. The private key stays on this PC. "
             L"After restart, update the radio with Bluetooth in its row if it needs it."},
            consequence
        }, L"Set up via USB"});
    }
    consequence.body = app.keep_settings ? L"Your VIA keymap and lighting settings will be kept. Leave USB connected until the keyboard restarts."
                                         : L"This will erase your VIA keymap and lighting settings. Leave USB connected until the keyboard restarts.";
    return show({L"Flash keyboard", {
        {Icon::Keyboard, Tone::Normal, L"Install keyboard firmware " + widen(K1_BUNDLE_KB_VERSION) + L"?",
         L"This wired recovery replaces wireless enrollment. To enable updates over Bluetooth, cancel and choose Set up via USB in the Keyboard row."},
        consequence
    }, L"Flash keyboard"});
}

bool confirm_radio() {
    return show({L"Flash radio", {
        {Icon::RadioTower, Tone::Normal, L"Install radio firmware " + widen(K1_BUNDLE_RADIO_VERSION) + L"?",
         L"Installed version: " + (app.radio_version.empty() ? std::wstring(L"unknown") : widen(app.radio_version)) +
         L"\nThe update takes about 2 minutes."},
        {Icon::TriangleAlert, Tone::Warning, L"Keep USB connected",
         L"Leave the switch on BT. Do not type, change modes or unplug the keyboard during the update."}
    }, L"Flash radio"});
}

} // namespace dialogs
