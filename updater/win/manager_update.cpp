// SPDX-License-Identifier: MIT
// Manager's own update channel. No firmware, service control or owner keys.
#define NOMINMAX
#include "manager_update.h"
#include "bundle.h"
#include "service_control.h"
#include <bcrypt.h>
#include <shellapi.h>
#include <shlobj.h>
#include <userenv.h>
#include <winhttp.h>
#include <algorithm>
#include <cstring>

namespace manager {
using lighting::Handle;
using std::wstring;
using Bytes=std::vector<uint8_t>;
const k1_release current{K1_MANAGER_NUMBERS,0,{}};

namespace {
struct Http {
    HINTERNET value;
    ~Http() { if (value) WinHttpCloseHandle(value); }
};

bool get(Check &work, HINTERNET connection, const wchar_t *file, size_t length, bool progress) {
    if (work.cancel) return false;
    DWORD nonce=0;
    if (BCryptGenRandom(nullptr,(BYTE *)&nonce,sizeof(nonce),BCRYPT_USE_SYSTEM_PREFERRED_RNG)!=0) return false;
    wstring path=L"/JPITSG/K1MaxManager/main/"+wstring(file)+L"?v="+std::to_wstring(nonce);
    Http request{WinHttpOpenRequest(connection,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,
                                    WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_REFRESH)};
    DWORD disable=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
    if (!request.value || !WinHttpSetOption(request.value,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)) ||
        !WinHttpSendRequest(request.value,WINHTTP_NO_ADDITIONAL_HEADERS,0,nullptr,0,0,0) ||
        !WinHttpReceiveResponse(request.value,nullptr)) return false;
    DWORD status=0,n=sizeof(status);
    if (!WinHttpQueryHeaders(request.value,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,
                             &status,&n,nullptr) || status!=200) return false;
    if (progress) work.progress=0;
    const auto start=GetTickCount64();
    size_t received=0;
    uint8_t bytes[32768];
    while (!work.cancel && GetTickCount64()-start<120000) {
        DWORD count=0;
        if (!WinHttpReadData(request.value,bytes,sizeof(bytes),&count) || count>length-received) return false;
        if (!count) return received==length;
        work.package.insert(work.package.end(),bytes,bytes+count);
        received+=count;
        if (progress) work.progress=(int)percent(received,length);
    }
    return false;
}

bool valid(const Bytes &package, k1_release &r) {
    return package.size()>=K1_TICKET_SIZE && k1_read_release(package.data(),K1_TICKET_SIZE,&r) &&
           number(r)>=number(current) && k1_check_manager(&r, package.data()+K1_TICKET_SIZE,package.size()-K1_TICKET_SIZE);
}

void download(Check &w) {
    Http session{WinHttpOpen(L"K1MaxManager",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0)};
    if (!session.value || !WinHttpSetTimeouts(session.value,5000,7000,10000,10000)) {
        w.error=L"Windows could not start the update check.";
        return;
    }
    Http connection{WinHttpConnect(session.value,L"raw.githubusercontent.com",INTERNET_DEFAULT_HTTPS_PORT,0)};
    if (!connection.value || !get(w,connection.value,L"updater/manager.ticket",K1_TICKET_SIZE,false)) {
        w.error=L"Could not read the release information from GitHub. Check your connection and try again.";
        return;
    }
    if (!k1_read_release(w.package.data(),w.package.size(),&w.available)) {
        w.error=L"Invalid Manager release signature. Installation blocked.";
        return;
    }
    if (!should_download(current,w.available,w.automatic,w.ignored)) {
        w.package.clear();
        return;
    }
    if (!get(w,connection.value,L"dist/K1MaxManager.exe",w.available.size,true) || !valid(w.package,w.available))
        w.error=L"The download was interrupted or did not match the signed release. Try again later.";
}
} // namespace

DWORD WINAPI check(void *context) {
    auto &work=*static_cast<Check *>(context);
    try { download(work); }
    catch (...) { work.error=L"Unable to finish the Manager update check."; }
    if (work.cancel || !work.error.empty()) work.package.clear();
    return 0;
}

namespace {
constexpr wchar_t filename[]=L"K1MaxManager.exe";
wstring module() {
    wchar_t path[32768];
    DWORD size=GetModuleFileNameW(nullptr,path,32768);
    return size && size<32768 ? wstring(path,size) : L"";
}
bool same(const wstring &a,const wstring &b) { return !_wcsicmp(a.c_str(),b.c_str()); }
bool installed(const wstring &file) { return same(file,wstring(lighting::directory)+L"\\"+filename); }
bool regular(const wstring &path) {
    auto attr=GetFileAttributesW(path.c_str());
    return attr!=INVALID_FILE_ATTRIBUTES && !(attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY));
}
bool source_process(HANDLE process,const wstring &path) {
    wchar_t file[32768];
    DWORD n=32768;
    return QueryFullProcessImageNameW(process,0,file,&n) && same(path,file);
}

