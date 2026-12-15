// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <windows.h>
#include <sddl.h>
#include "protocol.h"

namespace lighting {
struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h=nullptr) : value(h) {}
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    ~Handle() { reset(); }
    explicit operator bool() const { return value && value!=INVALID_HANDLE_VALUE; }
    void reset(HANDLE h=nullptr) {
        if (*this) CloseHandle(value);
        value=h;
    }
};

inline uint64_t utc_now() {
    FILETIME t;
    GetSystemTimeAsFileTime(&t);
    return ((uint64_t)t.dwHighDateTime<<32) | t.dwLowDateTime;
}

// Both Session 0 and interactive sessions must take this lock before
// accessing the keyboard. Limit other callers to wait/release rights.
struct DeviceLock {
    Handle mutex;
    bool held = false;
    bool acquire(DWORD timeout) {
        constexpr wchar_t id[] = L"Global\\K1MaxManager.Device.v1";
        PSECURITY_DESCRIPTOR sd = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
              L"D:P(A;;GA;;;SY)(A;;0x100001;;;LS)(A;;0x100001;;;IU)(A;;GA;;;BA)",
              SDDL_REVISION_1, &sd, nullptr)) return false;
        SECURITY_ATTRIBUTES sa{sizeof(sa),sd,FALSE};
        mutex.reset(CreateMutexExW(&sa,id,0,SYNCHRONIZE | MUTEX_MODIFY_STATE));
        LocalFree(sd);
        if (!mutex) return false;
        DWORD result=WaitForSingleObject(mutex.value, timeout);
        return held=(result==WAIT_OBJECT_0 || result==WAIT_ABANDONED);
    }
    void release() {
        if (held) ReleaseMutex(mutex.value);
        held=false;
    }
    ~DeviceLock() { release(); }
};
} // namespace lighting

namespace lighting {
// Overlapped pipe operations have a finite lifetime even if a peer dies
// or stalls. A stop request also cancels a pending connection.
struct Pending {
    Handle event{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    OVERLAPPED op{};
    Pending() { op.hEvent=event.value; }
    bool complete(HANDLE pipe,BOOL immediate,HANDLE stop,DWORD timeout,DWORD length) {
        if (!immediate && GetLastError()!=ERROR_IO_PENDING) return false;
        if (!immediate) {
            HANDLE events[]={event.value,stop};
            if (WaitForMultipleObjects(stop?2:1,events,FALSE,timeout)!=WAIT_OBJECT_0) {
                CancelIoEx(pipe,&op);
                DWORD ignored;
                GetOverlappedResult(pipe,&op,&ignored,TRUE);
                return false;
            }
        }
        DWORD transferred=0;
        return GetOverlappedResult(pipe,&op,&transferred,FALSE) && transferred==length;
    }
};
template<class T> bool exchange_bytes(HANDLE pipe,T &obj,bool write,HANDLE stop=nullptr) {
    Pending p;
    if (!p.event) return false;
    DWORD bytes=0;
    BOOL ok=write ? WriteFile(pipe,&obj,sizeof(obj),&bytes,&p.op)
                  : ReadFile(pipe,&obj,sizeof(obj),&bytes,&p.op);
    return p.complete(pipe,ok,stop,1000,sizeof(obj));
}
} // namespace lighting
