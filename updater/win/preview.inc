// SPDX-License-Identifier: MIT
// Preview builds only (-DK1_PREVIEW): fixed UI states for screenshots. No
// device access; never part of the shipped updater.
std::wstring preview_scenario;

void preview_state(const std::wstring &command_line) {
    std::wstring state = L"update";
    size_t at = command_line.find(L"--state=");
    if (at != std::wstring::npos) {
        size_t start = at + 8;
        state = command_line.substr(start, command_line.find(L' ', start) - start);
    }
    preview_scenario = state;
    auto keyboard = [](uint16_t bcd, int transport) {
        app.kb.count = 1;
        app.kb.raw_path = L"preview";
        app.kb.bcd = bcd;
        app.probed = app.probe_ok = true;
        app.probed_path = app.kb.raw_path;
        app.probe.bridge = true;
        app.probe.transport = transport;
        app.probe.usb_power = true;
        app.probe.diag_protocol = 2;
    };
    k1_version bundled{};
    k1_version_parse(K1_BUNDLE_KB_VERSION,&bundled);
    uint16_t generation=bundled.major*100+bundled.minor*10+bundled.patch;
    uint16_t bcd=(bundled.major/10)<<12 | (bundled.major%10)<<8 | bundled.minor<<4 | bundled.patch;
    logger.path = L"%LOCALAPPDATA%\\K1MaxManager\\logs\\session.log";
    app.service.status=lighting::Status::Absent;
    if (state==L"service" || state==L"svcstop" || state==L"svcupdate" || state==L"svcoffline" || state==L"svcdenied" ||
        state==L"svcmanual" || state==L"svcnowatch" || state==L"svcsync" || state==L"svcretry" ||
        state==L"svcdeclined" || state==L"svcempty" || state==L"svcinvalid" || state==L"svccached" || state==L"svclegacy") {
        auto &s=app.service;
        s.status=state==L"svcstop" ? lighting::Status::Stopped : lighting::Status::Running;
        s.live=state!=L"svcstop";
        s.auto_start=true;
        s.version=state==L"svcupdate" ? L"0.0.3" : widen(K1_SERVICE_VERSION);
        if (s.live) {
            s.info.state=state==L"svcoffline" ? lighting::State::Offline :
                         state==L"svcdenied" ? lighting::State::Denied : lighting::State::Confirmed;
            s.info.started=lighting::utc_now()-920000000;
            s.info.attempted=s.info.started+150000000;
            s.info.checks=1;
            if (s.info.state==lighting::State::Confirmed) {
                s.info.confirmed=s.info.attempted+20000000;
                s.info.slot='B';
                s.info.generation=generation;
                memcpy(s.info.radio,K1_BUNDLE_RADIO_VERSION,5);
                s.detailed=true;
                s.scheduling=true;
                s.monitored=state!=L"svcupdate";
                if (s.monitored) {
                    s.monitoring.watch=state==L"svcnowatch" ? lighting::Watch::Unavailable :
                                       state==L"svccached" ? lighting::Watch::Offline : lighting::Watch::Online;
                    s.monitoring.reconnects=1;
                }
                if (state==L"svclegacy") {
                    s.info.generation=8;
                    s.info.solar=lighting::Solar::Unsupported;
                } else {
                    s.info.checks=4;
                    s.cache.pulls=3;
                    s.cache.pulled=s.info.confirmed;
                    s.info.solar=state==L"svcinvalid" ? lighting::Solar::Invalid :
                                 state==L"svcsync" || state==L"svccached" || state==L"svcupdate" ||
                                 state==L"svcmanual" || state==L"svcnowatch" || state==L"svcretry" ||
                                 state==L"svcdeclined" ? lighting::Solar::Ready : lighting::Solar::Empty;
                    if (s.info.solar==lighting::Solar::Ready) {
                        k1_solar_parse("12.34","-56.78","3600",&s.cache.value);
                        s.cache.edit=lighting::Edit::Save;
                        s.cache.edited=s.info.attempted-20000000;
                    }
                    if (s.scheduling) service_ui::simulate_schedule(s);
                    if (state==L"svcmanual") s.automatic.delivery=lighting::Delivery::Manual;
                    if (state==L"svcretry" || state==L"svcdeclined") {
                        s.automatic.confirmed=0;
                        s.automatic.last=lighting::Target::None;
                        s.automatic.delivery=state==L"svcretry" ? lighting::Delivery::Unconfirmed : lighting::Delivery::Declined;
                        if (state==L"svcretry") s.info.next=lighting::utc_now()+150000000;
                    }
                    if (state==L"svccached") {
                        s.info.state=lighting::State::Offline;
                        s.info.attempted=lighting::utc_now()-10000000;
                        s.info.next=s.info.attempted+150000000;
                    }
                }
            } else {
                s.info.next=lighting::utc_now()+150000000;
                s.info.step=lighting::Step::Control;
                if (state==L"svcdenied") s.info.error=5;
            }
        }
        state=L"current";
    }
    append_log(L"21:14:02  Bundled keyboard " + widen(K1_BUNDLE_KB_VERSION) + L", radio " + widen(K1_BUNDLE_RADIO_VERSION));
    if (state == L"update" || state == L"radio" || state == L"ready") {
        // 1.0.0 is stock firmware; "ready" is an enrolled keyboard one release behind.
        keyboard(state == L"ready" ? 0x0009 : state == L"radio" ? bcd : 0x0100, K1_TRANSPORT_BT);
        app.probe.boot_slot = state == L"ready" ? 'A' : 0;
        app.radio = Radio::Known;
        app.radio_version = "0.2.7";
        append_log(L"21:14:03  Keyboard detected, firmware " + widen(keyboard_version()));
        append_log(L"21:14:05  Radio firmware 0.2.7");
    } else if (state == L"current" || state == L"complete" || state == L"ble" || state == L"blebusy" || state == L"blepartial") {
        keyboard(bcd,K1_TRANSPORT_BT);
        app.radio = Radio::Known;
        app.radio_version = K1_BUNDLE_RADIO_VERSION;
        app.probe.boot_slot = app.service.live ? 'B' : 'A';
        append_log(L"21:14:03  Keyboard detected, firmware " + widen(K1_BUNDLE_KB_VERSION));
        append_log(L"21:14:05  Radio firmware " + widen(K1_BUNDLE_RADIO_VERSION));
        if (state == L"complete") set_status(L"Radio " + widen(K1_BUNDLE_RADIO_VERSION) + L" installed and running", Tone::Success, 1000);
    } else if (state == L"btchecking" || state == L"btcurrent" || state == L"btupdate" || state == L"btradio" ||
               state == L"btlegacy" || state == L"btnewer" || state == L"btoffline") {
        app.action = BluetoothAction::Versions;
        app.job = JOB_BLE;
        append_log(L"21:14:03  BLE: looking for one paired Keychron K1 Max.");
        if (state != L"btchecking") {
            auto *result = new BluetoothResult;
            if (state == L"btlegacy") result->versions.radio = "0.2.9";
            else if (state != L"btoffline") {
                result->ble_ok = true;
                result->versions = {state == L"btupdate" ? "0.1.1" : state == L"btnewer" ? "10.0.0" : K1_BUNDLE_KB_VERSION,
                                    state == L"btcurrent" ? K1_BUNDLE_RADIO_VERSION : "0.3.1", 'B'};
                append_log(L"21:14:04  Bluetooth versions: Keyboard " + widen(result->versions.keyboard) +
                           L", radio " + widen(result->versions.radio) + L".");
            }
            SendMessageW(app.window, WM_APP_BLE_DONE, 0, (LPARAM)result);
        }
    } else if (state == L"multiple") {
        app.kb.count = 2;
    } else if (state == L"noreply" || state == L"reading" || state == L"nobridge") {
        keyboard(0x0001, K1_TRANSPORT_BT);
        app.radio = state == L"reading" ? Radio::Reading : Radio::Failed;
        app.probe.bridge = state != L"nobridge";
    } else if (state == L"usb") {
        keyboard(0x0100, K1_TRANSPORT_USB);
    } else if (state == L"dfu" || state == L"flash" || state == L"failed") {
        app.dfu.count = 1;
        app.dfu.driver_ok = true;
        app.dfu.service = L"WinUSB";
        app.last_keyboard_version = "0.0.6";
        append_log(L"21:15:40  STM32 bootloader detected (WinUSB)");
    } else if (state == L"driver") {
        app.dfu.count = 1;
        append_log(L"21:15:40  STM32 bootloader detected; WinUSB driver not bound");
    }
    if (state == L"setup") {
        keyboard(bcd,K1_TRANSPORT_BT);
        app.radio = Radio::Known;
        app.radio_version = K1_BUNDLE_RADIO_VERSION;
        app.probe.boot_slot = app.service.live ? 'B' : 'A';
        app.stage_note = L"Setup complete. Update the radio next, with Bluetooth in its row.";
        app.stage_tone = Tone::Info;
        app.note_for = NoteFor::Keyboard;
        append_log(L"21:15:40  Keyboard firmware " + widen(K1_SETUP_VERSION) + L" installed");
    }
    if (state == L"waking" || state == L"authorizing") {
        app.job = JOB_BLE;
        app.action = state == L"waking" ? BluetoothAction::Install : BluetoothAction::Radio;
        app.stage_tone = Tone::Info;
        append_log(L"21:15:40  [+325 ms] BLE: encrypted update channel ready.");
        append_log(L"21:15:40  [+325 ms] BLE: requesting a fresh keyboard version and slot.");
        if (state == L"waking") SendMessageW(app.window, WM_K1_STEP, K1_WAKE, 0);
        else {
            append_log(L"21:15:42  [+2450 ms] BLE: sending signed metadata for keyboard authorization.");
            append_log(L"21:15:43  [+3320 ms] STM32: header blocks acknowledged 64/232.");
            SendMessageW(app.window, WM_K1_STEP, K1_HEADER, MAKELPARAM(64,232));
        }
    }
    if (state == L"ota" || state == L"reboot" || state == L"installed" || state == L"rollback") {
        app.action = BluetoothAction::Install;
        app.stage_tone = Tone::Info;
        app.note_for = NoteFor::Keyboard;
        if (state == L"ota" || state == L"reboot") {
            app.job = JOB_BLE;
            app.stage_receiving = true;
            app.pause_stage = state == L"reboot" ? 2 : 0;
            app.stage_note = app.pause_stage ? L"Keep this BT slot selected. The keyboard will restart."
                                             : L"Writing verified pages to Slot B. Slot A stays available.";
            append_log(L"21:15:40  STM32: signatures accepted. 0 of " + std::to_wstring(K1_BUNDLE_BT_SIZE) + L" bytes already verified.");
            set_status(app.pause_stage ? L"Reconnecting and checking the running version" :
                        L"Received 38,912 / " + grouped(K1_BUNDLE_BT_SIZE) + L" bytes", Tone::Info, app.pause_stage ? 995 : 506);
        } else if (state == L"installed") {
            app.stage_tone = Tone::Success;
            app.last_bt = {K1_BUNDLE_KB_VERSION, "0.3.1", 'B', true};
            app.stage_note = L"Keyboard " + widen(K1_BUNDLE_KB_VERSION) + L" verified in Slot B.";
            append_log(L"21:18:21  STM32: running " + widen(K1_BUNDLE_KB_VERSION) + L" in slot B.");
            append_log(L"21:18:22  STM32: running image SHA-256 matches the bundle.");
            set_status(L"Running version verified over Bluetooth",Tone::Success,1000);
        } else {
            app.stage_tone = Tone::Error;
            app.stage_note = L"Startup failed. Slot A recovered. Save the log and use USB.";
            set_status(L"Update unconfirmed · see the log",Tone::Error,995);
        }
    }
    if (state == L"rfupload" || state == L"rfflash" || state == L"rfok" || state == L"rferror") {
        app.action = BluetoothAction::Radio;
        app.stage_tone = Tone::Info;
        app.note_for = NoteFor::Radio;
        append_log(L"21:21:02  STM32: running " + widen(K1_BUNDLE_KB_VERSION) + L" in slot B.");
        if (state == L"rfupload" || state == L"rfflash") {
            app.job = JOB_BLE;
            app.stage_receiving = true;
            app.pause_stage = state == L"rfflash" ? 2 : 0;
            app.stage_note = app.pause_stage ? L"Keep power on. Bluetooth is offline." : L"Sending radio firmware to the keyboard.";
            set_status(app.pause_stage ? L"Installing radio · waiting for reconnection" :
                        L"Received 36,864 / " + grouped(K1_PACKED_SIZE) + L" bytes",Tone::Info,app.pause_stage ? -1 : 529);
            if (app.pause_stage) append_log(L"21:23:02  Radio verified in keyboard storage. Bluetooth will go offline during local installation.");
        } else if (state == L"rfok") {
            app.last_bt = {K1_BUNDLE_KB_VERSION, K1_BUNDLE_RADIO_VERSION, 'B', true};
            app.stage_tone = Tone::Success;
            app.stage_note = L"Radio " + widen(K1_BUNDLE_RADIO_VERSION) + L" verified over Bluetooth.";
            append_log(L"21:24:05  STM32: radio install result 2, 6229 blocks acknowledged.");
            append_log(L"21:24:07  Wireless radio: " + app.stage_note);
            set_status(L"Radio version verified over Bluetooth",Tone::Success,1000);
        } else {
            app.stage_tone = Tone::Error;
            app.stage_note = L"Radio version unconfirmed. Check via USB.";
            set_status(L"Update unconfirmed · see the log",Tone::Error,-1);
        }
    }
    if (state == L"stage" || state == L"paused" || state == L"verified") {
        app.action = BluetoothAction::Stage;
        app.note_for = NoteFor::Link;
        append_log(L"21:15:40  STM32: signature accepted. 0 of " + std::to_wstring(K1_PACKED_SIZE) + L" bytes already verified.");
        if (state == L"stage") {
            app.job = JOB_BLE;
            app.stage_note = L"Only the reserved test area is used. No installation or reboot.";
            app.stage_tone = Tone::Info;
            set_status(L"Received 55,296 / " + grouped(K1_PACKED_SIZE) + L" bytes", Tone::Info, 549);
        } else if (state == L"paused") {
            app.resume_stage = true;
            app.stage_note = L"Paused. Resume to continue from verified flash.";
            app.stage_tone = Tone::Warning;
            set_status(L"Transfer paused", Tone::Warning, 549);
        } else {
            app.stage_note = L"Staged image verified. No firmware installed.";
            app.stage_tone = Tone::Success;
            set_status(L"Signature and SHA-256 verified", Tone::Success, 1000);
            append_log(L"21:20:49  Stage test: " + app.stage_note);
        }
    } else if (state == L"rgbon" || state == L"rgboff" || state == L"rgbwait" || state == L"rgbfail") {
        bool on = state != L"rgboff";
        app.action = on ? BluetoothAction::On : BluetoothAction::Off;
        append_log(L"21:15:40  BLE: K1 Max ANSI RGB, radio " + widen(K1_BUNDLE_RADIO_VERSION) + L".");
        append_log(on ? L"21:15:40  BLE: requesting RGB on." : L"21:15:40  BLE: requesting RGB off.");
        if (state == L"rgbwait") app.job = JOB_BLE;
        else {
            bool ok = state != L"rgbfail";
            app.last_ble = {ok, false, false, !ok ? "No keyboard reply. Wake the keyboard and retry." :
                             on ? "Keyboard confirmed RGB enabled." : "Keyboard confirmed RGB disabled."};
            append_log(L"21:15:40  RGB: " + widen(app.last_ble.message));
        }
    } else if (state == L"blebusy") {
        app.job = JOB_BLE;
    } else if (state == L"ble" || state == L"blepartial" || state == L"bleonly") {
        bool usb = state != L"bleonly", both = state == L"ble";
        app.last_ble = {true, usb, both, both ? "Bluetooth passed 2/2  |  USB bridge passed 2/2" :
                                          usb ? "Bluetooth passed 2/2  |  USB bridge unconfirmed" :
                                                "Bluetooth passed 2/2  |  USB bridge not tested"};
        append_log(L"21:15:40  BLE: round 2/2 matched all 20 bytes on an uncached read.");
        append_log(L"21:15:40  BLE: original radio value verified.");
        append_log(L"21:15:40  Link test: " + widen(app.last_ble.message));
    } else if (state == L"blefail") {
        app.last_ble.message = "No paired Keychron K1 Max. Pair in Windows and select its BT slot.";
    } else if (state == L"flash") {
        app.job = JOB_KEYBOARD;
        append_log(L"21:15:44  Flashing keyboard firmware " + widen(K1_BUNDLE_KB_VERSION) + L", keeping settings");
        append_log(L"21:15:44  Bootloader layout @Internal Flash  /0x08000000/04*016Kg,01*064Kg,01*128Kg");
        append_log(L"21:15:44  Erasing 4 sectors; settings sector kept");
        append_log(L"21:15:46  Writing " + grouped(K1_BUNDLE_KB_SIZE - 16 - K1_KB_SETTINGS_SIZE) + L" bytes");
        set_status(L"Writing 38 / 80 KiB", Tone::Normal, 364);
    } else if (state == L"radio") {
        app.job = JOB_RADIO;
        append_log(L"21:16:10  Flashing radio firmware " + widen(K1_BUNDLE_RADIO_VERSION));
        append_log(L"21:16:12  Exclusive radio update mode active");
        append_log(L"21:16:13  Transferring " + grouped(K1_PACKED_SIZE) + L" bytes");
        set_status(L"Transferring block 3,904 / " + grouped((K1_BUNDLE_RADIO_SIZE+15)/16), Tone::Normal, 620);
    } else if (state == L"failed") {
        set_status(L"Failed: Verify mismatch at 0x08009A00 (read 00, expected 7F)", Tone::Error, 612);
        append_log(L"21:15:52  FAILED: Verify mismatch at 0x08009A00 (read 00, expected 7F)");
    }
    refresh();
}

