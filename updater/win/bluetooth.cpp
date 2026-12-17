// SPDX-License-Identifier: MIT
// Native Windows Runtime GATT client. All waits run on the updater worker.
#define NOMINMAX
#include "bluetooth.h"
#include "ble_discovery.h"
#include "bundle.h"
#include "owner.h"
#include "k1_ota.h"
#include <bcrypt.h>
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>
// MinGW typedefs RPC boolean as BYTE, which would otherwise define two
// identical WinRT IReference specializations. WinRT Boolean is a one-byte bool.
#ifdef __MINGW32__
#define boolean bool
#endif
#include <windows.devices.bluetooth.h>
#include <windows.devices.enumeration.h>
#include <windows.devices.bluetooth.genericattributeprofile.h>
#include <robuffer.h>
#ifdef __MINGW32__
#undef boolean
#endif
#include <cstdio>
#include <vector>

namespace ble {
namespace B = ABI::Windows::Devices::Bluetooth;
namespace G = B::GenericAttributeProfile;
namespace E = ABI::Windows::Devices::Enumeration;
namespace S = ABI::Windows::Storage::Streams;
namespace F = ABI::Windows::Foundation;
using Microsoft::WRL::ComPtr;
using Windows::Storage::Streams::IBufferByteAccess;
template<class T> using Op = ComPtr<F::IAsyncOperation<T>>;
template<class T> using List = ComPtr<F::Collections::IVectorView<T *>>;

// MinGW's bluetooth.idl only forward-declares these two Windows interfaces.
// Vtable prefixes from Windows.Devices.Bluetooth metadata (contracts 2 and 4).
struct PairedSelector : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetDeviceSelectorFromPairingState(bool paired, HSTRING *out) = 0;
};
constexpr GUID selector_id = {0x5f12c06b,0x3bac,0x43e8,{0xad,0x16,0x56,0x32,0x71,0xbd,0x41,0xc2}};
struct ServiceDiscovery : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_DeviceAccessInformation(E::IDeviceAccessInformation **) = 0;
    virtual HRESULT STDMETHODCALLTYPE RequestAccessAsync(F::IAsyncOperation<E::DeviceAccessStatus> **) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetGattServicesAsync(F::IAsyncOperation<G::GattDeviceServicesResult *> **) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetGattServicesWithCacheModeAsync(B::BluetoothCacheMode mode,
        F::IAsyncOperation<G::GattDeviceServicesResult *> **result) = 0;
};
constexpr GUID discovery_id = {0xaee9e493,0x44ac,0x40dc,{0xaf,0x33,0xb2,0xc1,0x3c,0x01,0xca,0x46}};

// Optional Windows 11 interfaces. MinGW lacks the definitions. These
// vtable prefixes and IIDs follow Windows.Devices.Bluetooth metadata.
struct RateRequest : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Status(INT32 *) = 0;
};
struct Device6 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetConnectionParameters(IInspectable **) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetConnectionPhy(IInspectable **) = 0;
    virtual HRESULT STDMETHODCALLTYPE RequestPreferredConnectionParameters(IInspectable *, RateRequest **) = 0;
};
struct RateStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Balanced(IInspectable **) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ThroughputOptimized(IInspectable **) = 0;
};
constexpr GUID device6_id = {0xca7190ef,0x0cae,0x573c,{0xa1,0xca,0xe1,0xfc,0x5b,0xfc,0x39,0xe2}};
constexpr GUID rate_id = {0x0e3e8edc,0x2751,0x55aa,{0xa8,0x38,0x8f,0xae,0xee,0x81,0x8d,0x72}};

constexpr GUID standard(unsigned short uuid) {
    return {uuid, 0, 0x1000, {0x80,0,0,0x80,0x5f,0x9b,0x34,0xfb}};
}
constexpr GUID vendor(unsigned short suffix) {
    return {0x00010203, 0x0405, 0x0607, {8,9,10,11,12,13,(BYTE)(suffix >> 8),(BYTE)suffix}};
}

struct String {
    HSTRING value = nullptr;
    String() = default;
    String(const String &) = delete;
    ~String() { WindowsDeleteString(value); }
};

