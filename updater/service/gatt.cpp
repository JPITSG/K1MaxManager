// SPDX-License-Identifier: GPL-2.0-or-later
// Native device interfaces let LocalService test a paired keyboard without
// a desktop, UI consent flow, manager process, or user profile.
#include "connection.h"
#include "automation.h"
#include <setupapi.h>
#include <bluetoothleapis.h>
#include <bcrypt.h>
#include <string>
#include <vector>
#include <cwchar>

// This SetupAPI entry is present in the MinGW import library but is
// missing from some releases of its header.
extern "C" WINSETUPAPI BOOL WINAPI SetupDiGetDeviceInterfacePropertyW(HDEVINFO, PSP_DEVICE_INTERFACE_DATA,
    const DEVPROPKEY *, DEVPROPTYPE *, PBYTE, DWORD, PDWORD, DWORD);

namespace lighting {
bool service_suspended();
namespace {
constexpr GUID service_class = {0x6e3bb679,0x4372,0x40c8,{0x9e,0xaa,0x45,0x09,0xdf,0x26,0x0c,0xd8}};
constexpr GUID vendor = {0x00010203,0x0405,0x0607,{8,9,10,11,12,13,0x19,0x12}};
constexpr GUID control_id = {0x00010203,0x0405,0x0607,{8,9,10,11,12,13,0x2b,0x12}};
constexpr GUID information = {0x180a,0,0x1000,{0x80,0,0,0x80,0x5f,0x9b,0x34,0xfb}};
constexpr DEVPROPKEY container_key = {{0x8c7ed206,0x3f8a,0x4827,{0xb3,0xab,0xae,0x9e,0x1f,0xae,0xfc,0x6c}},2};
constexpr DEVPROPKEY service_key = {{0x2bd67d8b,0x8beb,0x48d5,{0x87,0xe0,0x6c,0xda,0x34,0x28,0x04,0x0a}},2};

struct Pair { GUID container{}; std::wstring control, info; };
struct Devices {
    HDEVINFO set;
    ~Devices() { if (set!=INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(set); }
};

bool service_matches(HDEVINFO set, SP_DEVICE_INTERFACE_DATA &iface, SP_DEVINFO_DATA &device, const GUID &wanted) {
    DEVPROPTYPE type=0;
    GUID id{};
    if (SetupDiGetDeviceInterfacePropertyW(set,&iface,&service_key,&type,(BYTE *)&id,sizeof(id),nullptr,0)
        && type==DEVPROP_TYPE_GUID) return id==wanted;
    // Some profiles advertise the service only in the BTHLEDevice hardware ID.
    wchar_t guid[40]{}, ids[1024]{};
    if (!StringFromGUID2(wanted,guid,40) ||
        !SetupDiGetDeviceRegistryPropertyW(set,&device,SPDRP_HARDWAREID,nullptr,(BYTE *)ids,
                                            sizeof(ids)-2*sizeof(wchar_t),nullptr)) return false;
    for (auto *p=ids; *p; p+=wcslen(p)+1)
        if (!_wcsnicmp(p,L"BTHLEDevice\\",12) && !_wcsnicmp(p+12,guid,38)) return true;
    return false;
}

DWORD enumerate(std::vector<Pair> &devices,const GUID &category) {
    Devices list{SetupDiGetClassDevsW(&category,nullptr,nullptr,DIGCF_PRESENT|DIGCF_DEVICEINTERFACE)};
    if (list.set==INVALID_HANDLE_VALUE) return GetLastError();
    for (DWORD i=0;;++i) {
        SP_DEVICE_INTERFACE_DATA iface{};
        iface.cbSize=sizeof(iface);
        if (!SetupDiEnumDeviceInterfaces(list.set,nullptr,&category,i,&iface)) {
            DWORD e=GetLastError();
            return e==ERROR_NO_MORE_ITEMS ? ERROR_SUCCESS : e;
        }
        SP_DEVINFO_DATA device{};
        device.cbSize=sizeof(device);
        DWORD bytes=0;
        SetupDiGetDeviceInterfaceDetailW(list.set,&iface,nullptr,0,&bytes,&device);
        if (bytes<sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W) || bytes>65536) continue;
        std::vector<BYTE> storage(bytes);
        auto detail=reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W *>(storage.data());
        detail->cbSize=sizeof(*detail);
        if (!SetupDiGetDeviceInterfaceDetailW(list.set,&iface,detail,bytes,nullptr,&device)) continue;
        bool control=category==vendor || (category==service_class && service_matches(list.set,iface,device,vendor));
        if (!control && category!=information && !service_matches(list.set,iface,device,information)) continue;
        GUID container{};
        DEVPROPTYPE type=0;
        if (!SetupDiGetDevicePropertyW(list.set,&device,&container_key,&type,(BYTE *)&container,
                                       sizeof(container),nullptr,0) || type!=DEVPROP_TYPE_GUID || container==GUID_NULL) continue;
        Pair *pair=nullptr;
        for (auto &item: devices) if (item.container==container) pair=&item;
        if (!pair) {
            devices.push_back(Pair{container,{},{}});
            pair=&devices.back();
        }
        std::wstring &path=control ? pair->control : pair->info;
        if (!path.empty() && _wcsicmp(path.c_str(),detail->DevicePath)) return ERROR_DUP_NAME;
        path=detail->DevicePath;
    }
}

struct Link {
    const Pair &pair;
    HANDLE stop;
    Report &result;
    Handle info_handle{}, control_handle{};
    BTH_LE_GATT_CHARACTERISTIC mailbox{};
    ULONGLONG deadline=GetTickCount64()+20000;

