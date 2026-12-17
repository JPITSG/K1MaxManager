// SPDX-License-Identifier: MIT
// Operations requiring admin rights run in a separate, fixed-command process.
// No service path, payload, account, or command line is accepted over IPC.
#define NOMINMAX
#include "service_control.h"
#include "k1core.h"
#include "bundle.h"
#include "resource.h"
#include <aclapi.h>
#include <shellapi.h>
#include <vector>

namespace lighting {
namespace {
struct Service {
    SC_HANDLE h = nullptr;
    explicit Service(SC_HANDLE value=nullptr) : h(value) {}
    Service(const Service &) = delete;
    ~Service() { if (h) CloseServiceHandle(h); }
};
struct Operation { Action action; const wchar_t *arg, *name; };
constexpr Operation operations[] = {
    {Action::Install,L"--lighting-install",L"Install service"},
    {Action::Update,L"--lighting-update",L"Update service"},
    {Action::Start,L"--lighting-start",L"Start service"},
    {Action::Stop,L"--lighting-stop",L"Stop service"},
    {Action::Restart,L"--lighting-restart",L"Restart service"},
    {Action::Remove,L"--lighting-remove",L"Uninstall service"}
};

bool managed(SC_HANDLE service, bool &automatic) {
    DWORD needed=0;
    QueryServiceConfigW(service,nullptr,0,&needed);
    if (!needed || needed>8192) return false;
    std::vector<BYTE> data(needed);
    auto cfg=reinterpret_cast<QUERY_SERVICE_CONFIGW *>(data.data());
    if (!QueryServiceConfigW(service,cfg,needed,&needed)) return false;
    automatic=cfg->dwStartType==SERVICE_AUTO_START;
    return cfg->dwServiceType==SERVICE_WIN32_OWN_PROCESS && cfg->lpBinaryPathName &&
           !_wcsicmp(cfg->lpBinaryPathName,quoted_binary) && cfg->lpServiceStartName &&
           !_wcsicmp(cfg->lpServiceStartName,L"NT AUTHORITY\\LocalService");
}

DWORD query(SC_HANDLE svc,SERVICE_STATUS_PROCESS &state) {
    DWORD n=0;
    return QueryServiceStatusEx(svc,SC_STATUS_PROCESS_INFO,(BYTE *)&state,sizeof(state),&n) ? 0 : GetLastError();
}

std::wstring file_version(const wchar_t *file) {
    DWORD ignored=0,n=GetFileVersionInfoSizeW(file,&ignored);
    if (!n || n>1048576) return {};
    std::vector<BYTE> data(n);
    VS_FIXEDFILEINFO *v=nullptr;
    UINT size=0;
    if (!GetFileVersionInfoW(file,0,n,data.data()) ||
        !VerQueryValueW(data.data(),L"\\",(void **)&v,&size) || size<sizeof(*v) || v->dwSignature!=VS_FFI_SIGNATURE)
        return {};
    return std::to_wstring(HIWORD(v->dwFileVersionMS))+L"."+std::to_wstring(LOWORD(v->dwFileVersionMS))+
           L"."+std::to_wstring(HIWORD(v->dwFileVersionLS));
}

bool report_from(DWORD pid,Command command,Report &reply,Details &details,Schedule &automatic,Monitoring &monitor) {
    if (!pid) return false;
    Handle pipe;
    for (unsigned i=0;i<3 && !pipe;++i) {
        pipe.reset(CreateFileW(channel,GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
                               FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_ANONYMOUS,nullptr));
        if (!pipe) {
            if (GetLastError()!=ERROR_PIPE_BUSY) return false;
            WaitNamedPipeW(channel,100);
        }
    }
    ULONG server=0;
    DWORD mode=PIPE_READMODE_MESSAGE;
    if (!pipe || !GetNamedPipeServerProcessId(pipe.value,&server) || server!=pid ||
        !SetNamedPipeHandleState(pipe.value,&mode,nullptr,nullptr)) return false;
    if (!exchange_bytes(pipe.value,command,true) || !exchange_bytes(pipe.value,reply,false)) return false;
    bool timing=command==Command::Schedule || command==Command::Monitor;
    bool extended=command==Command::Details || timing;
    if (extended && !exchange_bytes(pipe.value,details,false)) return false;
    if (timing && !exchange_bytes(pipe.value,automatic,false)) return false;
    if (command==Command::Monitor && !exchange_bytes(pipe.value,monitor,false)) return false;
    BYTE ack=1;
    exchange_bytes(pipe.value,ack,true);
    return reply.format==1 && reply.state<=State::Retrying && reply.step<=Step::Reply &&
           reply.solar<=Solar::Unsupported && (!extended || valid_details(reply,details)) &&
           (!timing || valid_schedule(reply,automatic)) && monitor.watch<=Watch::Offline &&
           (!reply.confirmed || (reply.generation>0 && reply.generation<=9999 &&
             (reply.slot=='A' || reply.slot=='B') && reply.radio[1]=='.' && reply.radio[3]=='.' &&
             reply.radio[0]=='0' && reply.radio[2]=='3' && reply.radio[4]>='0' && reply.radio[4]<='9'));
}

DWORD wait_state(SC_HANDLE svc,DWORD wanted) {
    ULONGLONG start=GetTickCount64();
    do {
        SERVICE_STATUS_PROCESS state{};
        DWORD err=query(svc,state);
        if (err) return err;
        if (state.dwCurrentState==wanted) return 0;
        if (wanted==SERVICE_RUNNING && state.dwCurrentState==SERVICE_STOPPED)
            return state.dwWin32ExitCode ? state.dwWin32ExitCode : ERROR_SERVICE_NOT_ACTIVE;
        Sleep(150);
    } while (GetTickCount64()-start<20000);
    return ERROR_TIMEOUT;
}
DWORD stop(SC_HANDLE svc) {
    SERVICE_STATUS_PROCESS state{};
    DWORD err=query(svc,state);
    if (err || state.dwCurrentState==SERVICE_STOPPED) return err;
    SERVICE_STATUS status{};
    if (state.dwCurrentState!=SERVICE_STOP_PENDING && !ControlService(svc,SERVICE_CONTROL_STOP,&status)) {
        err=GetLastError();
        if (err!=ERROR_SERVICE_NOT_ACTIVE) return err;
    }
    return wait_state(svc,SERVICE_STOPPED);
}
DWORD start(SC_HANDLE svc) {
    if (!StartServiceW(svc,0,nullptr)) {
        DWORD err=GetLastError();
        if (err!=ERROR_SERVICE_ALREADY_RUNNING) return err;
    }
    return wait_state(svc,SERVICE_RUNNING);
}

DWORD ensure_directory() {
    // An elevated account can otherwise create a directory owned by its
    // individual SID. Grant write access only to Administrators and SYSTEM.
    PSECURITY_DESCRIPTOR sd=nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
          L"O:BAD:P(A;OICI;FA;;;BA)(A;OICI;FA;;;SY)(A;OICI;GRGX;;;BU)(A;OICI;GRGX;;;LS)",
          SDDL_REVISION_1,&sd,nullptr)) return GetLastError();
    SECURITY_ATTRIBUTES sa{sizeof(sa),sd,FALSE};
    DWORD error=CreateDirectoryW(directory,&sa) ? 0 : GetLastError();
    LocalFree(sd);
    return error==ERROR_ALREADY_EXISTS ? 0 : error;
}

