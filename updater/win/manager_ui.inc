// SPDX-License-Identifier: MIT
// Manager updates have a separate network worker. Only the UI thread may
// offer an install, while the device and service controls are idle.
namespace manager_ui {
using std::wstring;
constexpr int width=584, footer=268;
enum { Heading=600, MessageText, Available, Installed, Legend };
HWND dialog=nullptr;
ui::Caption caption;
bool active=true, pending=false, applying=false;
lighting::Handle worker;
std::unique_ptr<manager::Check> work;
wstring ignored, heading, message, available;
Tone tone=Tone::Normal;
bool ready=false, newer=false;

void paint_state() {
    if (!dialog) return;
    auto control=[](int id) { return GetDlgItem(dialog,id); };
    set_label(control(Heading),heading.c_str());
    SetWindowTextW(control(MessageText),message.c_str());
    set_label(control(Available),available.empty() ? L"—" : available.c_str());
    set_label(control(ID_CHECK_APP),app.stopping_check ? L"Stopping…" : app.checking_app ? L"Stop check" : L"Check now");
    set_label(control(ID_APPLY_APP),newer ? L"Install and restart" : L"Reinstall and restart");
    EnableWindow(control(ID_CHECK_APP),!app.stopping_check && !applying);
    EnableWindow(control(ID_AUTOMATIC),!applying);
    EnableWindow(control(ID_REOPEN),!applying);
    EnableWindow(control(IDCANCEL),!applying);
    EnableWindow(control(ID_IGNORE),!applying);
    EnableWindow(control(ID_APPLY_APP),!applying);
    ShowWindow(control(ID_APPLY_APP),ready ? SW_SHOWNA : SW_HIDE);
    ShowWindow(control(ID_REOPEN),ready ? SW_SHOWNA : SW_HIDE);
    ShowWindow(control(ID_IGNORE),ready && newer ? SW_SHOWNA : SW_HIDE);
    MoveWindow(control(IDCANCEL),S(ready ? 276 : 464),S(footer+14),S(100),S(32),TRUE);
    InvalidateRect(dialog,nullptr,TRUE);
}

void status(const wstring &title,const wstring &body,Tone ink) {
    heading=title;
    message=body;
    tone=ink;
    paint_state();
}

void checking(const wstring &label) {
    set_label(app.updates,label.c_str());
    refresh();
}

void shutdown() {
    if (worker) {
        work->cancel=true;
        WaitForSingleObject(worker.value,INFINITE);
        worker.reset();
    }
    work.reset();
}

void cancel() {
    if (!worker || app.stopping_check) return;
    work->cancel=true;
    app.stopping_check=true;
    checking(L"Stopping…");
    status(L"Stopping…",L"Discarding the download.",Tone::Quiet);
}

void start(bool automatic) {
    if (app.preview || worker || pending || applying || (automatic && dialog)) return;
    work=std::make_unique<manager::Check>();
    work->automatic=automatic;
    work->ignored=ignored;
    ready=newer=app.reopen_update=false;
    available.clear();
    if (SetTimer(app.window,TIMER_UPDATE,250,nullptr))
        worker.reset(CreateThread(nullptr,0,manager::check,work.get(),0,nullptr));
    if (!worker) {
        KillTimer(app.window,TIMER_UPDATE);
        status(L"Could not start the update check",L"Try again in a moment.",Tone::Error);
        return;
    }
    app.checking_app=true;
    checking(L"Checking…");
    status(L"Checking GitHub…",L"Looking for a signed K1 Max Manager release.",Tone::Info);
}

void poll() {
    if (!worker) return;
    if (WaitForSingleObject(worker.value,0)!=WAIT_OBJECT_0) {
        int percent=work->progress;
        if (!app.stopping_check && percent>=0) {
            wstring label=L"Checking ("+std::to_wstring(percent)+L"%)…";
            if (label!=window_text(app.updates)) {
                checking(label);
                status(label,L"Downloading Manager and checking it against the signed release.",Tone::Info);
            }
        }
        return;
    }
    KillTimer(app.window,TIMER_UPDATE);
    worker.reset();
    app.checking_app=app.stopping_check=false;
    checking(L"App updates");
    if (work->cancel) {
        work.reset();
        status(L"Check cancelled",L"The download was discarded.",Tone::Quiet);
    } else if (!work->error.empty()) {
        status(L"Could not check for updates",work->error,Tone::Error);
        logger.write(K1_LOG_DETAIL,"Manager update: "+narrow_utf8(message));
        work.reset();
    } else {
        available=manager::version(work->available);
        ready=!work->package.empty();
        newer=manager::number(work->available)>manager::number(manager::current);
        pending=work->automatic && ready;
        if (ready) {
            status(newer ? L"A Manager update is ready" : L"Manager is up to date",
                   L"Manager will close and restart. Windows may ask for approval. Your keyboard, radio and Lighting Service will stay as they are.",
                   newer ? Tone::Info : Tone::Success);
        } else if (!work->automatic)
            status(L"This copy is newer",L"Manager cannot install an older release.",Tone::Quiet);
    }
}

void init(HWND hwnd) {
    dialog=hwnd;
    caption={};
    active=true;
    SetWindowTextW(hwnd,L"K1 Max Manager · App updates");
    auto label=[&](int id,int x,int y,int w,int h,HFONT font,const wchar_t *text) {
        HWND child=CreateWindowExW(0,L"STATIC",text,WS_CHILD|WS_VISIBLE|SS_LEFT|SS_NOPREFIX,
            S(x),S(y),S(w),S(h),hwnd,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
        SendMessageW(child,WM_SETFONT,(WPARAM)font,TRUE);
    };
    label(dialogs::TITLE,24,14,470,24,app.fonts.dialog,L"App updates");
    label(Legend,24,62,220,18,app.fonts.small,L"Installed Manager");
    label(Legend+1,300,62,240,18,app.fonts.small,L"Available on GitHub");
    label(Installed,24,83,220,28,app.fonts.version,manager::version(manager::current).c_str());
    label(Available,300,83,240,28,app.fonts.version,L"");
    label(Heading,24,122,536,21,app.fonts.name,L"");
    label(MessageText,24,146,536,42,app.fonts.body,L"");
    auto button=[&](int id,int x,int y,int w,const wchar_t *text) {
        MoveWindow(make_button(hwnd,id,text),S(x),S(y),S(w),S(32),TRUE);
    };
    button(ID_AUTOMATIC,22,191,460,L"Check automatically at startup and every hour");
    button(ID_REOPEN,22,223,445,L"Reopen App updates after restart");
    button(ID_CHECK_APP,20,footer+14,122,L"Check now");
    button(ID_IGNORE,147,footer+14,124,L"Ignore this version");
    button(IDCANCEL,276,footer+14,100,L"Close");
    button(ID_APPLY_APP,384,footer+14,180,L"Install and restart");
    frame::place_dialog(hwnd,S(width),S(footer+60),app.window);
    paint_state();
    SendMessageW(hwnd,DM_SETDEFID,IDCANCEL,0);
    SetFocus(GetDlgItem(hwnd,IDCANCEL));
}

void apply() {
    if (!ready || !work || busy() || applying || app.preview || worker) return;
    applying=true;
    status(L"Preparing restart…",L"Checking the downloaded file before replacing Manager.",Tone::Info);
    UpdateWindow(dialog);
    DWORD result=manager::install(dialog,work->package,app.reopen_update);
    if (!result) {
        EndDialog(dialog,ID_APPLY_APP);
        return;
    }
    applying=false;
    if (result==ERROR_CANCELLED)
        status(L"Update cancelled",L"Windows approval was cancelled. Your current copy is unchanged.",Tone::Quiet);
    else status(L"Manager could not prepare the update",
                L"Keep the filename K1MaxManager.exe and check folder permissions. Windows error "+std::to_wstring(result)+L".",Tone::Error);
}

INT_PTR CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg==WM_INITDIALOG) { init(hwnd); return FALSE; }
    INT_PTR result=0;
    if (frame::dialog_message(hwnd,caption,active,msg,wp,lp,result)) return result;
    switch (msg) {
        case WM_COMMAND: {
            int id=LOWORD(wp);
            if (applying || HIWORD(wp)!=BN_CLICKED) return TRUE;
            if (id==IDCANCEL) { EndDialog(hwnd,id); return TRUE; }
            if (!lp || (HWND)lp!=GetDlgItem(hwnd,id) || !IsWindowEnabled((HWND)lp)) return TRUE;
            if (id==ID_CHECK_APP) {
                if (worker) cancel(); else start(false);
            } else if (id==ID_AUTOMATIC) {
                DWORD enable=!app.auto_update;
                if (app.preview || RegSetKeyValueW(HKEY_CURRENT_USER,preference_key,L"AutoCheckForUpdates",
                                                    REG_DWORD,&enable,sizeof(enable))==ERROR_SUCCESS)
                    app.auto_update=enable!=0;
                else status(L"Could not save your preference",L"Check your Windows account permissions.",Tone::Error);
                InvalidateRect((HWND)lp,nullptr,TRUE);
            } else if (id==ID_REOPEN) {
                app.reopen_update=!app.reopen_update;
                InvalidateRect((HWND)lp,nullptr,TRUE);
            } else if (id==ID_IGNORE && ready && newer) {
                if (!app.preview && RegSetKeyValueW(HKEY_CURRENT_USER,preference_key,L"IgnoredUpdateVersion",REG_SZ,
                        available.c_str(),(DWORD)((available.size()+1)*sizeof(wchar_t)))!=ERROR_SUCCESS)
                    status(L"Could not save your preference",L"This release may appear again.",Tone::Error);
                else { ignored=available; EndDialog(hwnd,id); }
            } else if (id==ID_APPLY_APP) apply();
            return TRUE;
        }
        case WM_CLOSE: if (!applying) EndDialog(hwnd,IDCANCEL); return TRUE;
        case WM_DRAWITEM: draw_button(reinterpret_cast<DRAWITEMSTRUCT *>(lp)); return TRUE;
        case WM_CTLCOLORSTATIC: {
            int id=GetDlgCtrlID((HWND)lp);
            const auto &p=colors();
            SetBkColor((HDC)wp,p.bg);
            SetTextColor((HDC)wp,id==Heading ? p.ink(tone) :
                id==Legend || id==Legend+1 || id==MessageText ? p.secondary : p.text);
            return (INT_PTR)app.bg_brush;
        }
        case WM_ERASEBKGND: return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc=BeginPaint(hwnd,&ps);
            FillRect(dc,&ps.rcPaint,app.bg_brush);
            {
                Canvas canvas(dc);
                frame::paint_dialog(canvas.g,hwnd,caption,active,S(footer));
            }
            EndPaint(hwnd,&ps);
            return TRUE;
        }
        case WM_DESTROY: dialog=nullptr; return TRUE;
    }
    return FALSE;
}

