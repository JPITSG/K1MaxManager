// SPDX-License-Identifier: GPL-2.0-or-later
#include "device.h"
#include <setupapi.h>
#include <winusb.h>
#include <cwchar>
#include <vector>

extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
}

namespace {

const GUID usb_device_interface = {0xA5DCBF10, 0x6530, 0x11D2, {0x90, 0x1F, 0x00, 0xC0, 0x4F, 0xB9, 0x51, 0xED}};

std::wstring lower(std::wstring s) {
    for (auto &c : s) c = (wchar_t)towlower(c);
    return s;
}

/* Calls fn(path) for each present interface of the class until it returns true. */
template <typename F> void each_interface(const GUID &guid, F fn) {
    HDEVINFO set = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return;
    for (DWORD i = 0;; ++i) {
        SP_DEVICE_INTERFACE_DATA data = {};
        data.cbSize = sizeof(data);
        if (!SetupDiEnumDeviceInterfaces(set, nullptr, &guid, i, &data)) break;
        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &data, nullptr, 0, &needed, nullptr);
        if (!needed) continue;
        std::vector<BYTE> buffer(needed);
        auto *detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W *>(buffer.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &data, detail, needed, nullptr, nullptr)) continue;
        if (fn(std::wstring(detail->DevicePath))) break;
    }
    SetupDiDestroyDeviceInfoList(set);
}

bool is_stm32_dfu(const std::wstring &path) { return lower(path).find(L"vid_0483&pid_df11") != std::wstring::npos; }

bool parse_guid(const wchar_t *text, GUID &out) {
    unsigned long d1;
    unsigned d2, d3, b[8];
    if (swscanf(text, L"{%8lx-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x}", &d1, &d2, &d3, &b[0], &b[1], &b[2], &b[3], &b[4], &b[5],
                &b[6], &b[7]) != 11)
        return false;
    out.Data1 = d1;
    out.Data2 = (unsigned short)d2;
    out.Data3 = (unsigned short)d3;
    for (int i = 0; i < 8; ++i) out.Data4[i] = (unsigned char)b[i];
    return true;
}

/* WinUSB is loaded on demand so the executable starts without it. */
struct WinUsbApi {
    decltype(&WinUsb_Initialize) Initialize = nullptr;
    decltype(&WinUsb_Free) Free = nullptr;
    decltype(&WinUsb_ControlTransfer) ControlTransfer = nullptr;
    decltype(&WinUsb_GetDescriptor) GetDescriptor = nullptr;
    decltype(&WinUsb_SetPipePolicy) SetPipePolicy = nullptr;
    bool loaded = false;
    bool load() {
        if (loaded) return true;
        HMODULE dll = LoadLibraryExW(L"winusb.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dll) return false;
        Initialize = reinterpret_cast<decltype(Initialize)>(reinterpret_cast<void *>(GetProcAddress(dll, "WinUsb_Initialize")));
        Free = reinterpret_cast<decltype(Free)>(reinterpret_cast<void *>(GetProcAddress(dll, "WinUsb_Free")));
        ControlTransfer = reinterpret_cast<decltype(ControlTransfer)>(reinterpret_cast<void *>(GetProcAddress(dll, "WinUsb_ControlTransfer")));
        GetDescriptor = reinterpret_cast<decltype(GetDescriptor)>(reinterpret_cast<void *>(GetProcAddress(dll, "WinUsb_GetDescriptor")));
        SetPipePolicy = reinterpret_cast<decltype(SetPipePolicy)>(reinterpret_cast<void *>(GetProcAddress(dll, "WinUsb_SetPipePolicy")));
        loaded = Initialize && Free && ControlTransfer && GetDescriptor && SetPipePolicy;
        return loaded;
    }
} winusb;

std::string narrow(const std::wstring &w) {
    std::string s;
    for (wchar_t c : w) s += c >= 0x20 && c < 0x7F ? (char)c : '?';
    return s;
}

} // namespace

void scan_keyboard(KeyboardScan &out) {
    out = KeyboardScan();
    GUID hid;
    HidD_GetHidGuid(&hid);
    each_interface(hid, [&](const std::wstring &path) {
        if (lower(path).find(L"vid_3434&pid_0a10") == std::wstring::npos) return false;
        /* Zero access: attributes and capabilities only, even for OS-owned interfaces. */
        HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        HIDD_ATTRIBUTES attributes = {};
        attributes.Size = sizeof(attributes);
        PHIDP_PREPARSED_DATA preparsed = nullptr;
        HIDP_CAPS caps = {};
        bool raw = HidD_GetAttributes(h, &attributes) && attributes.VendorID == K1_VID && attributes.ProductID == K1_PID &&
                   HidD_GetPreparsedData(h, &preparsed) && HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS &&
                   caps.UsagePage == 0xFF60 && caps.Usage == 0x61;
        if (preparsed) HidD_FreePreparsedData(preparsed);
        CloseHandle(h);
        if (raw) {
            ++out.count;
            out.raw_path = path;
            out.bcd = attributes.VersionNumber;
        }
        return false;
    });
}