// --open=timeouts|solar|service|help|flash|confirm shows that dialog, for screenshots.
void preview_open(const std::wstring &command_line) {
    const size_t at = command_line.find(L"--open=");
    if (at == std::wstring::npos) return;
    const std::wstring name = command_line.substr(at + 7, command_line.find(L' ', at + 7) - at - 7);
    const UINT id = name == L"updates" ? ID_UPDATES : name == L"timeouts" ? ID_TIMEOUTS : name == L"solar" ? ID_SOLAR : name == L"service" ? ID_MANAGE : name == L"help" ? ID_HELP :
                    name == L"flash" ? ID_FLASH_KB : name == L"confirm" ? ID_SERVICE : 0;
    if (id==ID_UPDATES) {
        manager_ui::available=L"1.0.1";
        manager_ui::newer=manager_ui::ready=true;
        manager_ui::status(L"A Manager update is ready",
            L"Manager will close and restart. Windows may ask for approval. Your keyboard, radio and Lighting Service will stay as they are.",
            Tone::Info);
    }
    if (id) PostMessageW(app.window, WM_COMMAND, id, 0);
}

// Every piece of text has room, and no button clips its label or covers
// another. The pair of RGB segments share one border.
bool check_layout() {
    const Layout &l = app.layout;
    RECT client;
    GetClientRect(app.window, &client);
    HDC dc = GetDC(app.window);
    bool fits = l.activity.bottom <= client.bottom && l.log.bottom > l.log.top;
    for (int i = 0; i < 3; ++i) {
        const Row &row = app.rows[i];
        if (text_width(dc, app.fonts.button, row.state) > l.column[4] - l.column[3] - S(19)) fits = false;
        for (const auto &line : row.detail)
            if (text_width(dc, app.fonts.detail, line) > l.detail_right - S(8) - l.column[4]) fits = false;
        if (!row.note.empty() && text_width(dc, app.fonts.small, row.note) > l.content_right - (l.column[0] + S(68))) fits = false;
    }
    std::vector<RECT> placed;
    for (HWND button = GetWindow(app.window, GW_CHILD); button; button = GetWindow(button, GW_HWNDNEXT)) {
        if (button == app.log || !(GetWindowLongPtrW(button, GWL_STYLE) & WS_VISIBLE)) continue;
        RECT r;
        GetWindowRect(button, &r);
        MapWindowPoints(nullptr, app.window, reinterpret_cast<POINT *>(&r), 2);
        const std::wstring label = window_text(button);
        const ButtonStyle style = button_style(GetDlgCtrlID(button), label);
        if (r.left < 0 || r.top < 0 || r.right > client.right || r.bottom > client.bottom ||
            button_content(dc, style, label) > r.right - r.left) fits = false;
        for (const RECT &other : placed) {
            RECT both;
            if (IntersectRect(&both, &r, &other) && both.right - both.left > hairline()) fits = false;
        }
        placed.push_back(r);
    }
    ReleaseDC(app.window, dc);
    return fits;
}