void check(HRESULT hr, const char *where) {
    if (FAILED(hr)) {
        char error[150];
        snprintf(error, sizeof(error), "%s (Windows 0x%08lX)", where, (unsigned long)hr);
        throw Failure{error, hr == E_ACCESSDENIED ? Issue::Access :
                       hr == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) ? Issue::Sharing : Issue::Other};
    }
}

template<class T> ComPtr<T> factory(const wchar_t *name) {
    String id;
    check(WindowsCreateString(name, (UINT32)wcslen(name), &id.value), "Create class name");
    ComPtr<T> result;
    check(RoGetActivationFactory(id.value, IID_PPV_ARGS(result.GetAddressOf())), "Windows Bluetooth APIs unavailable");
    return result;
}

struct Startup {
    ULONGLONG until = 0;
    const k1_stage_job *job = nullptr;
    void check_wait(const char *step) const {
        if (job && job->pause(job->ctx)) throw Failure{"Paused. No further requests sent."};
        if (until && GetTickCount64() >= until)
            throw Failure{std::string(step) + " timed out. Check the BT slot, tap Shift once and retry."};
    }
};

template<class T, class R> void finish(Op<T> &op, R *result, const char *step, const Startup &limit) {
    if (!op) throw Failure{step};
    ComPtr<IAsyncInfo> info;
    check(op.As(&info), step);
    ULONGLONG start = GetTickCount64();
    for (;;) {
        try { limit.check_wait(step); }
        catch (const Failure &) { info->Cancel(); throw; }
        AsyncStatus status;
        check(info->get_Status(&status), step);
        if (status != Started) break;
        if (GetTickCount64() - start >= 10000) {
            info->Cancel();
            throw Failure{std::string(step) + " timed out"};
        }
        Sleep(10);
    }
    check(op->GetResults(result), step);
}

void check_gatt(G::GattCommunicationStatus status, const char *where) {
    if (status != G::GattCommunicationStatus_Success) {
        const char *reason = status == G::GattCommunicationStatus_Unreachable ? "unreachable" :
                             status == G::GattCommunicationStatus_AccessDenied ? "access denied" : "protocol error";
        throw Failure{std::string(where) + ": " + reason,
                      status == G::GattCommunicationStatus_AccessDenied ? Issue::Access : Issue::Other};
    }
}

template<class T, class U> ComPtr<T> unique_uuid(const List<U> &items, const GUID &uuid, const char *where) {
    unsigned count;
    check(items->get_Size(&count), where);
    ComPtr<T> match;
    for (unsigned i = 0; i < count; ++i) {
        ComPtr<T> item;
        GUID id;
        check(items->GetAt(i, &item), where);
        check(item->get_Uuid(&id), where);
        if (id != uuid) continue;
        if (match) throw Failure{std::string("Duplicate ") + where};
        match = item;
    }
    if (!match) throw Failure{std::string("Missing ") + where};
    return match;
}

struct OpenRequest {
    HSTRING id;
    Op<B::BluetoothLEDevice *> operation;
    G::IGattDeviceService3 *service = nullptr;
    Op<E::DeviceAccessStatus> access = {};
};
bool ui_initialized;

