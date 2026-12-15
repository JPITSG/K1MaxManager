// SPDX-License-Identifier: GPL-2.0-or-later
// Independent solar lighting with in-memory settings and UTC deadlines.
#include "shared.h"
#include "connection.h"
#include "sync.h"

namespace lighting {
State bluetooth_check(Report &,solar_record &,Schedule &,HANDLE,ConnectionWatch &);
static volatile LONG suspended;
bool service_suspended() { return InterlockedCompareExchange(&suspended,0,0)!=0; }
namespace {
SERVICE_STATUS_HANDLE status_handle;
Handle stopping, request, time_changed;
SRWLOCK guard=SRWLOCK_INIT;
Session session;
alignas(8) volatile LONG64 request_due,settle_until;

void publish(DWORD state,DWORD error=0) {
    SERVICE_STATUS status{};
    status.dwServiceType=SERVICE_WIN32_OWN_PROCESS;
    status.dwCurrentState=state;
    status.dwWin32ExitCode=error;
    if (state==SERVICE_RUNNING)
        status.dwControlsAccepted=SERVICE_ACCEPT_STOP|SERVICE_ACCEPT_SHUTDOWN|SERVICE_ACCEPT_POWEREVENT|SERVICE_ACCEPT_TIMECHANGE;
    if (state==SERVICE_START_PENDING || state==SERVICE_STOP_PENDING) {
        status.dwWaitHint=12000;
        status.dwCheckPoint=1;
    }
    SetServiceStatus(status_handle,&status);
}

void schedule(LONG delay) {
    LONG64 due=utc_now()+delay*10000ULL;
    for (;;) {
        LONG64 old=InterlockedCompareExchange64(&request_due,0,0);
        if (old && old<=due) break;
        if (InterlockedCompareExchange64(&request_due,due,old)==old) break;
    }
    SetEvent(request.value);
}

void connection_changed(Watch next) {
    AcquireSRWLockExclusive(&guard);
    bool reconnect=session.connection(next);
    ReleaseSRWLockExclusive(&guard);
    if (reconnect) schedule(1500);
}

DWORD WINAPI control(DWORD code,DWORD event,void *,void *) {
    switch (code) {
        case SERVICE_CONTROL_SHUTDOWN:
        case SERVICE_CONTROL_STOP:
            publish(SERVICE_STOP_PENDING);
            SetEvent(stopping.value);
            return NO_ERROR;
        case SERVICE_CONTROL_TIMECHANGE:
            SetEvent(time_changed.value);
            return NO_ERROR;
        case SERVICE_CONTROL_POWEREVENT:
            if (event==PBT_APMSUSPEND) {
                InterlockedExchange(&suspended,1);
                SetEvent(request.value);
            } else if (event==PBT_APMRESUMEAUTOMATIC || event==PBT_APMRESUMESUSPEND) {
                InterlockedExchange64(&settle_until,GetTickCount64()+5000);
                InterlockedExchange(&suspended,0);
                schedule(0);
            }
            return NO_ERROR;
        case SERVICE_CONTROL_INTERROGATE:
            return NO_ERROR;
        default: return ERROR_CALL_NOT_IMPLEMENTED;
    }
}

// A UTC day rollover refreshes the forecast without any Bluetooth traffic.
// The next real switch, an explicit request or a retry is a device deadline.
DWORD next_wait(uint64_t now) {
    auto due=session.report.next;
    if (session.report.solar==Solar::Ready) due=earlier(due,midnight(now));
    return wait_ms(now,due);
}

DWORD WINAPI worker(void *) {
    ConnectionWatch watcher(connection_changed);
    auto &report=session.report;
    HANDLE events[]={stopping.value,request.value,time_changed.value};
    DWORD timeout=0;
    for (;;) {
        DWORD signal=WaitForMultipleObjects(3,events,FALSE,timeout);
        if (signal==WAIT_OBJECT_0 || signal==WAIT_FAILED) return 0;
        if (service_suspended()) { timeout=INFINITE; continue; }
        auto settled=(ULONGLONG)InterlockedCompareExchange64(&settle_until,0,0);
        auto tick=GetTickCount64();
        if (settled>tick) { timeout=(DWORD)(settled-tick); continue; }
        AcquireSRWLockExclusive(&guard);
        uint64_t now=utc_now();
        auto due=InterlockedExchange64(&request_due,0);
        if (due) session.requested(due);
        if (signal==WAIT_OBJECT_0+2 || (!due && (!report.next || now<report.next))) {
            session.recheck_clock(now);
            if (signal==WAIT_OBJECT_0+2 && report.state!=State::Confirmed && report.next>now+300*sun::ticks)
                report.next=now;
        }
        if (report.checks && (!report.next || now<report.next)) {
            timeout=next_wait(now);
            ReleaseSRWLockExclusive(&guard);
            continue;
        }
        report.attempted=now;
        report.next=0;
        report.state=State::Checking;
        report.error=0;
        report.step=Step::None;
        if (report.checks!=UINT32_MAX) ++report.checks;
        Report local=report;
        Schedule automatic=session.automatic;
        uint64_t revision=session.revision;
        ReleaseSRWLockExclusive(&guard);
        solar_record value{};
        try {
            local.state=bluetooth_check(local,value,automatic,stopping.value,watcher);
        } catch (...) {
            local.state=State::Transport;
            local.error=ERROR_UNHANDLED_EXCEPTION;
        }
        AcquireSRWLockExclusive(&guard);
        now=utc_now();
        session.publish_check(revision,local,value,now,automatic);
        timeout=next_wait(now);
        ReleaseSRWLockExclusive(&guard);
        SecureZeroMemory(&value,sizeof(value));
    }
}

HANDLE create_channel() {
    PSECURITY_DESCRIPTOR sd=nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
          L"D:P(A;;GA;;;SY)(A;;GA;;;LS)(A;;GRGW;;;IU)",SDDL_REVISION_1,&sd,nullptr)) return INVALID_HANDLE_VALUE;
    SECURITY_ATTRIBUTES sa{sizeof(sa),sd,FALSE};
    HANDLE h=CreateNamedPipeW(channel,PIPE_ACCESS_DUPLEX|FILE_FLAG_FIRST_PIPE_INSTANCE|FILE_FLAG_OVERLAPPED,
          PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,
          1,512,512,1000,&sa);
    DWORD error=GetLastError();
    LocalFree(sd);
    SetLastError(error);
    return h;
}