bool trusted_directory() {
    DWORD attrs=GetFileAttributesW(directory);
    if (attrs==INVALID_FILE_ATTRIBUTES || !(attrs&FILE_ATTRIBUTE_DIRECTORY) || (attrs&FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    PSID owner=nullptr;
    PSECURITY_DESCRIPTOR sd=nullptr;
    if (GetNamedSecurityInfoW(const_cast<LPWSTR>(directory),SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION,
                              &owner,nullptr,nullptr,nullptr,&sd)!=ERROR_SUCCESS) return false;
    bool trusted=owner && (IsWellKnownSid(owner,WinBuiltinAdministratorsSid) || IsWellKnownSid(owner,WinLocalSystemSid));
    LocalFree(sd);
    return trusted;
}

bool regular_file(const wchar_t *path) {
    DWORD a=GetFileAttributesW(path);
    return a!=INVALID_FILE_ATTRIBUTES && !(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));
}

DWORD stage(const std::wstring &path) {
    auto res=FindResourceW(nullptr,MAKEINTRESOURCEW(IDR_LIGHTING_SERVICE),MAKEINTRESOURCEW(10));
    auto module=res ? LoadResource(nullptr,res) : nullptr;
    auto data=module ? static_cast<const uint8_t *>(LockResource(module)) : nullptr;
    if (!data || SizeofResource(nullptr,res)!=K1_SERVICE_SIZE) return ERROR_RESOURCE_DATA_NOT_FOUND;
    uint8_t digest[32];
    char hash[65];
    k1_sha256(data,K1_SERVICE_SIZE,digest);
    k1_hex(digest,sizeof(digest),hash);
    if (strcmp(hash,K1_SERVICE_SHA256)) return ERROR_CRC;
    Handle file(CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
    if (!file) return GetLastError();
    DWORD n=0;
    std::vector<BYTE> check(K1_SERVICE_SIZE);
    bool ok=WriteFile(file.value,data,K1_SERVICE_SIZE,&n,nullptr) && n==K1_SERVICE_SIZE &&
            FlushFileBuffers(file.value) && SetFilePointer(file.value,0,nullptr,FILE_BEGIN)==0 &&
            ReadFile(file.value,check.data(),K1_SERVICE_SIZE,&n,nullptr) && n==K1_SERVICE_SIZE &&
            !memcmp(data,check.data(),n);
    file.reset();
    if (!ok) { DeleteFileW(path.c_str()); return ERROR_WRITE_FAULT; }
    return 0;
}

DWORD configure(SC_HANDLE svc) {
    wchar_t text[]=L"Controls K1 Max RGB over Bluetooth using sunrise, sunset and the settings saved on the keyboard.";
    SERVICE_DESCRIPTIONW description{text};
    SC_ACTION actions[]={{SC_ACTION_RESTART,10000},{SC_ACTION_RESTART,60000},{SC_ACTION_NONE,0}};
    SERVICE_FAILURE_ACTIONSW recovery{86400,nullptr,nullptr,3,actions};
    if (!ChangeServiceConfig2W(svc,SERVICE_CONFIG_DESCRIPTION,&description) ||
        !ChangeServiceConfig2W(svc,SERVICE_CONFIG_FAILURE_ACTIONS,&recovery)) return GetLastError();
    return 0;
}

// SCM can report STOPPED a moment before the image lock is released.
DWORD retire_binary(const wchar_t *backup) {
    for (unsigned attempt=0;;++attempt) {
        if (backup ? MoveFileW(binary,backup) : DeleteFileW(binary)) return 0;
        DWORD error=GetLastError();
        if (attempt>=30 || (error!=ERROR_ACCESS_DENIED && error!=ERROR_SHARING_VIOLATION)) return error;
        Sleep(100);
    }
}

DWORD apply(Action action) {
    Service scm(OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT|(action==Action::Install ? SC_MANAGER_CREATE_SERVICE : 0)));
    if (!scm.h) return GetLastError();
    constexpr DWORD access=SERVICE_QUERY_STATUS|SERVICE_QUERY_CONFIG|SERVICE_START|SERVICE_STOP|SERVICE_CHANGE_CONFIG|DELETE;
    Service svc(OpenServiceW(scm.h,name,access));
    DWORD error=svc.h ? 0 : GetLastError();
    bool automatic=false;
    if (svc.h && !managed(svc.h,automatic)) return ERROR_INVALID_NAME;
    if (action==Action::Install) {
        if (svc.h) return ERROR_SERVICE_EXISTS;
        if (error!=ERROR_SERVICE_DOES_NOT_EXIST) return error;
        if ((error=ensure_directory())) return error;
    } else if (!svc.h) return error;

    if (action==Action::Stop) return stop(svc.h);
    if (!trusted_directory()) return ERROR_ACCESS_DENIED;
    bool missing=GetFileAttributesW(binary)==INVALID_FILE_ATTRIBUTES && GetLastError()==ERROR_FILE_NOT_FOUND;
    if (action!=Action::Install && !regular_file(binary) && !(missing && (action==Action::Remove || action==Action::Update)))
        return ERROR_FILE_NOT_FOUND;
    if (action==Action::Start) return start(svc.h);
    if (action==Action::Restart) return (error=stop(svc.h)) ? error : start(svc.h);
    if (action==Action::Remove) {
        if ((error=stop(svc.h))) return error;
        if (!DeleteService(svc.h)) return GetLastError();
        return missing ? 0 : retire_binary(nullptr);
    }
    bool update=action==Action::Update;
    std::wstring temp=std::wstring(binary)+L"."+std::to_wstring(GetCurrentProcessId())+L".new";
    std::wstring backup=temp+L".old";
    if ((error=stage(temp))) return error;
    bool was_running=false;
    if (update) {
        SERVICE_STATUS_PROCESS current{};
        error=query(svc.h,current);
        was_running=current.dwCurrentState==SERVICE_RUNNING;
        if (!error) error=stop(svc.h);
        if (!error && !missing) error=retire_binary(backup.c_str());
        if (error) {
            DeleteFileW(temp.c_str());
            if (was_running) start(svc.h);
            return error;
        }
    }
    // MoveFile refuses to replace an unexpected pre-existing executable.
    if (!MoveFileW(temp.c_str(),binary)) {
        error=GetLastError();
        DeleteFileW(temp.c_str());
        if (update && !missing && MoveFileW(backup.c_str(),binary) && was_running) start(svc.h);
        return error;
    }
    if (!update) {
        svc.h=CreateServiceW(scm.h,name,display,access,SERVICE_WIN32_OWN_PROCESS,SERVICE_AUTO_START,
            SERVICE_ERROR_NORMAL,quoted_binary,nullptr,nullptr,nullptr,L"NT AUTHORITY\\LocalService",nullptr);
        if (!svc.h) error=GetLastError();
    } else if (!ChangeServiceConfigW(svc.h,SERVICE_NO_CHANGE,SERVICE_AUTO_START,SERVICE_NO_CHANGE,
                                     nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr)) error=GetLastError();
    if (!error) error=configure(svc.h);
    if (!error) error=start(svc.h);
    if (error) {
        if (svc.h && stop(svc.h)) return error;
        if (!update && svc.h) DeleteService(svc.h);
        if (retire_binary(nullptr)) return error;
        if (update && !missing && MoveFileW(backup.c_str(),binary) && was_running) start(svc.h);
    } else if (update && !missing) DeleteFileW(backup.c_str());
    return error;
}
} // namespace

