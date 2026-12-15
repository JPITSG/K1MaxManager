// SPDX-License-Identifier: GPL-2.0-or-later
// Native modal dialogs. Use static controls for screen-reader access,
// and measure the wrapped copy with the same fonts used on the main window.
namespace dialogs {

struct Section {
    Icon symbol;
    COLORREF color;
    std::wstring heading, body;
    int top = 0;
};

struct Dialog {
    const wchar_t *title;
    std::vector<Section> sections;
    const wchar_t *confirm = nullptr;
    lighting::Action *selection = nullptr;
    bool running=false, can_probe=false;
};

enum { HEADING = 301, BODY };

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
    theme_caption(hwnd);
    int w = S(d.sections.size() > 2 ? 600 : 474);
    int x = S(68), right = w - S(24), y = S(22);
    for (auto &section : d.sections) {
        section.top = y;
        y = paragraph(hwnd, HEADING, app.mid, section.heading, x, y, right-x);
        y = paragraph(hwnd, BODY, app.body, section.body, x, y+S(6), right-x) + S(21);
    }
    int bh = S(40);
    if (d.selection) {
        using lighting::Action;
        const Action actions[]={Action::Probe,Action::Delayed,d.running ? Action::Stop : Action::Start,
                                Action::Restart,Action::Update,Action::Remove};
        const wchar_t *labels[]={L"Check now",L"Check in 15 s",d.running ? L"Stop" : L"Start",
                                 L"Restart",L"Reinstall",L"Uninstall"};
        int width=(w-S(64))/3;
        for (int i=0;i<6;++i) {
            HWND button=make_button(hwnd,ID_SVC_FIRST+(int)actions[i],labels[i]);
            MoveWindow(button,S(24)+(i%3)*(width+S(8)),y+(i/3)*(bh+S(8)),width,bh,TRUE);
            if ((i<2 && !d.can_probe) || (i==3 && !d.running)) EnableWindow(button,FALSE);
        }
        y+=2*(bh+S(8))+S(7);
    }
    HWND cancel = make_button(hwnd, IDCANCEL, d.confirm ? L"Cancel" : L"Close");
    if (d.confirm) {
        HWND confirm = make_button(hwnd, ID_CONFIRM, d.confirm);
        MoveWindow(confirm, right-S(174), y, S(174), bh, TRUE);
        right -= S(185);
    }
    MoveWindow(cancel, right-S(96), y, S(96), bh, TRUE);
    RECT window, client, owner;
    GetWindowRect(hwnd, &window);
    GetClientRect(hwnd, &client);
    GetWindowRect(app.window, &owner);
    w += window.right-window.left-client.right;
    int h = y + bh + S(20) + window.bottom-window.top-client.bottom;
    SetWindowPos(hwnd, nullptr, (owner.left+owner.right-w)/2, (owner.top+owner.bottom-h)/2, w, h,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    SendMessageW(hwnd, DM_SETDEFID, IDCANCEL, 0);
    SetFocus(cancel);
}

INT_PTR CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto *d = reinterpret_cast<Dialog *>(GetWindowLongPtrW(hwnd, DWLP_USER));
    const auto &p = colors();
    switch (msg) {
        case WM_INITDIALOG:
            SetWindowLongPtrW(hwnd, DWLP_USER, lp);
            init(hwnd, *reinterpret_cast<Dialog *>(lp));
            return FALSE; // init has set keyboard focus to Cancel.
        case WM_CTLCOLORSTATIC:
            SetBkColor((HDC)wp, p.card);
            SetTextColor((HDC)wp, GetDlgCtrlID((HWND)lp) == HEADING ? p.text : p.secondary);
            return (INT_PTR)app.card_brush;
        case WM_DRAWITEM:
            draw_button(reinterpret_cast<DRAWITEMSTRUCT *>(lp));
            return TRUE;
        case WM_ERASEBKGND:
            return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            FillRect(dc, &ps.rcPaint, app.card_brush);
            if (d) {
                G::Graphics g(dc);
                g.SetSmoothingMode(G::SmoothingModeAntiAlias);
                for (const auto &s : d->sections) {
                    round_rect(g, {S(21), s.top, S(55), s.top+S(34)}, S(10), mix(p.card, s.color, .12f));
                    icon(g, s.symbol, S(28), s.top+S(7), S(20), s.color);
                }
            }
            EndPaint(hwnd, &ps);
            return TRUE;
        }
        case WM_CLOSE:
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        case WM_COMMAND:
            if (d && d->selection && LOWORD(wp)>=ID_SVC_FIRST && LOWORD(wp)<=ID_SVC_LAST &&
                HIWORD(wp)==BN_CLICKED && lp && (HWND)lp==GetDlgItem(hwnd,LOWORD(wp)) && IsWindowEnabled((HWND)lp)) {
                *d->selection=(lighting::Action)(LOWORD(wp)-ID_SVC_FIRST);
                EndDialog(hwnd,IDOK);
                return TRUE;
            }
            if (LOWORD(wp) == ID_CONFIRM && d && d->confirm && HIWORD(wp) == BN_CLICKED &&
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

bool show(Dialog dialog) {
    // Empty standard template followed by zero menu, class and title words.
    struct alignas(DWORD) { DLGTEMPLATE header; WORD menu, window_class, title; } layout = {};
    layout.header.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | WS_CLIPCHILDREN;
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &layout.header, app.window, proc, (LPARAM)&dialog) == ID_CONFIRM;
}

void help() {
    const auto &p = colors();
    show({L"K1 Max Manager — Help", {
        {Icon::Keyboard, p.accent, L"Keyboard  ·  USB DFU",
         L"1. Unplug USB and remove the Space keycap.\n"
         L"2. Hold the reset button underneath, reconnect USB and release after 2 seconds.\n"
         L"3. Choose Set up via USB for Bluetooth updates or Flash keyboard for wired recovery. Keep USB connected until restart.\n\n"
         L"If interrupted, enter DFU and retry. Holding Esc while connecting USB also enters DFU, but resets your settings."},
        {Icon::Info, p.accent, L"WinUSB driver  ·  One-time setup",
         L"In Device Manager, find STM32 BOOTLOADER (0483:DF11). Choose Update driver › Browse my computer › Let me pick › "
         L"Universal Serial Bus devices › WinUsb Device › Next. You can also use Zadig (WinUSB) or QMK Toolbox (Install drivers)."},
        {Icon::Radio, p.violet, L"Radio  ·  About 2 minutes",
         L"1. Update the keyboard first if it shows Update available.\n"
         L"2. Set the mode switch to BT and leave USB connected.\n"
         L"3. Select Flash radio. Do not type, switch modes or unplug until it finishes. "
         L"Maintenance mode restarts the radio and keeps your pairings."},
        {Icon::Bluetooth, p.accent, L"Wireless updates",
         L"Use your setup PC and Windows account. Choose Keyboard via BT, then Radio via BT. "
         L"Keep power on during the Bluetooth outage. Stage test checks delivery only."},
        {Icon::Bulb, p.success, L"Lighting service",
         L"Install the service once. In Manage, schedule a Bluetooth check and close Manager to test independent operation. No lighting schedule is applied yet."},
        {Icon::Folder, p.muted, L"Session logs", L"%LOCALAPPDATA%\\K1MaxManager\\logs"},
    }});
}

void busy_notice() {
    show({L"Flash in progress", {
        {Icon::Info, colors().warning, L"Wait for the update to finish",
         L"Keep the keyboard connected. Interrupting the transfer can leave the device in update mode."}
    }});
}

bool confirm_install() {
    return show({L"Wireless keyboard update", {
        {Icon::Bluetooth, colors().accent, L"Install keyboard " + widen(K1_BUNDLE_KB_VERSION) + L" via Bluetooth?",
         L"Use the PC and Windows account that set up wireless updates. The signed update replaces the previous staging copy or alternate image. Slot A and your settings are kept."},
        {Icon::Info, colors().warning, L"Allow several minutes and multiple restarts",
         L"Charge to at least 30% or connect USB power. Stay on this BT slot and avoid typing. You can pause before activation. Wait for the running version check."}
    }, L"Keyboard via BT"});
}

bool confirm_wireless_radio() {
    return show({L"Wireless radio update", {
        {Icon::Radio, colors().violet, L"Install radio " + widen(K1_BUNDLE_RADIO_VERSION) + L" over Bluetooth?",
         L"Install keyboard " + widen(K1_BUNDLE_KB_VERSION) + L" first. Use the same Windows account and BT slot. "
         L"Charge to at least 60% or use stable USB power. The keyboard checks the signed image before installation."},
        {Icon::Info, colors().warning, L"Bluetooth will disconnect",
         L"Leave power on, avoid typing and do not change modes. The keyboard finishes locally. "
         L"Allow several minutes for Bluetooth to reconnect and verify the version."}
    }, L"Radio via BT"});
}

bool confirm_stage() {
    return show({L"Wireless staging test", {
        {Icon::Bluetooth, colors().accent, L"Test delivery of radio " + widen(K1_BUNDLE_RADIO_VERSION) + L"?",
         L"Use the bundled keyboard firmware and the Windows account that enrolled it. This verifies a signed copy in keyboard storage."},
        {Icon::Info, colors().warning, L"No installation or reboot",
         L"Use at least 60% battery or stable USB power. Stay on this BT slot and avoid typing. A restart clears the part stored in RAM."}
    }, L"Stage test"});
}

bool confirm_keyboard(bool setup) {
    if (setup) return show({L"Set up wireless updates", {
        {Icon::Keyboard, colors().accent, L"Install keyboard " + widen(K1_SETUP_VERSION) + L" for USB setup?",
         L"This installs Slot A and enrolls a signing key for your Windows account. The private key stays on this PC. After restart, use Radio via BT if your radio needs updating."},
        {Icon::Info, colors().warning, app.keep_settings ? L"Keep settings" : L"Reset all settings",
         app.keep_settings ? L"Keep USB connected until restart. Manager skips your VIA keymap and lighting settings."
                           : L"This will erase your VIA keymap and lighting settings. Keep USB connected until restart."}
    }, L"Set up via USB"});
    return show({L"Flash keyboard", {
        {Icon::Keyboard, colors().accent, L"Install keyboard firmware " + widen(K1_BUNDLE_KB_VERSION) + L"?",
         L"This wired recovery replaces wireless enrollment. To enable updates over Bluetooth, cancel and choose Set up via USB in the wireless row."},
        {Icon::Info, colors().warning, app.keep_settings ? L"Keep settings" : L"Reset all settings",
         app.keep_settings ? L"Your VIA keymap and lighting settings will be kept. Leave USB connected until the keyboard restarts."
                           : L"This will erase your VIA keymap and lighting settings. Leave USB connected until the keyboard restarts."}
    }, L"Flash keyboard"});
}

bool confirm_radio() {
    return show({L"Flash radio", {
        {Icon::Radio, colors().violet, L"Install radio firmware " + widen(K1_BUNDLE_RADIO_VERSION) + L"?",
         L"Installed version: " + (app.radio_version.empty() ? std::wstring(L"unknown") : widen(app.radio_version)) +
         L"\nThe update takes about 2 minutes."},
        {Icon::Info, colors().warning, L"Keep USB connected",
         L"Leave the switch on BT. Do not type, change modes or unplug the keyboard during the update."}
    }, L"Flash radio"});
}

} // namespace dialogs
