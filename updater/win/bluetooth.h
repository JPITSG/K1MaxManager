// SPDX-License-Identifier: MIT
#pragma once
#include <windows.h>
#include <string>
#include "k1_ota.h"
#include "k1_timeouts.h"

constexpr UINT WM_K1_STEP = WM_APP + 17;
constexpr UINT WM_K1_OPEN_BLE = WM_APP + 16;
LRESULT open_ble_on_ui(LPARAM request);
void close_ble_ui();

enum class BluetoothAction { Versions, Test, Off, On, Stage, Install, Radio, Solar, Timeouts };

struct BluetoothVersions {
    std::string keyboard, radio;
    char slot = 0;
    bool verified = false; // The running image's SHA-256 matched the bundle.
};

struct BluetoothResult {
    bool ble_ok = false, usb_expected = false, usb_ok = false;
    std::string message;
    BluetoothVersions versions{};
    k1_settings_job settings{};
};

// Only Versions can run automatically. All operations serialize with USB.
BluetoothResult run_bluetooth(HWND window, BluetoothAction action, const k1_hid_io &io, bool usb_expected, k1_bridge *observer,
                               const std::string &usb_radio, const k1_stage_job *stage, bool (*activate)(void *), const uint8_t *factory_hash, k1_settings_job *settings);
