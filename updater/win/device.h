// SPDX-License-Identifier: GPL-2.0-or-later
// Windows USB access: enumeration, the keyboard's raw HID interface and the
// STM32 system bootloader through WinUSB.
#pragma once
#include <windows.h>
#include <string>
#include "k1core.h"

constexpr uint16_t K1_VID = 0x3434, K1_PID = 0x0A10;
constexpr uint16_t STM32_DFU_VID = 0x0483, STM32_DFU_PID = 0xDF11;

struct KeyboardScan {
    int count = 0;           // Raw HID interfaces (usage page FF60) of 3434:0A10.
    std::wstring raw_path;
    uint16_t bcd = 0;        // USB bcdDevice = QMK DEVICE_VER.
};

struct DfuScan {
    int count = 0;           // Present 0483:DF11 devices.
    bool driver_ok = false;  // Bound to WinUSB.
    std::wstring service;    // Function driver service, empty when none.
};

void scan_keyboard(KeyboardScan &out);
void scan_dfu(DfuScan &out);

class HidPort {
public:
    ~HidPort() { close(); }
    bool open(const std::wstring &path, std::string &error);
    void close();
    int write(const uint8_t *report, unsigned length);
    int read(uint8_t *report, unsigned capacity, int timeout_ms);

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE, read_event_ = nullptr, write_event_ = nullptr;
    unsigned input_length_ = 0, output_length_ = 0;
};

class DfuPort {
public:
    ~DfuPort() { close(); }
    bool open(std::string &error);
    bool read_target(k1_dfu_target &target, std::string &layout, std::string &error);
    int control(uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint8_t *data, uint16_t length);
    void close();

private:
    HANDLE file_ = INVALID_HANDLE_VALUE;
    void *usb_ = nullptr;
};