ComPtr<B::IBluetoothLEDevice> paired_keyboard(HWND window, std::wstring &identity, const Startup &limit) {
    auto bluetooth = factory<B::IBluetoothLEDeviceStatics>(L"Windows.Devices.Bluetooth.BluetoothLEDevice");
    ComPtr<PairedSelector> selector;
    check(bluetooth->QueryInterface(selector_id, (void **)selector.GetAddressOf()), "Paired device selector");
    String filter;
    check(selector->GetDeviceSelectorFromPairingState(true, &filter.value), "Select paired devices");
    auto devices = factory<E::IDeviceInformationStatics>(L"Windows.Devices.Enumeration.DeviceInformation");
    Op<E::DeviceInformationCollection *> query;
    check(devices->FindAllAsyncAqsFilter(filter.value, &query), "Find paired Bluetooth devices");
    List<E::DeviceInformation> results;
    finish(query, results.GetAddressOf(), "Find paired Bluetooth devices", limit);
    UINT32 count;
    check(results->get_Size(&count), "Count paired devices");
    String id;
    for (UINT32 i = 0; i < count; ++i) {
        ComPtr<E::IDeviceInformation> item;
        check(results->GetAt(i, &item), "Read paired device");
        String name;
        check(item->get_Name(&name.value), "Read device name");
        if (_wcsicmp(WindowsGetStringRawBuffer(name.value, nullptr), L"Keychron K1 Max")) continue;
        if (id.value) throw Failure{"Multiple paired K1 Max devices. No write sent."};
        check(item->get_Id(&id.value), "Get K1 Max ID");
    }
    if (!id.value) throw Failure{"No paired Keychron K1 Max. Pair in Windows and select its BT slot."};

    pin_keyboard(identity, WindowsGetStringRawBuffer(id.value, nullptr));

    // FromIdAsync must start on the UI thread for Windows consent. The
    // operation is agile and the worker owns its wait and the resulting device.
    OpenRequest request{id.value, {}};
    check((HRESULT)SendMessageW(window, WM_K1_OPEN_BLE, 0, (LPARAM)&request), "Open paired K1 Max");
    ComPtr<B::IBluetoothLEDevice> device;
    finish(request.operation, device.GetAddressOf(), "Open paired K1 Max", limit);
    if (!device) throw Failure{"Windows denied access to the paired K1 Max"};
    return device;
}

List<G::GattDeviceService> services(B::IBluetoothLEDevice *device, const Startup &limit) {
    ComPtr<ServiceDiscovery> client;
    check(device->QueryInterface(discovery_id, (void **)client.GetAddressOf()), "GATT discovery requires Windows 10 1703 or later");
    Op<G::GattDeviceServicesResult *> query;
    check(client->GetGattServicesWithCacheModeAsync(B::BluetoothCacheMode_Uncached, &query), "Discover GATT services");
    ComPtr<G::IGattDeviceServicesResult> result;
    finish(query, result.GetAddressOf(), "Discover GATT services", limit);
    G::GattCommunicationStatus status;
    check(result->get_Status(&status), "Discover GATT services");
    check_gatt(status, "Discover GATT services");
    List<G::GattDeviceService> list;
    check(result->get_Services(&list), "Get GATT services");
    return list;
}

List<G::GattCharacteristic> characteristics(const ComPtr<G::IGattDeviceService> &service, const Startup &limit,
                                           const char *where, const GUID *uuid = nullptr) {
    ComPtr<G::IGattDeviceService3> client;
    check(service.As(&client), where);
    Op<G::GattCharacteristicsResult *> query;
    if (uuid)
        check(client->GetCharacteristicsForUuidWithCacheModeAsync(*uuid, B::BluetoothCacheMode_Uncached, &query), where);
    else
        check(client->GetCharacteristicsWithCacheModeAsync(B::BluetoothCacheMode_Uncached, &query), where);
    ComPtr<G::IGattCharacteristicsResult> result;
    finish(query, result.GetAddressOf(), where, limit);
    G::GattCommunicationStatus status;
    check(result->get_Status(&status), where);
    check_gatt(status, where);
    List<G::GattCharacteristic> list;
    check(result->get_Characteristics(&list), where);
    return list;
}

std::vector<uint8_t> read_value(G::IGattCharacteristic *item, const char *where, const Startup &limit) {
    Op<G::GattReadResult *> query;
    check(item->ReadValueWithCacheModeAsync(B::BluetoothCacheMode_Uncached, &query), where);
    ComPtr<G::IGattReadResult> result;
    finish(query, result.GetAddressOf(), where, limit);
    G::GattCommunicationStatus status;
    check(result->get_Status(&status), where);
    check_gatt(status, where);
    ComPtr<S::IBuffer> buffer;
    check(result->get_Value(&buffer), where);
    if (!buffer) throw Failure{std::string(where) + ": empty reply"};
    UINT32 size;
    check(buffer->get_Length(&size), where);
    if (!size || size > 512) throw Failure{std::string(where) + ": invalid size"};
    ComPtr<IBufferByteAccess> bytes;
    check(buffer.As(&bytes), where);
    BYTE *data;
    check(bytes->Buffer(&data), where);
    return {data, data+size};
}