    bool ready() {
        if (service_suspended() || WaitForSingleObject(stop,0)!=WAIT_TIMEOUT || GetTickCount64()>=deadline) {
            result.error=ERROR_TIMEOUT;
            return false;
        }
        return true;
    }
    bool open(Handle &h,const std::wstring &path,DWORD access) {
        if (!ready()) return false;
        if (h) return true;
        h.reset(CreateFileW(path.c_str(),access,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL,nullptr));
        if (!h) result.error=GetLastError();
        return !!h;
    }
    bool find(HANDLE h,const GUID &uuid,BTH_LE_GATT_CHARACTERISTIC &found) {
        USHORT count=0;
        HRESULT hr=BluetoothGATTGetCharacteristics(h,nullptr,0,nullptr,&count,BLUETOOTH_GATT_FLAG_NONE);
        if (hr!=HRESULT_FROM_WIN32(ERROR_MORE_DATA) || !count || count>512) {
            result.error=FAILED(hr) ? (DWORD)hr : ERROR_INVALID_DATA;
            return false;
        }
        std::vector<BTH_LE_GATT_CHARACTERISTIC> all(count);
        hr=BluetoothGATTGetCharacteristics(h,nullptr,count,all.data(),&count,BLUETOOTH_GATT_FLAG_NONE);
        if (FAILED(hr) || count>all.size()) { result.error=(DWORD)hr; return false; }
        unsigned matches=0;
        for (unsigned i=0;i<count;++i) {
            const auto &id=all[i].CharacteristicUuid;
            if (id.IsShortUuid ? (uuid.Data1>0xffff || id.Value.ShortUuid!=uuid.Data1) : id.Value.LongUuid!=uuid)
                continue;
            found=all[i];
            ++matches;
        }
        if (matches!=1 || !found.IsReadable) { result.error=ERROR_INVALID_DATA; return false; }
        return true;
    }
    int value(HANDLE h,BTH_LE_GATT_CHARACTERISTIC &item,uint8_t *out,bool encrypted) {
        if (!ready()) return -1;
        alignas(BTH_LE_GATT_CHARACTERISTIC_VALUE) BYTE buf[sizeof(BTH_LE_GATT_CHARACTERISTIC_VALUE)+512]{};
        auto v=reinterpret_cast<BTH_LE_GATT_CHARACTERISTIC_VALUE *>(buf);
        USHORT used=0;
        ULONG flags=BLUETOOTH_GATT_FLAG_FORCE_READ_FROM_DEVICE;
        if (encrypted) flags|=BLUETOOTH_GATT_FLAG_CONNECTION_ENCRYPTED;
        HRESULT hr=BluetoothGATTGetCharacteristicValue(h,&item,sizeof(buf),v,&used,flags);
        if (FAILED(hr) || v->DataSize>64 || used<offsetof(BTH_LE_GATT_CHARACTERISTIC_VALUE,Data)+v->DataSize) {
            result.error=FAILED(hr) ? (DWORD)hr : ERROR_INVALID_DATA;
            return -1;
        }
        memcpy(out,v->Data,v->DataSize);
        return (int)v->DataSize;
    }
    int info(unsigned id,uint8_t *out) {
        if (!open(info_handle,pair.info,GENERIC_READ)) return -1;
        BTH_LE_GATT_CHARACTERISTIC ch{};
        GUID uuid=information;
        uuid.Data1=id;
        if (!find(info_handle.value,uuid,ch)) return -1;
        return value(info_handle.value,ch,out,false);
    }
    bool control() {
        if (!open(control_handle,pair.control,GENERIC_READ|GENERIC_WRITE) ||
            !find(control_handle.value,control_id,mailbox)) return false;
        if (!mailbox.IsWritableWithoutResponse || mailbox.IsWritable || mailbox.IsNotifiable || mailbox.IsIndicatable) {
            result.error=ERROR_INVALID_DATA;
            return false;
        }
        return true;
    }
    int read(uint8_t *out) { return value(control_handle.value,mailbox,out,true); }
    bool send(const uint8_t *data) { return write(data,20); }
    bool send_rgb(const uint8_t *data) { return write(data,K1_RGB_SIZE); }
    bool write(const uint8_t *data,unsigned length) {
        if (length!=K1_RGB_SIZE && length!=20) return false;
        if (!ready()) return false;
        alignas(BTH_LE_GATT_CHARACTERISTIC_VALUE) BYTE buf[sizeof(BTH_LE_GATT_CHARACTERISTIC_VALUE)+20]{};
        auto v=reinterpret_cast<BTH_LE_GATT_CHARACTERISTIC_VALUE *>(buf);
        v->DataSize=length;
        memcpy(v->Data,data,length);
        HRESULT hr=BluetoothGATTSetCharacteristicValue(control_handle.value,&mailbox,v,0,
                    BLUETOOTH_GATT_FLAG_CONNECTION_ENCRYPTED|BLUETOOTH_GATT_FLAG_WRITE_WITHOUT_RESPONSE);
        if (FAILED(hr)) result.error=(DWORD)hr;
        return SUCCEEDED(hr);
    }
    bool wait(unsigned ms) { return WaitForSingleObject(stop,ms)==WAIT_TIMEOUT; }
};
} // namespace

State bluetooth_check(Report &report,solar_record &value,Schedule &schedule,HANDLE stop,ConnectionWatch &watcher) {
    DeviceLock lease;
    if (!lease.acquire(0)) return State::Busy;
    report.step=Step::Enumerate;
    std::vector<Pair> devices;
    DWORD err=enumerate(devices,service_class);
    if (err==ERROR_DUP_NAME) return State::Multiple;
    // Drivers may register the interface under the service UUID itself.
    bool has_control=false;
    for (auto &item: devices) if (!item.control.empty()) has_control=true;
    if (!has_control) {
        devices.clear();
        err=enumerate(devices,vendor);
        if (!err) err=enumerate(devices,information);
    }
    if (err==ERROR_DUP_NAME) return State::Multiple;
    if (err) { report.error=err; return State::Transport; }
    const Pair *unique=nullptr;
    for (auto &item: devices) {
        if (item.control.empty()) continue;
        if (unique) return State::Multiple;
        unique=&item;
    }
    if (!unique) return State::Offline;
    if (unique->info.empty()) { report.step=Step::Info; return State::Unsupported; }
    uint32_t nonce[2]{};
    if (BCryptGenRandom(nullptr,(BYTE *)nonce,sizeof(nonce),BCRYPT_USE_SYSTEM_PREFERRED_RNG)!=0)
        return State::Transport;
    Link io{*unique,stop,report};
    State state=sync_keyboard(io,report,value,nonce[0]);
    if (report.error==ERROR_ACCESS_DENIED || report.error==(DWORD)E_ACCESSDENIED) return State::Denied;
    if (state==State::Confirmed) {
        watcher.attach(unique->container);
        apply_schedule(io,report,value,schedule,report.generation>=10 ? nonce[0] : nonce[1],utc_now);
    }
    return state;
}
} // namespace lighting