// The painted caption must answer like the system's.
bool check_caption() {
    auto hit = [](const RECT &r) {
        POINT pt = {(r.left + r.right) / 2, (r.top + r.bottom) / 2};
        ClientToScreen(app.window, &pt);
        return SendMessageW(app.window, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y));
    };
    const Chrome &c = app.layout.chrome;
    return hit(c.close) == HTCLOSE && hit(c.maximize) == HTMAXBUTTON && hit(c.minimize) == HTMINBUTTON &&
           hit(c.icon) == HTSYSMENU && hit({app.layout.connection.left, S(12), app.layout.connection.right, S(32)}) == HTCAPTION &&
           hit({app.layout.table.left, app.layout.table.top, app.layout.table.right, app.layout.head.bottom}) == HTCLIENT;
}

// A dialog paints its own header: it closes, drags by the header and offers no
// way to resize it, by mouse or from the system menu.
bool check_dialog() {
    static bool passed;
    passed = false;
    // A thread timer runs inside the dialog's own message loop.
    const UINT_PTR timer = SetTimer(nullptr, 0, 50, [](HWND, UINT, UINT_PTR, DWORD) {
        HWND dialog = nullptr;
        EnumThreadWindows(GetCurrentThreadId(), [](HWND w, LPARAM found) -> BOOL {
            wchar_t name[16] = {};
            GetClassNameW(w, name, 16);
            if (GetWindow(w, GW_OWNER) != app.window || wcscmp(name, L"#32770")) return TRUE;
            *reinterpret_cast<HWND *>(found) = w;
            return FALSE;
        }, (LPARAM)&dialog);
        if (!dialog) return;
        RECT window, client;
        GetWindowRect(dialog, &window);
        GetClientRect(dialog, &client);
        auto hit = [dialog](int x, int y) {
            POINT pt = {x, y};
            ClientToScreen(dialog, &pt);
            return SendMessageW(dialog, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y));
        };
        const RECT close = frame::dialog_chrome(dialog).close;
        passed = hit((close.left + close.right) / 2, (close.top + close.bottom) / 2) == HTCLOSE &&
                 hit(S(10), S(20)) == HTCAPTION && hit(client.right / 2, 0) == HTCAPTION &&
                 SendMessageW(dialog, WM_NCHITTEST, 0, MAKELPARAM(window.right - 2, (window.top + window.bottom) / 2)) == HTBORDER &&
                 GetMenuState(GetSystemMenu(dialog, FALSE), SC_SIZE, MF_BYCOMMAND) == (UINT)-1;
        EndDialog(dialog, IDCANCEL);
    });
    dialogs::help();
    KillTimer(nullptr, timer);
    return passed;
}