struct Handoff {
    wstring id, target, helper, base;
    Handoff(const wstring &file,const wstring &nonce) : id(nonce) {
        target=file.substr(0,file.find_last_of(L'\\')+1)+filename;
        helper=target+L"."+id+L".apply.exe";
        base=L"Local\\K1MaxManager."+id;
    }
    wstring name(const wchar_t *suffix) const { return base+suffix; }
    wstring args(const wchar_t *step,DWORD pid) const {
        return L"--manager-"+wstring(step)+L" "+std::to_wstring(pid)+L" "+id;
    }
};
struct View {
    void *p;
    ~View() { if (p) UnmapViewOfFile(p); }
};

bool launch(const wstring &path,const wstring &args,Handle &process,HANDLE token=nullptr) {
    wstring line=L"\""+path+L"\" "+args;
    wstring dir=path.substr(0,path.find_last_of(L'\\'));
    STARTUPINFOW si{};
    si.cb=sizeof(si);
    PROCESS_INFORMATION pi{};
    BOOL ok;
    if (token) {
        void *env=nullptr;
        if (!CreateEnvironmentBlock(&env,token,FALSE)) return false;
        ok=CreateProcessWithTokenW(token,0,path.c_str(),line.data(),CREATE_UNICODE_ENVIRONMENT,
                                   env,dir.c_str(),&si,&pi);
        DestroyEnvironmentBlock(env);
    } else {
        ok=CreateProcessW(path.c_str(),line.data(),nullptr,nullptr,FALSE,0,nullptr,dir.c_str(),&si,&pi);
    }
    if (!ok) return false;
    CloseHandle(pi.hThread);
    process.reset(pi.hProcess);
    return true;
}

bool version_matches(const wstring &path,const k1_release &r) {
    DWORD dummy=0,size=GetFileVersionInfoSizeW(path.c_str(),&dummy);
    if (!size || size>1024*1024) return false;
    Bytes info(size);
    VS_FIXEDFILEINFO *v=nullptr;
    UINT n=0;
    wchar_t *original=nullptr;
    return GetFileVersionInfoW(path.c_str(),0,size,info.data()) &&
           VerQueryValueW(info.data(),L"\\",(void **)&v,&n) && n>=sizeof(*v) &&
           v->dwSignature==VS_FFI_SIGNATURE && v->dwFileType==VFT_APP &&
           v->dwFileVersionMS==(DWORD)MAKELONG(r.minor,r.major) && v->dwFileVersionLS==(DWORD)MAKELONG(0,r.patch) &&
           VerQueryValueW(info.data(),L"\\StringFileInfo\\040904b0\\OriginalFilename",(void **)&original,&n) &&
           n==sizeof(filename)/sizeof(wchar_t) && !memcmp(original,filename,sizeof(filename));
}

// Copy from the original user's shared memory into private memory before
// checking the signature. Never accept a path or a digest from the caller.
bool unpack(const Handoff &h,Bytes &data,k1_release &r) {
    Handle map(OpenFileMappingW(FILE_MAP_READ,FALSE,h.name(L".data").c_str()));
    if (!map) return false;
    View header{MapViewOfFile(map.value,FILE_MAP_READ,0,0,K1_TICKET_SIZE)};
    if (!header.p) return false;
    uint8_t record[K1_TICKET_SIZE];
    memcpy(record,header.p,sizeof(record));
    if (!k1_read_release(record,sizeof(record),&r)) return false;
    data.resize(sizeof(record)+r.size);
    View all{MapViewOfFile(map.value,FILE_MAP_READ,0,0,data.size())};
    if (!all.p) return false;
    memcpy(data.data(),all.p,data.size());
    return valid(data,r);
}