void scan_dfu(DfuScan &out) {
    out = DfuScan();
    HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) return;
    for (DWORD i = 0;; ++i) {
        SP_DEVINFO_DATA info = {};
        info.cbSize = sizeof(info);
        if (!SetupDiEnumDeviceInfo(set, i, &info)) break;
        wchar_t ids[2048] = {};
        if (!SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_HARDWAREID, nullptr, reinterpret_cast<PBYTE>(ids),
                                               sizeof(ids) - 2 * sizeof(wchar_t), nullptr))
            continue;
        bool match = false;
        for (const wchar_t *id = ids; *id; id += wcslen(id) + 1)
            if (lower(id).find(L"usb\\vid_0483&pid_df11") != std::wstring::npos) match = true;
        if (!match) continue;
        ++out.count;
        wchar_t service[128] = {};
        if (SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_SERVICE, nullptr, reinterpret_cast<PBYTE>(service),
                                              sizeof(service) - sizeof(wchar_t), nullptr))
            out.service = service;
        else
            out.service.clear();
        out.driver_ok = _wcsicmp(out.service.c_str(), L"WinUSB") == 0;
    }
    SetupDiDestroyDeviceInfoList(set);
}

/* ---- HID ------------------------------------------------------------------ */

bool HidPort::open(const std::wstring &path, std::string &error) {
    close();
    handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                          FILE_FLAG_OVERLAPPED, nullptr);
    if (handle_ == INVALID_HANDLE_VALUE) {
        error = "Cannot open the keyboard's raw HID interface (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    PHIDP_PREPARSED_DATA preparsed = nullptr;
    HIDP_CAPS caps = {};
    if (!HidD_GetPreparsedData(handle_, &preparsed) || HidP_GetCaps(preparsed, &caps) != HIDP_STATUS_SUCCESS) {
        if (preparsed) HidD_FreePreparsedData(preparsed);
        close();
        error = "Cannot read raw HID capabilities";
        return false;
    }
    HidD_FreePreparsedData(preparsed);
    input_length_ = caps.InputReportByteLength;
    output_length_ = caps.OutputReportByteLength;
    if (input_length_ != K1_REPORT_SIZE || output_length_ != K1_REPORT_SIZE) {
        close();
        error = "Unexpected raw HID report size";
        return false;
    }
    read_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    write_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HidD_FlushQueue(handle_);
    return true;
}

void HidPort::close() {
    if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
    if (read_event_) CloseHandle(read_event_);
    if (write_event_) CloseHandle(write_event_);
    handle_ = INVALID_HANDLE_VALUE;
    read_event_ = write_event_ = nullptr;
}

int HidPort::write(const uint8_t *report, unsigned length) {
    if (handle_ == INVALID_HANDLE_VALUE || length != output_length_) return -1;
    OVERLAPPED ov = {};
    ov.hEvent = write_event_;
    ResetEvent(write_event_);
    DWORD done = 0;
    if (!WriteFile(handle_, report, length, nullptr, &ov)) {
        if (GetLastError() != ERROR_IO_PENDING) return -1;
        if (WaitForSingleObject(write_event_, 2000) != WAIT_OBJECT_0) {
            CancelIoEx(handle_, &ov);
            GetOverlappedResult(handle_, &ov, &done, TRUE);
            return -1;
        }
    }
    if (!GetOverlappedResult(handle_, &ov, &done, FALSE)) return -1;
    return (int)done;
}

int HidPort::read(uint8_t *report, unsigned capacity, int timeout_ms) {
    if (handle_ == INVALID_HANDLE_VALUE) return -1;
    uint8_t buffer[64] = {};
    OVERLAPPED ov = {};
    ov.hEvent = read_event_;
    ResetEvent(read_event_);
    DWORD done = 0;
    if (!ReadFile(handle_, buffer, input_length_, nullptr, &ov)) {
        if (GetLastError() != ERROR_IO_PENDING) return -1;
        DWORD wait = WaitForSingleObject(read_event_, timeout_ms < 0 ? 0 : (DWORD)timeout_ms);
        if (wait == WAIT_TIMEOUT) {
            CancelIoEx(handle_, &ov);
            /* A report that completed just before cancellation is kept. */
            if (!GetOverlappedResult(handle_, &ov, &done, TRUE) || !done) return 0;
        } else if (wait != WAIT_OBJECT_0) {
            return -1;
        }
    }
    if (!done && !GetOverlappedResult(handle_, &ov, &done, FALSE)) return -1;
    unsigned n = done < capacity ? done : capacity;
    memcpy(report, buffer, n);
    return (int)n;
}