// Exercise the timeout editor with the actual Win32 edits and buttons. A timeout
// save must not feed its record to the running service's solar cache.
bool check_timeouts() {
    if (!bluetooth_ready()) return true;
    static bool passed;
    passed=false;
    const auto solar=app.service.cache.value;
    const UINT_PTR timer=SetTimer(nullptr,0,50,[](HWND,UINT,UINT_PTR,DWORD) {
        HWND dialog=app.timeout_dialog;
        if (!dialog) return;
        auto get=[&](int i) { return window_text(GetDlgItem(dialog,settings_ui::field+i)); };
        auto set=[&](int i,const wchar_t *s) { SetDlgItemTextW(dialog,settings_ui::field+i,s); };
        auto click=[&](int id) { SendDlgItemMessageW(dialog,id,BM_CLICK,0,0); };
        auto *e=reinterpret_cast<settings_ui::Editor *>(GetWindowLongPtrW(dialog,DWLP_USER));
        if (!e || !e->known) return;
        bool ok=get(0)==L"24" && get(1)==L"0" && get(2)==L"60";
        set(2,L"0");
        click(ID_SETTINGS_SAVE);
        ok=ok && e->tone==Tone::Error && timeout_seconds(&e->saved)==60;
        set(0,L"2"); set(1,L"35"); set(2,L"7");
        click(ID_SETTINGS_SAVE);
        ok=ok && e->tone==Tone::Success && timeout_minutes(&e->saved)==155 && timeout_seconds(&e->saved)==7;
        click(ID_DEFAULTS);
        ok=ok && get(0)==L"24" && get(1)==L"0" && get(2)==L"60";
        click(ID_SETTINGS_READ);
        passed=ok && get(0)==L"2" && get(1)==L"35" && get(2)==L"7";
        EndDialog(dialog,IDCANCEL);
    });
    if (!timer) return false;
    SendMessageW(app.timeout_button,BM_CLICK,0,0);
    KillTimer(nullptr,timer);
    return passed && !app.timeout_dialog && !memcmp(&solar,&app.service.cache.value,sizeof(solar));
}

