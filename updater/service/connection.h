// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "shared.h"
#include <devpropdef.h>
#include <objbase.h>

namespace lighting {
// MinGW lacks devquery.h. Use the x64 ABI from devquerydef.h/devpropdef.h
// and load this optional Windows 10 1809 API at runtime. Observe only the
// verified keyboard's device container, never open a persistent GATT handle.
namespace device_query {
struct Key { DEVPROPKEY key; ULONG store; PCWSTR locale; };
struct Property { Key key; DEVPROPTYPE type; ULONG size; const void *value; };
struct Object { ULONG type; PCWSTR id; ULONG count; const Property *properties; };
struct Result {
    ULONG action;
    union { ULONG state; Object object; };
};
static_assert(sizeof(Key)==32 && sizeof(Property)==48 && sizeof(Result)==40,"DevQuery x64 ABI");
using Callback=void (WINAPI *)(HANDLE,void *,const Result *);
using Create=HRESULT (WINAPI *)(ULONG,PCWSTR,ULONG,ULONG,const Key *,ULONG,const void *,Callback,void *,HANDLE *);
using Close=void (WINAPI *)(HANDLE);
constexpr ULONG container=2,updates=1;
constexpr ULONG state_change=0,add=1,update=2,remove=3,completed=1,aborted=2;
constexpr Key connected={{ {0x78c34fc8,0x104a,0x4aca,{0x9e,0xa4,0x52,0x4d,0x52,0x99,0x6e,0x57}},55 },0,nullptr};
} // namespace device_query

class ConnectionWatch {
    HMODULE library=nullptr;
    device_query::Create create=nullptr;
    device_query::Close close=nullptr;
    HANDLE query=nullptr;
    GUID id{};
    void (*notify)(Watch);
    volatile LONG observed=0,failed=0;

    static void WINAPI event(HANDLE,void *context,const device_query::Result *data) {
        static_cast<ConnectionWatch *>(context)->receive(*data);
    }
    void receive(const device_query::Result &data) {
        namespace dq=device_query;
        if (data.action==dq::state_change) {
            if (data.state==dq::aborted) InterlockedExchange(&failed,1);
            if (data.state==dq::aborted || (data.state==dq::completed && !InterlockedCompareExchange(&observed,0,0)))
                notify(Watch::Unavailable);
            return;
        }
        if (data.action==dq::remove) { notify(Watch::Offline); return; }
        if (data.action!=dq::add && data.action!=dq::update) return;
        const auto &obj=data.object;
        for (ULONG i=0;i<obj.count;++i) {
            const auto &p=obj.properties[i];
            if (p.key.key.fmtid!=dq::connected.key.fmtid || p.key.key.pid!=dq::connected.key.pid ||
                p.type!=DEVPROP_TYPE_BOOLEAN || p.size!=1 || !p.value) continue;
            InterlockedExchange(&observed,1);
            notify(*static_cast<const BYTE *>(p.value) ? Watch::Online : Watch::Offline);
        }
    }

public:
    explicit ConnectionWatch(void (*sink)(Watch)) : notify(sink) {
        library=LoadLibraryExW(L"cfgmgr32.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!library) return;
        create=reinterpret_cast<device_query::Create>((void *)GetProcAddress(library,"DevCreateObjectQueryFromId"));
        close=reinterpret_cast<device_query::Close>((void *)GetProcAddress(library,"DevCloseObjectQuery"));
    }
    ConnectionWatch(const ConnectionWatch &)=delete;
    ~ConnectionWatch() {
        if (query) close(query); // Synchronous close, outside all callback locks.
        if (library) FreeLibrary(library);
    }
    void attach(const GUID &container) {
        if (id==container && query && !InterlockedCompareExchange(&failed,0,0)) return;
        if (query) { close(query); query=nullptr; }
        id=container;
        observed=0; failed=0;
        notify(Watch::Waiting);
        wchar_t text[40]{};
        namespace dq=device_query;
        if (!create || !close || !StringFromGUID2(id,text,40) ||
            FAILED(create(dq::container,text,dq::updates,1,&dq::connected,0,nullptr,event,this,&query)))
            notify(Watch::Unavailable);
    }
};
} // namespace lighting