void write_value(G::IGattCharacteristic *item, const uint8_t *frame, unsigned length, const char *step, const Startup &limit) {
    auto buffers = factory<S::IBufferFactory>(L"Windows.Storage.Streams.Buffer");
    ComPtr<S::IBuffer> buffer;
    check(buffers->Create(length, &buffer), "Allocate test data");
    ComPtr<IBufferByteAccess> bytes;
    check(buffer.As(&bytes), "Prepare test data");
    BYTE *data;
    check(bytes->Buffer(&data), "Prepare test data");
    memcpy(data, frame, length);
    check(buffer->put_Length(length), "Prepare test data");
    Op<G::GattCommunicationStatus> op;
    check(item->WriteValueWithOptionAsync(buffer.Get(), G::GattWriteOption_WriteWithoutResponse, &op), step);
    G::GattCommunicationStatus status;
    finish(op, &status, step, limit);
    check_gatt(status, step);
}

template<class T> void close_object(ComPtr<T> &object) {
    if (!object) return;
    ComPtr<F::IClosable> close;
    if (SUCCEEDED(object.As(&close))) close->Close();
    object.Reset();
}

struct Session {
    const k1_hid_io &io;
    BluetoothAction action;
    k1_bridge *observer;
    const std::string &usb_radio;
    const k1_stage_job *stage;
    ComPtr<B::IBluetoothLEDevice> device;
    ComPtr<G::IGattDeviceService> control;
    ComPtr<G::IGattCharacteristic> mailbox;
    HWND window;
    std::wstring identity;
    OwnerKey *owner;
    const uint8_t *factory_hash;
    bool signing;
    std::string revision;
    bool (*activate)(void *);
    k1_settings_job *settings;
    ULONGLONG started = GetTickCount64();
    Startup limit = {};
    ComPtr<RateRequest> preferred = {};
    bool updating() const {
        return action == BluetoothAction::Install || action == BluetoothAction::Stage || action == BluetoothAction::Radio;
    }
    void log(const std::string &text) {
        auto line = updating() ? "[+" + std::to_string(GetTickCount64()-started) + " ms] " + text : text;
        io.log(io.ctx, K1_LOG_INFO, line.c_str());
    }
    void step(k1_update_step phase, unsigned done=0, unsigned total=0) {
        if (!updating()) return;
        // A responsive keyboard ends the shared discovery + wake deadline.
        // Renew only on actual progress during the signed header exchange.
        if (phase == K1_ACCEPTED) limit.until=0;
        if (phase == K1_HEADER || phase == K1_DIGEST || phase == K1_POWER || phase == K1_READY)
            limit.until = GetTickCount64()+15000;
        PostMessageW(window, WM_K1_STEP, phase, MAKELPARAM(done,total));
    }
    void disconnect() {
        mailbox.Reset();
        close_object(control);
        close_object(preferred);
        close_object(device);
    }
    ~Session() { disconnect(); }
};

void request_rate(Session &s) {
    ComPtr<Device6> device;
    ComPtr<RateStatics> rates;
    ComPtr<IInspectable> params;
    String name;
    static constexpr wchar_t type[] = L"Windows.Devices.Bluetooth.BluetoothLEPreferredConnectionParameters";
    if (FAILED(s.device->QueryInterface(device6_id,(void **)device.GetAddressOf())) ||
        FAILED(WindowsCreateString(type, (UINT32)wcslen(type), &name.value)) ||
        FAILED(RoGetActivationFactory(name.value,rate_id,(void **)rates.GetAddressOf())) ||
        FAILED(rates->get_ThroughputOptimized(&params)) || !params ||
        FAILED(device->RequestPreferredConnectionParameters(params.Get(),&s.preferred)) || !s.preferred) {
        s.log("BLE: using default connection parameters. Windows throughput request unavailable.");
        return;
    }
    INT32 status = 0;
    if (SUCCEEDED(s.preferred->get_Status(&status)) && status == 1)
        s.log("BLE: Windows accepted temporary high throughput.");
    else {
        s.log("BLE: using default connection parameters. Request status " + std::to_string(status) + ".");
        close_object(s.preferred);
    }
}

