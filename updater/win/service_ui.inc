// SPDX-License-Identifier: GPL-2.0-or-later
namespace service_ui {
struct Work {
    HWND window;
    unsigned serial;
    Action action;
    DWORD error=0;
    lighting::Snapshot result{};
};

DWORD WINAPI run(void *param) {
    auto w=static_cast<Work *>(param);
    lighting::Command command=lighting::Command::Status;
    if (w->action==Action::Probe) command=lighting::Command::Probe;
    else if (w->action==Action::Delayed) command=lighting::Command::Delayed;
    else if (w->action!=Action::Inspect) {
        HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        w->error=lighting::elevate(w->window,w->action);
        if (SUCCEEDED(hr)) CoUninitialize();
    }
    w->result=lighting::inspect(command);
    if (command!=lighting::Command::Status && !w->result.live) w->error=ERROR_PIPE_NOT_CONNECTED;
    if (!PostMessageW(w->window,WM_SERVICE_REPORT,0,(LPARAM)w)) delete w;
    return 0;
}

void launch(Action action) {
    if (app.preview || busy()) return;
    auto w=new Work{app.window,++app.service_serial,action};
    app.service_reading=true;
    if (action!=Action::Inspect) {
        app.job=JOB_SERVICE;
        logger.write(K1_LOG_INFO,"Lighting service · "+narrow_utf8(lighting::label(action)));
        refresh();
    }
    HANDLE thread=CreateThread(nullptr,0,run,w,0,nullptr);
    if (thread) CloseHandle(thread);
    else {
        app.job=JOB_NONE;
        app.service_reading=false;
        delete w;
        logger.write(K1_LOG_INFO,"Cannot launch the service operation.");
        refresh();
    }
}

std::wstring detail() {
    const auto &s=app.service;
    const auto &r=s.info;
    if (!s.live) return s.status==Status::Stopped ? L"Start the service to check the paired keyboard." :
                                                   L"The status pipe is unavailable. Try again after startup.";
    std::wstring text=link();
    if (r.step!=lighting::Step::None) {
        const wchar_t *names[]={L"",L"discovery",L"identity",L"control channel",L"read",L"write",L"reply"};
        text+=L" · "+std::wstring(names[(unsigned)r.step]);
    }
    if (r.error) text+=format(L" · Windows 0x%08lX",r.error);
    return text;
}

void complete(Work *w) {
    if (w->serial!=app.service_serial) { delete w; return; }
    app.service_reading=false;
    app.service_poll=GetTickCount64()+2000;
    auto old=app.service;
    app.service=w->result;
    const auto &s=app.service;
    if (w->action!=Action::Inspect) {
        app.job=JOB_NONE;
        if (w->error) {
            std::wstring reason=w->error==ERROR_CANCELLED ? L"Windows administrator approval cancelled." :
                                   format(L"Service operation failed · Windows error %lu",w->error);
            logger.write(K1_LOG_INFO,narrow_utf8(reason));
            set_status(reason,Tone::Error,-1);
        } else {
            auto line=w->action==Action::Delayed ? L"Bluetooth check scheduled in 15 seconds. You can close Manager." :
                      w->action==Action::Probe ? L"Service Bluetooth check requested." :
                      w->action==Action::Remove ? L"Lighting service removed." :
                      w->action==Action::Stop ? L"Lighting service stopped." :
                      L"Lighting service started.";
            logger.write(K1_LOG_INFO,narrow_utf8(line));
            set_status(line,Tone::Success,-1);
        }
    }
    if (s.status!=old.status || s.live!=old.live || s.info.state!=old.info.state ||
        s.info.confirmed!=old.info.confirmed || s.info.error!=old.info.error) {
        std::wstring line=L"Lighting service · "+card().pill;
        if (s.live) {
            line+=L" · "+detail();
            if (s.info.state==State::Confirmed) line+=L" · "+verified();
        }
        if (s.error) line+=format(L" · Windows error %lu",s.error);
        logger.write(K1_LOG_INFO,narrow_utf8(line));
    }
    delete w;
    refresh();
}

void perform(Action action) {
    if (busy() || app.stage_dialog || action==Action::Inspect) return;
    if (action!=Action::Probe && action!=Action::Delayed) {
        bool remove=action==Action::Remove;
        auto heading=std::wstring(lighting::label(action))+L"?";
        auto body=remove ? L"Stop the service, remove its Windows registration and delete K1MaxLighting.exe. Manager and keyboard settings will stay in place." :
                  action==Action::Install ? L"Install the bundled service in C:\\Program Files\\K1MaxManager. It starts automatically with Windows and checks Bluetooth even when Manager is closed." :
                  action==Action::Update ? L"Replace the installed service with the bundled version and start it again. Manager and both firmware images stay unchanged." :
                  action==Action::Stop ? L"Stop independent Bluetooth checks until the service is started again or Windows restarts." :
                  L"Start a new service session and check the paired keyboard. Session statistics will reset.";
        app.stage_dialog=true;
        bool accepted=dialogs::show({L"K1 Max Lighting Service",{
            {Icon::Bulb,colors().accent,heading,body},
            {Icon::Info,colors().muted,L"Administrator approval",L"Windows will ask for permission. This operation does not flash either chip or change RGB."}
        },lighting::label(action)});
        app.stage_dialog=false;
        if (!accepted) return;
    }
    launch(action);
}

void manage() {
    if (!installed() || busy() || app.stage_dialog) return;
    const auto &s=app.service;
    const auto &r=s.info;
    bool running=s.status==Status::Running;
    auto heading=card().pill+L" · "+s.version+(s.automatic ? L" · Automatic" : L" · Manual / disabled");
    std::wstring timing=s.live ? L"Started   "+timestamp(r.started,true)+L"\nLast attempt   "+timestamp(r.attempted,true)+
        L"\nLast success   "+timestamp(r.confirmed,true)+L"\nNext check   "+timestamp(r.next,true)+
        format(L"\nChecks this session   %lu",(unsigned long)r.checks) : L"Session statistics unavailable.";
    Action selected=Action::Inspect;
    app.stage_dialog=true;
    dialogs::show({L"K1 Max Lighting Service",{
        {Icon::Bulb,colors().accent,heading,L"Runs independently of Manager. This version checks Bluetooth connectivity only."},
        {Icon::Bluetooth,colors().violet,detail(),verified()},
        {Icon::Clock,colors().muted,L"Session snapshot",timing},
        {Icon::Info,colors().muted,L"Independent check",L"Choose Check in 15 s, close Manager and reopen it later to see the last success time."}
    },nullptr,&selected,running,s.live && r.state!=State::Checking});
    app.stage_dialog=false;
    if (selected!=Action::Inspect) perform(selected);
}
} // namespace service_ui