Snapshot inspect(Command command) {
    Snapshot s;
    Service scm(OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT));
    if (!scm.h) { s.status=Status::Unavailable; s.error=GetLastError(); return s; }
    Service svc(OpenServiceW(scm.h,name,SERVICE_QUERY_CONFIG|SERVICE_QUERY_STATUS));
    if (!svc.h) {
        s.error=GetLastError();
        s.status=s.error==ERROR_SERVICE_DOES_NOT_EXIST ? Status::Absent : Status::Unavailable;
        if (s.status==Status::Absent) s.error=0;
        return s;
    }
    if (!managed(svc.h,s.auto_start)) { s.status=Status::Conflict; return s; }
    s.version=file_version(binary);
    SERVICE_STATUS_PROCESS current{};
    s.error=query(svc.h,current);
    if (s.error) { s.status=Status::Unavailable; return s; }
    s.status=current.dwCurrentState==SERVICE_RUNNING ? Status::Running :
             current.dwCurrentState==SERVICE_STOPPED ? Status::Stopped : Status::Pending;
    if (s.status==Status::Running) {
        // Keep older services usable until the user chooses Update service.
        if (command>=Command::Details && (s.version.empty() || s.version==L"0.0.1")) command=Command::Status;
        if (command==Command::Details && s.version!=L"0.0.2")
            command=s.version==L"0.0.3" ? Command::Schedule : Command::Monitor;
        s.live=report_from(current.dwProcessId,command,s.info,s.cache,s.automatic,s.monitoring);
        s.monitored=s.live && command==Command::Monitor;
        s.scheduling=s.monitored || (s.live && command==Command::Schedule);
        s.detailed=s.scheduling || (s.live && command==Command::Details);
        if (!s.detailed) s.forget_details();
    }
    return s;
}

