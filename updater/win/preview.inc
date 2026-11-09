// SPDX-License-Identifier: GPL-2.0-or-later
// Preview builds only (-DK1_PREVIEW): fixed UI states for screenshots. No
// device access; never part of the shipped updater.
void preview_state(const std::wstring &command_line) {
    std::wstring state = L"update";
    size_t at = command_line.find(L"--state=");
    if (at != std::wstring::npos) state = command_line.substr(at + 8);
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
    append_log(L"21:14:02  Bundled keyboard " + widen(K1_BUNDLE_KB_VERSION) + L", radio " + widen(K1_BUNDLE_RADIO_VERSION));
    if (state == L"update" || state == L"radio") {
        keyboard(0x0100, K1_TRANSPORT_BT);
        app.radio = Radio::Known;
        app.radio_version = "0.2.7";
        append_log(L"21:14:03  Keyboard detected, firmware 1.0.0");
        append_log(L"21:14:05  Radio firmware 0.2.7");
    } else if (state == L"current") {
        k1_version v;
        k1_version_parse(K1_BUNDLE_KB_VERSION, &v);
        keyboard((uint16_t)((v.major / 10) << 12 | (v.major % 10) << 8 | v.minor << 4 | v.patch), K1_TRANSPORT_BT);
        app.radio = Radio::Known;
        app.radio_version = K1_BUNDLE_RADIO_VERSION;
        app.keep_settings = true;
    } else if (state == L"usb") {
        keyboard(0x0100, K1_TRANSPORT_USB);
    } else if (state == L"dfu" || state == L"flash" || state == L"failed") {
        app.dfu.count = 1;
        app.dfu.driver_ok = true;
        app.dfu.service = L"WinUSB";
        app.last_keyboard_version = "1.0.0";
        append_log(L"21:15:40  STM32 bootloader detected (WinUSB)");
    } else if (state == L"driver") {
        app.dfu.count = 1;
        append_log(L"21:15:40  STM32 bootloader detected; WinUSB driver not bound");
    }
    if (state == L"flash") {
        app.job = JOB_KEYBOARD;
        append_log(L"21:15:44  Flashing keyboard firmware " + widen(K1_BUNDLE_KB_VERSION) + L", keeping settings");
        append_log(L"21:15:44  Bootloader layout @Internal Flash  /0x08000000/04*016Kg,01*064Kg,01*128Kg");
        append_log(L"21:15:44  Erasing 4 sectors; settings sector kept");
        append_log(L"21:15:46  Writing 81,788 bytes");
        set_status(L"Writing 38 / 80 KiB", palette::text, 364);
    } else if (state == L"radio") {
        app.job = JOB_RADIO;
        append_log(L"21:16:10  Flashing radio firmware " + widen(K1_BUNDLE_RADIO_VERSION));
        append_log(L"21:16:12  Exclusive radio update mode active");
        append_log(L"21:16:13  Transferring 99,220 bytes");
        set_status(L"Transferring block 3,904 / 6,202", palette::text, 620);
    } else if (state == L"failed") {
        set_status(L"Failed: Verify mismatch at 0x08009A00 (read 00, expected 7F)", palette::red, 612);
        append_log(L"21:15:52  FAILED: Verify mismatch at 0x08009A00 (read 00, expected 7F)");
    }
    refresh();
}