void progress(void *ctx, k1_update_step phase, unsigned done, unsigned total) {
    static_cast<Session *>(ctx)->step(phase,done,total);
}

int receive(void *ctx, uint8_t *value) {
    auto &s = *static_cast<Session *>(ctx);
    try {
        s.limit.check_wait("Keyboard reply");
        auto bytes = read_value(s.mailbox.Get(), s.action == BluetoothAction::Test ? "Read 2B15" : "Read 2B12", s.limit);
        if (bytes.size() <= K1_BLE_SIZE) memcpy(value, bytes.data(), bytes.size());
        return (int)bytes.size();
    } catch (const Failure &e) {
        s.log(e.message);
        return -1;
    }
}

bool transmit(void *ctx, const uint8_t *value, unsigned length) {
    auto &s = *static_cast<Session *>(ctx);
    try {
        s.limit.check_wait("Keyboard request");
        write_value(s.mailbox.Get(), value, length, s.action == BluetoothAction::Test ? "Write 2B15" : "Write 2B12", s.limit);
        return true;
    } catch (const Failure &e) {
        s.log(e.message);
        return false;
    }
}

bool observe(void *ctx, const uint8_t *expected) {
    auto &s = *static_cast<Session *>(ctx);
    if (k1_bridge_check_ble(s.observer, expected) == K1_OK) return true;
    s.log(s.observer->error);
    return false;
}

struct Discovery {
    Session &s;
    const bool initial;
    void log(const std::string &line) { s.log(line); }
    void disconnect() { s.disconnect(); }
    void wait_for_retry() {
        for (int i = 0; i < 10; ++i) {
            s.limit.check_wait("Reopen Bluetooth control service");
            Sleep(50);
        }
        s.limit.check_wait("Reopen Bluetooth control service");
    }
    bool open_paired();
    bool may_connect() const { return initial && (s.updating() || s.settings); }
    std::string identify(bool connected);
    void request_access();
    void open_shared();
    void find_mailbox();
    void secure_mailbox();
};

bool Discovery::open_paired() {
    s.log("BLE: looking for one paired Keychron K1 Max.");
    s.step(K1_FIND);
    s.device = paired_keyboard(s.window, s.identity, s.limit);
    B::BluetoothConnectionStatus status;
    check(s.device->get_ConnectionStatus(&status), "Check Bluetooth connection");
    return status == B::BluetoothConnectionStatus_Connected;
}

std::string Discovery::identify(bool connected) {
    s.step(K1_SERVICES);
    if (connected && s.updating()) request_rate(s);
    s.log(connected ? "BLE: discovering services directly from the paired keyboard." :
                      "BLE: requesting a connection through uncached service discovery.");
    auto list = services(s.device.Get(),s.limit);
    if (!connected) request_rate(s);
    s.step(K1_IDENTITY);
    s.log("BLE: services discovered. Reading model and revision.");
    auto info = unique_uuid<G::IGattDeviceService>(list, standard(0x180A), "Device Information service");
    auto details = characteristics(info, s.limit, "Discover Device Information (180A)");
    auto field = [&](unsigned short id, const char *name) {
        auto item = unique_uuid<G::IGattCharacteristic>(details, standard(id), name);
        return read_value(item.Get(), name,s.limit);
    };
    auto pnp = field(0x2A50, "PnP ID");
    if (s.updating()) s.log("BLE: received the PnP ID. Reading model.");
    auto model = field(0x2A24, "Model number");
    if (s.updating()) s.log("BLE: received the model. Reading radio version.");
    auto revision = field(0x2A26, "Radio firmware revision");
    details.Reset();
    if (pnp.size() == 7) {
        char line[100];
        snprintf(line, sizeof(line), "BLE: PnP source %u, VID %02X%02X, PID %02X%02X.", pnp[0], pnp[2], pnp[1], pnp[4], pnp[3]);
        s.log(line);
    }
    const std::string version(revision.begin(), revision.end());
    if (!k1_ble_identity(pnp.data(), pnp.size(), model.data(), model.size(), revision.data(), revision.size())) {
        char line[128];
        snprintf(line, sizeof(line), "BLE: model length %u, revision bytes %02X %02X %02X %02X %02X.",
                 (unsigned)model.size(), revision[0], revision.size()>1 ? revision[1] : 0,
                 revision.size()>2 ? revision[2] : 0, revision.size()>3 ? revision[3] : 0, revision.size()>4 ? revision[4] : 0);
        s.log(line);
        throw Failure{"Unexpected K1 Max model, PnP ID or radio version. No write sent."};
    }
    s.log("BLE: K1 Max ANSI RGB, radio " + version + ".");
    if (s.observer && s.usb_radio != version) {
        s.log("USB: radio version missing or differs from Bluetooth. Skipping SPI query. Rescan and retry.");
        s.observer = nullptr;
    }
    bool test = s.action == BluetoothAction::Test;
    bool supported = supports_info(version);
    if (s.action != BluetoothAction::Versions || supported)
        s.control = unique_uuid<G::IGattDeviceService>(list, vendor(0x1912), "vendor service ending in 1912");
    close_object(info);
    if (s.action == BluetoothAction::Versions && !supported) return version;
    if (s.updating() && !supported)
        throw Failure{"Update requires radio 0.3.0, 0.3.1 or 0.3.2."};
    if (s.settings && !supported) throw Failure{"Keyboard settings require radio 0.3.0 or later."};
    if (!test && version != "0.2.9" && !supported)
        throw Failure{"Update both chips over USB for Bluetooth RGB."};
    return version;
}

