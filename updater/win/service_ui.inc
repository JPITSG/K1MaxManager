// SPDX-License-Identifier: GPL-2.0-or-later
namespace service_ui {
constexpr UINT updated=WM_APP+29;
struct Work {
    HWND window;
    unsigned serial;
    Action action;
    bool details;
    DWORD error=0;
    lighting::Snapshot result{};
    ~Work() { result.forget_details(); }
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
    if (w->details && command==lighting::Command::Status) command=lighting::Command::Details;
    w->result=lighting::inspect(command);
    if (command==lighting::Command::Probe || command==lighting::Command::Delayed) {
        if (!w->result.live) w->error=ERROR_PIPE_NOT_CONNECTED;
        else if (w->details) w->result=lighting::inspect(lighting::Command::Details);
    }
    if (!PostMessageW(w->window,WM_SERVICE_REPORT,0,(LPARAM)w)) delete w;
    return 0;
}

void launch(Action action) {
    if (app.preview || busy()) return;
    auto w=new Work{app.window,++app.service_serial,action,app.service_dialog || app.solar_dialog};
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
    bool viewing=app.service_dialog || app.solar_dialog;
    app.service_poll=GetTickCount64()+(viewing ? 800 : 2000);
    if (!viewing) w->result.forget_details();
    const auto old=app.service.info;
    bool changed=app.service.status!=w->result.status || app.service.live!=w->result.live;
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
    if (changed || s.info.state!=old.state || s.info.confirmed!=old.confirmed ||
        s.info.error!=old.error || s.info.solar!=old.solar) {
        std::wstring line=L"Lighting service · "+card().pill;
        if (s.live) {
            line+=L" · "+detail();
            if (s.info.state==State::Confirmed) line+=L" · "+verified();
            if (s.info.solar!=Solar::Legacy) line+=L" · Solar sync · "+sync_status();
        }
        if (s.error) line+=format(L" · Windows error %lu",s.error);
        logger.write(K1_LOG_INFO,narrow_utf8(line));
    }
    delete w;
    if (app.service_dialog) SendMessageW(app.service_dialog,updated,0,0);
    if (app.solar_dialog) SendMessageW(app.solar_dialog,updated,0,0);
    refresh();
}

void perform(Action action) {
    if (busy() || app.stage_dialog || action==Action::Inspect) return;
    if (action!=Action::Probe && action!=Action::Delayed) {
        bool remove=action==Action::Remove;
        auto heading=std::wstring(lighting::label(action))+L"?";
        auto body=remove ? L"Stop the service, remove its Windows registration and delete K1MaxLighting.exe. Manager and keyboard settings will stay in place." :
                  action==Action::Install ? L"Install the bundled service in C:\\Program Files\\K1MaxManager. It starts with Windows and applies the RGB schedule whenever the keyboard has valid solar settings." :
                  action==Action::Update ? L"Enable automatic RGB with the bundled service. It will read your keyboard settings and immediately apply the current on or off state." :
                  action==Action::Stop ? L"Pause automatic RGB until the service starts again or Windows restarts. The current RGB state will stay unchanged." :
                  L"Start a new service session and apply the saved solar schedule if available. Session statistics will reset.";
        app.stage_dialog=true;
        bool accepted=dialogs::show({L"K1 Max Lighting Service",{
            {Icon::Bulb,colors().accent,heading,body},
            {Icon::Info,colors().muted,L"Administrator approval",L"Windows will ask for permission. Both firmware images and your saved settings stay unchanged."}
        },lighting::label(action)});
        app.stage_dialog=false;
        if (!accepted) return;
    }
    launch(action);
}

#include "service_panel.inc"
} // namespace service_ui