struct Staged {
    wstring path;
    bool created=false;
    ~Staged() { if (created) DeleteFileW(path.c_str()); }
    bool write(const Bytes &data,const k1_release &r) {
        Handle file(CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        if (!file) return false;
        created=true;
        DWORD n=0;
        if (!WriteFile(file.value,data.data()+K1_TICKET_SIZE,r.size,&n,nullptr) || n!=r.size ||
            !FlushFileBuffers(file.value) || SetFilePointer(file.value,0,nullptr,FILE_BEGIN)!=0) return false;
        Bytes verify(r.size);
        if (!ReadFile(file.value,verify.data(),r.size,&n,nullptr) || n!=r.size ||
            !k1_check_manager(&r,verify.data(),verify.size())) return false;
        file.reset();
        return version_matches(path,r);
    }
};

// The installed copy is the only program given to runas. It creates its
// own short-lived helper beside itself, outside user-writable temp folders.
DWORD prepare(const Handoff &h,DWORD pid,bool reopen) {
    Handle ready(OpenEventW(SYNCHRONIZE,FALSE,h.name(L".ready").c_str()));
    Handle worker;
    if (!ready || !CopyFileW(h.target.c_str(),h.helper.c_str(),TRUE)) return ERROR_CANNOT_MAKE;
    if (!launch(h.helper,h.args(reopen ? L"apply-open" : L"apply",pid),worker)) {
        DeleteFileW(h.helper.c_str());
        return ERROR_PROCESS_ABORTED;
    }
    HANDLE wait[]={worker.value,ready.value};
    DWORD status=WaitForMultipleObjects(2,wait,FALSE,20000);
    if (status==WAIT_OBJECT_0+1) return 0;
    if (status==WAIT_OBJECT_0) DeleteFileW(h.helper.c_str());
    return status==WAIT_TIMEOUT ? ERROR_TIMEOUT : ERROR_INVALID_DATA;
}

void notice(const wchar_t *message) {
    MessageBoxW(nullptr,message,L"K1 Max Manager update",MB_OK|MB_ICONERROR);
}

DWORD apply(const Handoff &h,HANDLE parent,bool reopen) {
    Handle ready(OpenEventW(EVENT_MODIFY_STATE,FALSE,h.name(L".ready").c_str()));
    Handle started(OpenEventW(SYNCHRONIZE,FALSE,h.name(L".started").c_str()));
    if (!ready || !started) return ERROR_INVALID_HANDLE;
    // Keep the original desktop user, even for an over-the-shoulder UAC
    // approval. Never fall back to launching the UI as administrator.
    Handle original,token;
    if (installed(h.target) &&
        (!OpenProcessToken(parent,TOKEN_QUERY|TOKEN_DUPLICATE,&original.value) ||
         !DuplicateTokenEx(original.value,MAXIMUM_ALLOWED,nullptr,SecurityImpersonation,TokenPrimary,&token.value)))
        return ERROR_ACCESS_DENIED;
    Bytes data;
    k1_release release{};
    Staged stage{h.target+L"."+h.id+L".new"};
    wstring backup=h.target+L"."+h.id+L".bak";
    if (!unpack(h,data,release) || !stage.write(data,release) ||
        GetFileAttributesW(backup.c_str())!=INVALID_FILE_ATTRIBUTES) return ERROR_INVALID_DATA;
    if (!SetEvent(ready.value) || WaitForSingleObject(parent,120000)!=WAIT_OBJECT_0) return ERROR_TIMEOUT;
    Handle app;
    if (ReplaceFileW(h.target.c_str(),stage.path.c_str(),backup.c_str(),0,nullptr,nullptr)) {
        stage.created=false;
        if (launch(h.target,h.args(reopen ? L"finish-open" : L"finish",GetCurrentProcessId()),app,token.value)) {
            HANDLE wait[]={started.value,app.value};
            DWORD status=WaitForMultipleObjects(2,wait,FALSE,30000);
            if (status==WAIT_OBJECT_0) {
                DeleteFileW(backup.c_str());
                return 0;
            }
            if (status!=WAIT_OBJECT_0+1) {
                notice(L"Startup was not confirmed. The backup is still in the Manager folder.");
                return ERROR_TIMEOUT;
            }
        }
        if (!ReplaceFileW(h.target.c_str(),backup.c_str(),nullptr,0,nullptr,nullptr)) {
            notice(L"Windows could not restore Manager. Keep the .bak file in the Manager folder.");
            return ERROR_GEN_FAILURE;
        }
    } else if (!regular(h.target) && !MoveFileW(backup.c_str(),h.target.c_str())) {
        notice(L"Windows could not replace Manager. Check the backup in its folder.");
        return ERROR_GEN_FAILURE;
    }
    if (launch(h.target,L"--manager-restored",app,token.value))
        notice(L"Update failed. The previous version has been restarted.");
    else notice(L"Update failed. Start the previous version of Manager again.");
    return ERROR_GEN_FAILURE;
}

wstring finish_id;
bool open_after=false;
} // namespace