void serve(HANDLE pipe) {
    while (WaitForSingleObject(stopping.value,0)==WAIT_TIMEOUT) {
        Pending p;
        if (!p.event) return;
        BOOL ok=ConnectNamedPipe(pipe,&p.op);
        if (!ok && GetLastError()!=ERROR_PIPE_CONNECTED &&
            !p.complete(pipe,ok,stopping.value,INFINITE,0)) {
            DisconnectNamedPipe(pipe);
            if (WaitForSingleObject(stopping.value,100)!=WAIT_TIMEOUT) return;
            continue;
        }
        Command command{};
        if (exchange_bytes(pipe,command,false,stopping.value) &&
            command>=Command::Status && command<=Command::Monitor) {
            Details details{};
            Schedule automatic{};
            Monitoring monitoring{};
            bool timing=command==Command::Schedule || command==Command::Monitor;
            bool extended=command==Command::Details || timing;
            AcquireSRWLockExclusive(&guard);
            if (command==Command::Saved || command==Command::Cleared) {
                session.edited(command==Command::Saved ? Edit::Save : Edit::Clear,utc_now());
                schedule(0); // Also queue a new pull if the previous check is still completing.
            }
            Report copy=session.report;
            if (extended) details=session.details;
            if (timing) automatic=session.automatic;
            if (command==Command::Monitor) monitoring=session.monitoring;
            else if (automatic.delivery==Delivery::Manual) automatic.delivery=Delivery::Pending;
            ReleaseSRWLockExclusive(&guard);
            if ((command==Command::Probe || command==Command::Delayed) && copy.state!=State::Checking) {
                const LONG delay=command==Command::Delayed ? 15000 : 0;
                schedule(delay);
                copy.next=earlier(copy.next,utc_now()+delay*10000ULL);
                copy.state=State::Waiting;
            }
            if (exchange_bytes(pipe,copy,true,stopping.value) &&
                (!extended || exchange_bytes(pipe,details,true,stopping.value)) &&
                (!timing || exchange_bytes(pipe,automatic,true,stopping.value)) &&
                (command!=Command::Monitor || exchange_bytes(pipe,monitoring,true,stopping.value))) {
                // Client closes after reading the response. Bound this wait.
                BYTE ack{};
                exchange_bytes(pipe,ack,false,stopping.value);
            }
            SecureZeroMemory(&details,sizeof(details));
        }
        DisconnectNamedPipe(pipe);
    }
}
} // namespace

void WINAPI run(DWORD,LPWSTR *) {
    status_handle=RegisterServiceCtrlHandlerExW(name,control,nullptr);
    if (!status_handle) return;
    publish(SERVICE_START_PENDING);
    stopping.reset(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    request.reset(CreateEventW(nullptr,FALSE,FALSE,nullptr));
    time_changed.reset(CreateEventW(nullptr,FALSE,FALSE,nullptr));
    if (!stopping || !request || !time_changed) { publish(SERVICE_STOPPED,ERROR_NOT_ENOUGH_MEMORY); return; }
    session.report.started=utc_now();
    Handle pipe(create_channel());
    if (!pipe) { publish(SERVICE_STOPPED,GetLastError()); return; }
    Handle thread(CreateThread(nullptr,0,worker,nullptr,0,nullptr));
    if (!thread) { publish(SERVICE_STOPPED,GetLastError()); return; }
    publish(SERVICE_RUNNING);
    serve(pipe.value);
    SetEvent(stopping.value);
    CancelSynchronousIo(thread.value);
    if (WaitForSingleObject(thread.value,8000)!=WAIT_OBJECT_0) {
        // A driver can block synchronous GATT I/O past the stop deadline.
        // This is a dedicated process with no persistent state.
        publish(SERVICE_STOPPED);
        ExitProcess(0);
    }
    pipe.reset();
    publish(SERVICE_STOPPED);
}
} // namespace lighting

int wmain() {
    SERVICE_TABLE_ENTRYW services[]={{const_cast<wchar_t *>(lighting::name),lighting::run},{nullptr,nullptr}};
    return StartServiceCtrlDispatcherW(services) ? 0 : (int)GetLastError();
}