const wchar_t *label(Action action) {
    for (const auto &op: operations) if (op.action==action) return op.name;
    return L"Check Bluetooth";
}
bool trusted_install_folder() { return trusted_directory(); }
bool admin_command(const wchar_t *line,DWORD &result) {
    for (const auto &op: operations) if (!wcscmp(op.arg,line)) {
        result=apply(op.action);
        return true;
    }
    return false;
}
DWORD elevate(HWND parent,Action action) {
    wchar_t module[32768];
    DWORD n=GetModuleFileNameW(nullptr,module,32768);
    if (!n || n>=32768) return ERROR_BAD_PATHNAME;
    for (const auto &op: operations) if (op.action==action) {
        SHELLEXECUTEINFOW exec{};
        exec.cbSize=sizeof(exec);
        exec.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_FLAG_NO_UI|SEE_MASK_NOASYNC;
        exec.hwnd=parent;
        exec.lpVerb=L"runas";
        exec.lpFile=module;
        exec.lpParameters=op.arg;
        exec.nShow=SW_HIDE;
        if (!ShellExecuteExW(&exec)) return GetLastError();
        Handle proc(exec.hProcess);
        if (!proc || WaitForSingleObject(proc.value,INFINITE)!=WAIT_OBJECT_0) return ERROR_GEN_FAILURE;
        DWORD result=0;
        return GetExitCodeProcess(proc.value,&result) ? result : GetLastError();
    }
    return ERROR_INVALID_PARAMETER;
}
} // namespace lighting