DWORD install(HWND owner,const Bytes &package,bool reopen) {
    k1_release r{};
    if (!valid(package,r)) return ERROR_INVALID_DATA;
    uint8_t bytes[16];
    char id[33];
    if (BCryptGenRandom(nullptr,bytes,sizeof(bytes),BCRYPT_USE_SYSTEM_PREFERRED_RNG)!=0) return ERROR_GEN_FAILURE;
    k1_hex(bytes,sizeof(bytes),id);
    wstring file=module();
    Handoff h(file,wstring(id,id+32));
    if (!same(file,h.target) || !regular(file)) return ERROR_BAD_PATHNAME;
    Handle map(CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,(DWORD)package.size(),h.name(L".data").c_str()));
    if (!map || GetLastError()==ERROR_ALREADY_EXISTS) return ERROR_INVALID_HANDLE;
    View view{MapViewOfFile(map.value,FILE_MAP_WRITE,0,0,package.size())};
    if (!view.p) return ERROR_INVALID_HANDLE;
    memcpy(view.p,package.data(),package.size());
    Handle ready(CreateEventW(nullptr,TRUE,FALSE,h.name(L".ready").c_str()));
    if (!ready || GetLastError()==ERROR_ALREADY_EXISTS) return ERROR_INVALID_HANDLE;
    Handle started(CreateEventW(nullptr,TRUE,FALSE,h.name(L".started").c_str()));
    if (!started || GetLastError()==ERROR_ALREADY_EXISTS) return ERROR_INVALID_HANDLE;
    wstring args=h.args(reopen ? L"prepare-open" : L"prepare",GetCurrentProcessId());
    Handle child;
    if (installed(file)) {
        SHELLEXECUTEINFOW exec{};
        exec.cbSize=sizeof(exec);
        exec.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_FLAG_NO_UI|SEE_MASK_NOASYNC;
        exec.hwnd=owner;
        exec.lpVerb=L"runas";
        exec.lpFile=file.c_str();
        exec.lpParameters=args.c_str();
        exec.lpDirectory=lighting::directory;
        exec.nShow=SW_HIDE;
        if (!ShellExecuteExW(&exec)) return GetLastError();
        child.reset(exec.hProcess);
    } else if (!launch(file,args,child)) return ERROR_PROCESS_ABORTED;
    DWORD status=0;
    if (!child || WaitForSingleObject(child.value,30000)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(child.value,&status)) return ERROR_TIMEOUT;
    if (status) return status;
    return WaitForSingleObject(ready.value,0)==WAIT_OBJECT_0 ? 0 : ERROR_INVALID_HANDLE;
}

// No caller-supplied paths. Only replace K1MaxManager.exe in this program's
// own directory. Elevated operations are restricted to the managed install.
bool command(const wchar_t *line,DWORD &result) {
    if (!line || wcsncmp(line,L"--manager-",10)) return false;
    result=ERROR_INVALID_PARAMETER;
    if (!wcscmp(line,L"--manager-restored")) return false;
    int count=0;
    auto argv=CommandLineToArgvW(line,&count);
    if (!argv) return true;
    wstring action=count==3 ? argv[0] : L"", arg=count==3 ? argv[1] : L"", id=count==3 ? argv[2] : L"";
    LocalFree(argv);
    uint32_t pid=0;
    if (!process_id(arg,pid) || !valid_id(id)) return true;
    const auto file=module();
    Handoff h(file,id);
    bool worker=action==L"--manager-apply" || action==L"--manager-apply-open";
    if (!same(file,worker ? h.helper : h.target)) return true;
    if (action==L"--manager-finish" || action==L"--manager-finish-open") {
        finish_id=id;
        open_after=action==L"--manager-finish-open";
        return false;
    }
    result=ERROR_ACCESS_DENIED;
    if (!regular(file) || !regular(h.target)) return true;
    if (IsUserAnAdmin() && (!installed(h.target) || !lighting::trusted_install_folder())) return true;
    Handle old(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_INFORMATION,FALSE,pid));
    if (action==L"--manager-clean") {
        if (old && (!source_process(old.value,h.helper) || WaitForSingleObject(old.value,10000)!=WAIT_OBJECT_0)) return true;
        if (regular(h.helper) && DeleteFileW(h.helper.c_str())) result=0;
        return true;
    }
    if (!old || !source_process(old.value,h.target)) return true;
    if (action==L"--manager-prepare" || action==L"--manager-prepare-open")
        result=prepare(h,pid,action==L"--manager-prepare-open");
    if (worker) {
        result=apply(h,old.value,action==L"--manager-apply-open");
        Handle cleanup;
        if (!launch(h.target,h.args(L"clean",GetCurrentProcessId()),cleanup) && installed(h.target))
            MoveFileExW(h.helper.c_str(),nullptr,MOVEFILE_DELAY_UNTIL_REBOOT);
    }
    return true;
}

bool finish(bool &reopen) {
    if (finish_id.empty()) return false;
    wstring event=L"Local\\K1MaxManager."+finish_id+L".started";
    Handle started(OpenEventW(EVENT_MODIFY_STATE,FALSE,event.c_str()));
    if (!started || !SetEvent(started.value)) return false;
    reopen=open_after;
    return true;
}
} // namespace manager