void Discovery::request_access() {
    s.limit.check_wait("Request access to 1912");
    ComPtr<G::IGattDeviceService3> client;
    check(s.control.As(&client), "Get Bluetooth service 1912");
    s.log("BLE: requesting Windows permission for service 1912.");
    OpenRequest request{nullptr, {}, client.Get()};
    check((HRESULT)SendMessageW(s.window, WM_K1_OPEN_BLE, 0, (LPARAM)&request), "Request access to 1912");
    E::DeviceAccessStatus access;
    finish(request.access, &access, "Request access to 1912", s.limit);
    if (access == E::DeviceAccessStatus_DeniedByUser) throw Failure{"Bluetooth access to 1912 denied by user."};
    if (access == E::DeviceAccessStatus_DeniedBySystem) throw Failure{"Windows denied access to Bluetooth service 1912 (DeniedBySystem)."};
    if (access != E::DeviceAccessStatus_Allowed) throw Failure{"Windows did not grant access to Bluetooth service 1912."};
}

void Discovery::open_shared() {
    s.limit.check_wait("Open shared Bluetooth service 1912");
    s.log("BLE: opening service 1912 for shared read/write.");
    ComPtr<G::IGattDeviceService3> client;
    check(s.control.As(&client), "Get Bluetooth service 1912");
    Op<G::GattOpenStatus> op;
    const char *step = "Open shared Bluetooth service 1912";
    check(client->OpenAsync(G::GattSharingMode_SharedReadAndWrite, &op), step);
    G::GattOpenStatus status;
    finish(op, &status, step, s.limit);
    switch (status) {
    case G::GattOpenStatus_Success:
        return;
    case G::GattOpenStatus_AlreadyOpened:
        s.log("BLE: Windows reports service 1912 already open.");
        return;
    case G::GattOpenStatus_SharingViolation:
        throw Failure{"Bluetooth service 1912 is busy. Close other keyboard tools and retry."};
    case G::GattOpenStatus_AccessDenied:
        throw Failure{"Windows denied shared access to Bluetooth service 1912."};
    case G::GattOpenStatus_NotFound:
        throw Failure{"Bluetooth service 1912 disappeared. Check the BT slot and retry."};
    default:
        throw Failure{"Windows could not open shared Bluetooth service 1912."};
    }
}

void Discovery::find_mailbox() {
    bool test = s.action == BluetoothAction::Test;
    const GUID uuid = vendor(test ? 0x2B15 : 0x2B12);
    const char *step = test ? "Discover test value 1912/2B15" : "Discover control value 1912/2B12";
    s.limit.check_wait(step);
    s.log(std::string("BLE: ") + step + ".");
    auto chars = characteristics(s.control, s.limit, step, &uuid);
    s.mailbox = unique_uuid<G::IGattCharacteristic>(chars, uuid,
                                                   test ? "Bluetooth test value" : "Bluetooth control value");
}

