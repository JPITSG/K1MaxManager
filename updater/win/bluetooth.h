// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <windows.h>
#include <string>
#include "k1_ble.h"

constexpr UINT WM_K1_OPEN_BLE = WM_APP + 16;
LRESULT open_ble_on_ui(LPARAM request);
void close_ble_ui();

struct BluetoothResult {
    bool ble_ok = false, usb_expected = false, usb_ok = false;
    std::string message;
};

// Run only on an explicit test request. No firmware or update-mode commands.
BluetoothResult test_bluetooth(HWND window, const k1_hid_io &io, bool usb_expected, k1_bridge *observer,
                               const std::string &usb_radio);