/* ---- WinUSB / DFU --------------------------------------------------------- */

bool DfuPort::open(std::string &error) {
    close();
    if (!winusb.load()) {
        error = "winusb.dll is unavailable";
        return false;
    }
    std::vector<std::wstring> paths;
    each_interface(usb_device_interface, [&](const std::wstring &path) {
        if (is_stm32_dfu(path)) paths.push_back(path);
        return false;
    });
    /* Driver packages (Zadig, QMK Toolbox) also register their own interface GUIDs. */
    HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (set != INVALID_HANDLE_VALUE) {
        for (DWORD i = 0;; ++i) {
            SP_DEVINFO_DATA info = {};
            info.cbSize = sizeof(info);
            if (!SetupDiEnumDeviceInfo(set, i, &info)) break;
            HKEY key = SetupDiOpenDevRegKey(set, &info, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
            if (key == reinterpret_cast<HKEY>(INVALID_HANDLE_VALUE)) continue;
            wchar_t value[1024] = {};
            DWORD size = sizeof(value) - 2 * sizeof(wchar_t), type = 0;
            if (RegQueryValueExW(key, L"DeviceInterfaceGUIDs", nullptr, &type, reinterpret_cast<BYTE *>(value), &size) != ERROR_SUCCESS) {
                size = sizeof(value) - 2 * sizeof(wchar_t);
                if (RegQueryValueExW(key, L"DeviceInterfaceGUID", nullptr, &type, reinterpret_cast<BYTE *>(value), &size) != ERROR_SUCCESS)
                    value[0] = 0;
            }
            RegCloseKey(key);
            for (const wchar_t *text = value; *text; text += wcslen(text) + 1) {
                GUID guid;
                if (!parse_guid(text, guid)) continue;
                each_interface(guid, [&](const std::wstring &path) {
                    if (is_stm32_dfu(path)) paths.push_back(path);
                    return false;
                });
            }
        }
        SetupDiDestroyDeviceInfoList(set);
    }
    if (paths.empty()) {
        error = "STM32 bootloader not found";
        return false;
    }
    for (const auto &path : paths) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
        if (file == INVALID_HANDLE_VALUE) continue;
        WINUSB_INTERFACE_HANDLE usb = nullptr;
        if (winusb.Initialize(file, &usb)) {
            file_ = file;
            usb_ = usb;
            ULONG timeout = 5000;
            winusb.SetPipePolicy(usb, 0, PIPE_TRANSFER_TIMEOUT, sizeof(timeout), &timeout);
            return true;
        }
        CloseHandle(file);
    }
    error = "STM32 bootloader found, but WinUSB cannot open it; bind the WinUSB driver (see Help)";
    return false;
}

bool DfuPort::read_target(k1_dfu_target &target, std::string &layout, std::string &error) {
    UCHAR header[9] = {};
    ULONG got = 0;
    if (!winusb.GetDescriptor(usb_, 2, 0, 0, header, sizeof(header), &got) || got < 9) {
        error = "Cannot read the bootloader configuration descriptor";
        return false;
    }
    unsigned total = header[2] | header[3] << 8;
    if (total < 9 || total > 1024) {
        error = "Invalid bootloader configuration descriptor";
        return false;
    }
    std::vector<UCHAR> config(total);
    if (!winusb.GetDescriptor(usb_, 2, 0, 0, config.data(), total, &got) || got != total ||
        !k1_dfu_parse_config(config.data(), got, &target.descriptor)) {
        error = "Device does not present a DFU-mode interface";
        return false;
    }
    UCHAR text[256] = {};
    if (!target.descriptor.string_index ||
        !winusb.GetDescriptor(usb_, 3, target.descriptor.string_index, 0x0409, text, sizeof(text), &got) || got < 2) {
        error = "Cannot read the bootloader memory layout";
        return false;
    }
    std::wstring wide;
    for (ULONG i = 2; i + 1 < got && i + 1 < text[0]; i += 2) wide += (wchar_t)(text[i] | text[i + 1] << 8);
    layout = narrow(wide);
    if (!k1_dfuse_parse_layout(layout.c_str(), &target.layout)) {
        error = "Unrecognized bootloader memory layout: " + layout;
        return false;
    }
    return true;
}

int DfuPort::control(uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint8_t *data, uint16_t length) {
    if (!usb_) return -1;
    WINUSB_SETUP_PACKET packet = {};
    packet.RequestType = type;
    packet.Request = request;
    packet.Value = value;
    packet.Index = index;
    packet.Length = length;
    ULONG done = 0;
    if (!winusb.ControlTransfer(usb_, packet, data, length, &done, nullptr)) return -1;
    return (int)done;
}

void DfuPort::close() {
    if (usb_) winusb.Free(usb_);
    if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
    usb_ = nullptr;
    file_ = INVALID_HANDLE_VALUE;
}