void Discovery::secure_mailbox() {
    G::GattCharacteristicProperties properties;
    check(s.mailbox->get_CharacteristicProperties(&properties), "Read Bluetooth properties");
    unsigned required = G::GattCharacteristicProperties_Read | G::GattCharacteristicProperties_WriteWithoutResponse;
    if (s.action == BluetoothAction::Test) required |= G::GattCharacteristicProperties_Notify;
    if ((unsigned)properties != required) throw Failure{"Unexpected Bluetooth properties. No write sent."};
    check(s.mailbox->put_ProtectionLevel(G::GattProtectionLevel_EncryptionRequired), "Require encrypted Bluetooth");
    if (s.updating()) s.log("BLE: encrypted update channel ready.");
}

std::string connect_device(Session &s) {
    if (s.updating()) s.limit = {GetTickCount64()+25000, s.stage};
    if (s.settings) s.limit = {GetTickCount64()+25000, nullptr};
    Discovery discovery{s, s.identity.empty()};
    s.revision = discover(discovery);
    return s.revision;
}

bool reconnect(void *ctx) {
    auto &s = *static_cast<Session *>(ctx);
    s.disconnect();
    try {
        connect_device(s);
        return true;
    } catch (const Failure &e) {
        s.log(e.message);
        return false;
    }
}