// Compare the rendered rows and recommendation with the simulated device.
bool check_versions() {
    const auto &kb = app.rows[0], &radio = app.rows[1];
    const auto &state = preview_scenario;
    if (state == L"installed" || state == L"rfok")
        return kb.state == L"Verified" && kb.detail[1].find(L"SHA-256 verified") != std::wstring::npos;
    if (state.compare(0, 2, L"bt")) return true;
    if (kb.state == L"Verified" || kb.detail[1].find(L"SHA-256") != std::wstring::npos) return false;
    if (state == L"btchecking" || state == L"btoffline")
        return kb.installed == L"—" && radio.installed == L"—" && !app.banner.command &&
               kb.state == (state == L"btchecking" ? L"Checking…" : L"USB offline");
    if (radio.caption != L"Last BT check") return false;
    if (state == L"btlegacy")
        return radio.installed == L"0.2.9" && kb.installed == L"—" && kb.state == L"Unavailable" && !app.banner.command;
    if (kb.caption != L"Last BT check" || kb.detail[1] != L"Slot B") return false;
    if (state == L"btcurrent")
        return radio.installed == widen(K1_BUNDLE_RADIO_VERSION) && kb.installed == widen(K1_BUNDLE_KB_VERSION) &&
               kb.state == L"Up to date" && radio.state == L"Up to date" && !app.banner.command;
    if (radio.installed != L"0.3.1" || !radio.outdated) return false;
    if (state == L"btupdate")
        return kb.installed == L"0.1.1" && kb.outdated && app.banner.command == ID_INSTALL &&
               window_text(app.install) == L"Update" && window_text(app.radio_bt) != L"Update";
    if (state == L"btnewer") return kb.installed == L"10.0.0" && kb.state == L"Newer" && !app.banner.command;
    return kb.state == L"Up to date" && app.banner.command == ID_RADIO_BT && window_text(app.radio_bt) == L"Update";
}