void show() {
    app.stage_dialog=true;
    pending=false;
    app.reopen_update=false;
    INT_PTR action=dialogs::run(proc,0);
    if (action==ID_APPLY_APP) {
        DestroyWindow(app.window);
        return;
    }
    app.stage_dialog=false;
    if (worker) cancel();
    else work.reset();
    ready=false;
}

void prompt() {
    if (pending && !busy() && !app.stage_dialog && IsWindowEnabled(app.window)) show();
}

void click() {
    if (worker) { cancel(); return; }
    if (busy() || app.stage_dialog) return;
    if (!pending) start(false);
    show();
}

[[maybe_unused]] void startup(const wchar_t *line) {
    DWORD value=1,size=sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER,preference_key,L"AutoCheckForUpdates",RRF_RT_REG_DWORD,
                     nullptr,&value,&size)==ERROR_SUCCESS) app.auto_update=value!=0;
    wchar_t buffer[32]{};
    size=sizeof(buffer);
    if (RegGetValueW(HKEY_CURRENT_USER,preference_key,L"IgnoredUpdateVersion",RRF_RT_REG_SZ,
                     nullptr,buffer,&size)==ERROR_SUCCESS) ignored=buffer;
    SetTimer(app.window,TIMER_HOURLY,60*60*1000,nullptr);
    bool reopen=false;
    if (manager::finish(reopen)) {
        logger.write(K1_LOG_INFO,"K1 Max Manager " K1_MANAGER_VERSION " installed.");
        if (reopen) {
            available=manager::version(manager::current);
            status(L"Manager was updated",L"The new version started successfully.",Tone::Success);
            pending=true;
        }
    } else if (app.auto_update && (!line || wcscmp(line,L"--manager-restored"))) start(true);
}
} // namespace manager_ui