BluetoothResult run(Session &s, bool usb_expected) {
    bool test = s.action == BluetoothAction::Test;
    uint8_t nonce[K1_BLE_NONCE];
    if (BCryptGenRandom(nullptr, nonce, sizeof(nonce), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        throw Failure{"Cannot generate a fresh Bluetooth test value"};
    k1_ble_io io = {&s, receive, transmit,
                    [](void *, unsigned ms) { Sleep(ms); },
                    [](void *ctx, int, const char *line) { static_cast<Session *>(ctx)->log(line); },
                    nullptr};
    if (s.action == BluetoothAction::Versions) {
        BluetoothResult result;
        s.limit = {GetTickCount64()+10000, s.stage};
        Discovery discovery{s, true};
        try {
            discover(discovery, &result.versions.radio);
        } catch (const Failure &e) {
            result.message = e.message;
            return result;
        }
        if (!s.mailbox) {
            result.message = "This radio requires USB to check the keyboard version.";
            return result;
        }
        char keyboard[12];
        result.versions.slot = k1_ble_version(&io, nonce, keyboard);
        result.versions.keyboard = keyboard;
        result.ble_ok = result.versions.slot != 0;
        result.message = result.ble_ok ? "Keyboard " + result.versions.keyboard + ", radio " + result.versions.radio + "."
                                       : "Keyboard version unavailable. Wake the keyboard and select Rescan.";
        return result;
    }
    auto version = connect_device(s);
    if (s.action == BluetoothAction::Solar || s.action == BluetoothAction::Timeouts) {
        if (!s.settings) throw Failure{"Missing settings request."};
        uint32_t id=0;
        memcpy(&id,nonce,4);
        const bool timers=s.action==BluetoothAction::Timeouts;
        const char *error=timers ? k1_timeout_exchange(&io,id,s.settings) : k1_solar_exchange(&io,id,s.settings);
        if (error) throw Failure{error};
        BluetoothResult result;
        result.ble_ok=true;
        result.message=s.settings->action==SOLAR_ERASE ? "Cleared and verified on the keyboard." :
                       (s.settings->action==SOLAR_WRITE || s.settings->action==TIMEOUT_WRITE) ? "Saved and verified on the keyboard." :
                       s.settings->invalid ? "Invalid record. Clear it before saving." :
                       solar_empty(&s.settings->value) ? "No solar settings saved yet." : "Read from the keyboard.";
        result.settings=*s.settings;
        return result;
    }
    if (s.action == BluetoothAction::Install || s.action == BluetoothAction::Radio || s.action == BluetoothAction::Stage) {
        k1_version v;
        if (!k1_version_parse(K1_BUNDLE_KB_VERSION, &v)) throw Failure{"Invalid keyboard version."};
        auto sign = [](void *ctx, const uint8_t *header, uint8_t *sig) {
            auto &state = *static_cast<Session *>(ctx);
            if (!state.signing) state.signing = state.owner->open(false);
            return state.signing && state.owner->sign(header, sig);
        };
        char confirmed = 0;
        k1_ota_job job{*s.stage, (uint16_t)(v.major*100+v.minor*10+v.patch), &s, sign, s.activate, reconnect,
                       s.factory_hash, &confirmed, progress};
        auto newest = [](void *ctx) { return static_cast<Session *>(ctx)->revision == K1_BUNDLE_RADIO_VERSION; };
        bool dry = s.action == BluetoothAction::Stage;
        const char *error = s.action == BluetoothAction::Install ? k1_ble_install(&io, version.c_str(), nonce, &job) :
            k1_ble_radio(&io, version.c_str(), nonce, &job, s.factory_hash + 32, dry, newest);
        if (error) throw Failure{s.owner->error.empty() ? error : s.owner->error};
        std::string message = dry ? "Staged image verified. No firmware installed." :
            s.action == BluetoothAction::Radio ? "Radio " K1_BUNDLE_RADIO_VERSION " verified over Bluetooth." :
            std::string("Keyboard " K1_BUNDLE_KB_VERSION " verified in Slot ") + confirmed + ".";
        return {true, false, false, message, {K1_BUNDLE_KB_VERSION, s.revision, confirmed, true}};
    }
    if (!test) {
        const bool on = s.action == BluetoothAction::On;
        const char *error = k1_ble_set_rgb(&io, version.c_str(), on, nonce);
        if (error) throw Failure{error};
        return {true, false, false, on ? "Keyboard confirmed RGB enabled." : "Keyboard confirmed RGB disabled."};
    }
    if (s.observer) {
        io.observe = observe;
        s.log("USB: bridge cross-check enabled. Test values travel over Bluetooth only.");
    }
    else if (!usb_expected) s.log("BLE only: no USB cross-check requested.");
    auto result = k1_ble_test(&io, nonce);
    if (result.error) throw Failure{result.error};
    bool both = result.observations == K1_BLE_ROUNDS;
    return {true, usb_expected, both, both ? "Bluetooth passed 2/2  |  USB bridge passed 2/2" :
                                     usb_expected ? "Bluetooth passed 2/2  |  USB bridge unconfirmed" :
                                                    "Bluetooth passed 2/2  |  USB bridge not tested"};
}
} // namespace
using namespace ble;

LRESULT open_ble_on_ui(LPARAM request) {
    auto *r = reinterpret_cast<OpenRequest *>(request);
    if (!ui_initialized) {
        HRESULT hr = RoInitialize(RO_INIT_SINGLETHREADED);
        if (FAILED(hr)) return hr;
        ui_initialized = true;
    }
    try {
        if (r->service) return r->service->RequestAccessAsync(&r->access);
        auto api = factory<B::IBluetoothLEDeviceStatics>(L"Windows.Devices.Bluetooth.BluetoothLEDevice");
        return api->FromIdAsync(r->id, &r->operation);
    } catch (const Failure &) {
        return E_NOINTERFACE;
    }
}

void close_ble_ui() {
    if (ui_initialized) RoUninitialize();
    ui_initialized = false;
}

BluetoothResult run_bluetooth(HWND window, BluetoothAction action, const k1_hid_io &io, bool usb_expected, k1_bridge *observer,
                               const std::string &usb_radio, const k1_stage_job *stage, bool (*activate)(void *), const uint8_t *factory_hash, k1_settings_job *settings) {
    BluetoothResult result;
    HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
    if (FAILED(hr)) return {false, usb_expected, false, "Cannot initialize Windows Bluetooth"};
    try {
        OwnerKey owner;
        Session session{io, action, observer, usb_radio, stage, {}, {}, {}, window, {}, &owner, factory_hash, false, {}, activate, settings};
        result = run(session, usb_expected);
    } catch (const Failure &e) {
        result.message = e.message;
    } catch (...) {
        result.message = "Windows Bluetooth operation interrupted";
    }
    RoUninitialize();
    return result;
}