bool check_app_updates() {
    if (busy()) return true;
    static bool passed;
    passed=false;
    const UINT_PTR timer=SetTimer(nullptr,0,50,[](HWND,UINT,UINT_PTR,DWORD) {
        HWND dialog=manager_ui::dialog;
        if (!dialog) return;
        auto button=[&](int id) { return GetDlgItem(dialog,id); };
        bool fits=true;
        HDC dc=GetDC(dialog);
        for (int id : std::initializer_list<int>{ID_AUTOMATIC, ID_REOPEN, ID_IGNORE, ID_CHECK_APP, ID_APPLY_APP, IDCANCEL}) {
            RECT r;
            GetClientRect(button(id),&r);
            std::wstring label=window_text(button(id));
            if (button_content(dc,button_style(id,label),label)>r.right) fits=false;
        }
        ReleaseDC(dialog,dc);
        SendMessageW(button(ID_AUTOMATIC),BM_CLICK,0,0);
        SendMessageW(button(ID_REOPEN),BM_CLICK,0,0);
        passed=fits && !app.auto_update && app.reopen_update && window_text(button(ID_APPLY_APP))==L"Install and restart";
        SendMessageW(button(ID_AUTOMATIC),BM_CLICK,0,0);
        EndDialog(dialog,IDCANCEL);
    });
    if (!timer) return false;
    manager_ui::newer=manager_ui::ready=true;
    manager_ui::available=L"1.0.1";
    manager_ui::show();
    KillTimer(nullptr,timer);
    app.checking_app=true;
    manager_ui::checking(L"Checking (100%)…");
    bool valid=check_layout() && app.layout.connection.left>S(392);
    app.checking_app=false;
    manager_ui::checking(L"App updates");
    return passed && valid && app.auto_update && !manager_ui::dialog;
}

// Exercise the real child buttons and live UI state without opening devices or
// saving a preference. Run the preview with --check and any --state.
bool check_preview() {
    if (!check_versions() || !check_app_updates()) return false;
    if (!check_layout() || !check_caption() || !check_dialog() || !check_timeouts()) return false;
    // A larger window stretches the table and log to its edges.
    RECT window;
    GetWindowRect(app.window, &window);
    const int w = window.right - window.left, h = window.bottom - window.top;
    SetWindowPos(app.window, nullptr, 0, 0, w + S(300), h + S(140), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    RECT client;
    GetClientRect(app.window, &client);
    const bool stretched = app.layout.chrome.close.right == client.right && app.layout.table.right == client.right - S(20) &&
                           app.layout.activity.bottom == client.bottom - S(20) && check_layout() && check_caption();
    SetWindowPos(app.window, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (!stretched) return false;

    if (!!IsWindowEnabled(app.svc_manage)!=(!busy() && service_ui::installed())) return false;
    if (!!IsWindowEnabled(app.svc_primary)!=(!busy() && (service_ui::primary()!=lighting::Action::Probe ||
        (app.service.live && app.service.info.state!=lighting::State::Checking)))) return false;
    if (app.banner.command && !!IsWindowEnabled(app.banner_button) != !!IsWindowEnabled(
            app.banner.command == ID_INSTALL ? app.install :
            app.banner.command == ID_RADIO_BT ? app.radio_bt : app.svc_primary)) return false;
    // A double click reports BN_CLICKED twice around one BN_DBLCLK; only the clicks act.
    const bool keep = app.keep_settings;
    SendMessageW(app.window, WM_COMMAND, MAKEWPARAM(ID_KEEP, BN_DBLCLK), (LPARAM)app.keep);
    if (app.keep_settings != keep) return false;

    bool dark_at_start = app.dark_mode_on;
    int position = app.permille, lines = GetWindowTextLengthW(app.log);
    Job job = app.job;
    Tone tone = app.status_tone;
    std::wstring status = app.status;
    for (bool dark_mode : {!dark_at_start, dark_at_start}) {
        SendMessageW(app.theme_button, BM_CLICK, 0, 0);
        if (app.dark_mode_on != dark_mode || app.job != job || app.permille != position || app.status != status ||
            app.status_tone != tone || GetWindowTextLengthW(app.log) != lines || !check_layout()) return false;
        if (job == JOB_RADIO && app.rows[0].note.find(L"Unplug") != std::wstring::npos) return false;
        for (HWND button : {app.ble, app.rgb_on, app.rgb_off, app.solar_button, app.timeout_button})
            if (!!IsWindowEnabled(button) != (!busy() && !app.dfu.count && app.kb.count <= 1)) return false;
        if (!!IsWindowEnabled(app.stage_button) != ((staging() && app.action==BluetoothAction::Stage) || bluetooth_ready())) return false;
        if (!!IsWindowEnabled(app.radio_bt) != ((radio_installing() && !app.pause_stage) || bluetooth_ready())) return false;
        if (!!IsWindowEnabled(app.install) != (keyboard_flash_ready() || (installing() && !app.pause_stage) || bluetooth_ready())) return false;
        if ((flashing() || job == JOB_BLE) && (IsWindowEnabled(app.keep) || IsWindowEnabled(app.rescan) ||
                           IsWindowEnabled(app.flash_kb) || IsWindowEnabled(app.flash_radio))) return false;
    }
    return true;
}

// Opt-in for an isolated desktop. This check replaces its clipboard.
bool check_copy() {
    std::wstring expected = app.activity;
    for (unsigned i=0; i<1100; ++i) {
        auto line = format(L"Bluetooth check %u · café — signed firmware transfer · 0123456789", i);
        expected += L"\r\n" + line;
        append_log(line);
    }
    if ((size_t)GetWindowTextLengthW(app.log) >= expected.size()) return false;
    SendMessageW(app.log, EM_SETSEL, 0, 3);
    int position = app.permille;
    Job active = app.job;
    SendMessageW(app.copy_log, BM_CLICK, 0, 0);
    if (active != app.job || position != app.permille || !OpenClipboard(app.window)) return false;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    auto *data = h ? static_cast<const wchar_t *>(GlobalLock(h)) : nullptr;
    bool ok = data && expected == data;
    if (data) GlobalUnlock(h);
    CloseClipboard();
    return ok;
}
