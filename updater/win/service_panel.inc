// SPDX-License-Identifier: MIT
// Live service details. Keep location data off the dashboard and out of logs.
namespace panel {
constexpr int width=640, height=632, footer=572;
constexpr int running_right=594; // Left of the close button.
enum { Version=601, Running, Summary, Latitude, Longitude, Offset, LatLabel, LonLabel, OffsetLabel,
       LastPull, LastEdit, Counts, Connection, Started, Latest, Success, Next, Note, Automatic, Morning, Evening, NextSwitch, LastCommand };
constexpr Action actions[]={Action::Probe,Action::Delayed,Action::Stop,Action::Restart,Action::Update,Action::Remove};
constexpr int name_label=-2; // Muted field names.

void set(HWND hwnd,int id,const std::wstring &value) {
    wchar_t current[256]{};
    GetDlgItemTextW(hwnd,id,current,256);
    if (value!=current) SetDlgItemTextW(hwnd,id,value.c_str());
}

// The state sits left of the close button, sized to its text so a dot fits.
void running_state(HWND hwnd,const std::wstring &value) {
    wchar_t current[64]{};
    GetDlgItemTextW(hwnd,Running,current,64);
    if (value==current) return;
    HDC dc=GetDC(hwnd);
    const int w=text_width(dc,app.fonts.button,value);
    ReleaseDC(hwnd,dc);
    HWND label=GetDlgItem(hwnd,Running);
    SetWindowPos(label,nullptr,S(running_right)-w,S(14),w,S(20),SWP_NOZORDER|SWP_NOACTIVATE);
    SetWindowTextW(label,value.c_str());
    const RECT header={S(300),0,S(running_right),S(frame::dialog_header)};
    InvalidateRect(hwnd,&header,FALSE);
}

void update(HWND hwnd) {
    const auto &s=app.service;
    const auto &r=s.info;
    const auto &d=s.cache;
    bool running=s.status==Status::Running;
    bool ready=s.detailed && r.solar==Solar::Ready;
    set(hwnd,Version,L"Version "+(s.version.empty() ? L"—" : s.version)+
        (s.auto_start ? L"  ·  Automatic startup" : L"  ·  Manual or disabled"));
    running_state(hwnd,running ? L"Running" : s.status==Status::Stopped ? L"Stopped" : L"Unavailable");
    set(hwnd,Summary,s.live ? sync_status() : L"No live data");
    set(hwnd,Latitude,ready ? degrees(solar_value(&d.value,0))+L"°" : L"—");
    set(hwnd,Longitude,ready ? degrees(solar_value(&d.value,1))+L"°" : L"—");
    set(hwnd,Offset,ready ? format(L"%+d s",solar_value(&d.value,2)) : L"—");
    set(hwnd,LastPull,timestamp(d.pulled,true));
    set(hwnd,LastEdit,!s.detailed ? L"—" : !d.edited ? L"No edits this session" :
        (d.edit==lighting::Edit::Save ? L"Saved  " : L"Cleared  ")+timestamp(d.edited,true));
    const auto &a=s.automatic;
    set(hwnd,Automatic,automatic_status(s));
    auto times=ready ? today(d.value,lighting::utc_now()) : Daylight{};
    set(hwnd,Morning,L"Sunrise "+times.sunrise+L"  ·  Off "+times.off);
    set(hwnd,Evening,L"Sunset "+times.sunset+L"  ·  On "+times.on);
    set(hwnd,NextSwitch,next_switch(a.plan));
    set(hwnd,LastCommand,!a.confirmed ? L"—" :
        (a.last==Target::On ? L"On  " : L"Off  ")+timestamp(a.confirmed,true));
    auto counts=std::to_wstring(r.checks)+(r.checks==1 ? L" check" : L" checks");
    if (s.detailed) counts+=L"  ·  "+std::to_wstring(d.pulls)+(d.pulls==1 ? L" pull" : L" pulls");
    set(hwnd,Counts,s.live ? counts : L"—");
    auto connection=s.live && r.state==State::Confirmed ? verified() : detail();
    if (s.monitored) {
        switch (s.monitoring.watch) {
            case lighting::Watch::Online: connection+=L"  ·  Watching reconnects"; break;
            case lighting::Watch::Offline: connection+=L"  ·  Disconnected"; break;
            case lighting::Watch::Unavailable: connection+=L"  ·  Watch unavailable"; break;
            default: break;
        }
    }
    set(hwnd,Connection,connection);
    set(hwnd,Started,timestamp(r.started,true));
    set(hwnd,Latest,timestamp(r.attempted,true));
    set(hwnd,Success,timestamp(r.confirmed,true));
    set(hwnd,Next,timestamp(r.next,true));
    set(hwnd,Note,!s.live ? L"Session data is available while the service is running." :
        r.solar==Solar::Legacy || s.version==L"0.0.2" ? L"Update the service to enable automatic RGB." :
        r.solar==Solar::Unsupported ? L"Install keyboard 0.0.9 or later for solar settings." :
        r.solar==Solar::Invalid ? L"Clear the invalid record in Solar settings, then save again." :
        r.solar==Solar::Empty ? L"Add a location and offset in Solar settings." :
        r.generation==9 ? L"Update the keyboard to preserve manual changes." :
        s.version==L"0.0.3" ? L"Update the service to monitor keyboard reconnects." :
        r.solar==Solar::Ready && r.state!=State::Confirmed ? L"Showing the last reading. A fresh check is pending." :
        a.delivery==Delivery::Manual ? L"Manual RGB stays in effect until the next scheduled switch." :
        a.delivery==Delivery::Declined ? L"Keyboard declined RGB. Check power, then choose Check now." :
        a.delivery==Delivery::Unconfirmed ? (a.error ? format(L"RGB unconfirmed  ·  Windows 0x%08lX  ·  Retrying",(unsigned long)a.error) :
                                                      L"Waiting to retry an unconfirmed RGB command.") :
        s.monitoring.watch==lighting::Watch::Unavailable ? L"Use Check now after reconnecting. Scheduled switches still run." :
        s.monitored ? format(L"Reconnects this session: %lu  ·  Times are local",(unsigned long)s.monitoring.reconnects) :
        L"All times are local to this PC. Keyboard idle timeout still applies.");
    bool available=installed() && !busy();
    for (auto action : actions) {
        int id=ID_SVC_FIRST+(int)action;
        if (action==Action::Stop) set(hwnd,id,running ? L"Stop" : L"Start");
        if (action==Action::Update) set(hwnd,id,primary()==Action::Update ? L"Update service" : L"Reinstall");
        bool enabled=available;
        if (action==Action::Probe || action==Action::Delayed) enabled=enabled && s.live && r.state!=State::Checking;
        if (action==Action::Restart) enabled=enabled && running;
        EnableWindow(GetDlgItem(hwnd,id),enabled);
    }
}

struct Panel {
    Action selection=Action::Inspect;
    ui::Caption caption;
    bool active=true;
};

void init(HWND hwnd) {
    app.service_dialog=hwnd;
    SetWindowTextW(hwnd,L"K1 Max Lighting Service");
    auto label=[&](int id,int x,int y,int w,int h,HFONT font,const wchar_t *title=L"",DWORD align=SS_LEFT) {
        HWND child=CreateWindowExW(0,L"STATIC",title,WS_CHILD|WS_VISIBLE|SS_NOPREFIX|SS_CENTERIMAGE|align,
            S(x),S(y),S(w),S(h),hwnd,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
        SendMessageW(child,WM_SETFONT,(WPARAM)font,TRUE);
    };
    label(-1,24,9,300,30,app.fonts.large,L"Lighting service");
    label(Version,24,40,420,18,app.fonts.small);
    label(Running,running_right-1,14,1,20,app.fonts.button,L"",SS_RIGHT);

    label(-1,24,80,250,20,app.fonts.heading,L"Solar settings");
    label(Summary,340,80,276,20,app.fonts.button,L"",SS_RIGHT);
    const wchar_t *fields[]={L"Latitude",L"Longitude",L"Offset"};
    for (int i=0;i<3;++i) {
        label(LatLabel+i,26+197*i,114,194,18,app.fonts.small,fields[i],SS_CENTER);
        label(Latitude+i,26+197*i,134,194,26,app.fonts.large,L"",SS_CENTER);
    }
    label(name_label,24,184,200,22,app.fonts.body,L"Last pull from keyboard");
    label(LastPull,240,184,376,22,app.fonts.body,L"",SS_RIGHT);
    label(name_label,24,208,200,22,app.fonts.body,L"Last edit in Manager");
    label(LastEdit,240,208,376,22,app.fonts.body,L"",SS_RIGHT);

    label(-1,24,250,240,20,app.fonts.heading,L"Automatic RGB");
    label(Automatic,300,250,316,20,app.fonts.button,L"",SS_RIGHT);
    label(Morning,24,278,296,22,app.fonts.button);
    label(Evening,320,278,296,22,app.fonts.button,L"",SS_RIGHT);
    label(name_label,24,304,200,22,app.fonts.body,L"Next switch");
    label(NextSwitch,240,304,376,22,app.fonts.body,L"",SS_RIGHT);
    label(name_label,24,328,210,22,app.fonts.body,L"Last schedule confirmation");
    label(LastCommand,240,328,376,22,app.fonts.body,L"",SS_RIGHT);

    label(-1,24,370,240,20,app.fonts.heading,L"Service session");
    label(Counts,316,370,300,20,app.fonts.small,L"",SS_RIGHT);
    label(Connection,24,396,592,22,app.fonts.body);
    const wchar_t *names[]={L"Started",L"Last attempt",L"Last success",L"Next check"};
    for (int i=0;i<4;++i) {
        int x=24+(i%2)*308,y=424+(i/2)*24;
        label(name_label,x,y,100,22,app.fonts.body,names[i]);
        label(Started+i,x+100,y,184,22,app.fonts.body,L"",SS_RIGHT);
    }
    label(Note,24,footer+14,480,32,app.fonts.small);
    const wchar_t *buttons[]={L"Check now",L"Check in 15 s",L"Stop",L"Restart",L"Reinstall",L"Uninstall"};
    for (int i=0;i<6;++i) {
        HWND b=make_button(hwnd,ID_SVC_FIRST+(int)actions[i],buttons[i]);
        MoveWindow(b,S(24+(i%3)*200),S(488+(i/3)*40),S(192),S(32),TRUE);
    }
    HWND close=make_button(hwnd,IDCANCEL,L"Close");
    MoveWindow(close,S(width-20-96),S(footer+14),S(96),S(32),TRUE);
    frame::place_dialog(hwnd,S(width),S(height),app.window);
    update(hwnd);
    launch(Action::Inspect);
    SendMessageW(hwnd,DM_SETDEFID,IDCANCEL,0);
    SetFocus(close);
}

void paint(HWND hwnd,const Panel &panel) {
    const auto &p=colors();
    PAINTSTRUCT ps;
    HDC dc=BeginPaint(hwnd,&ps);
    FillRect(dc,&ps.rcPaint,app.bg_brush);
    wchar_t state[64]={};
    GetDlgItemTextW(hwnd,Running,state,64);
    const int dot_x=S(running_right)-text_width(dc,app.fonts.button,state)-S(11);
    {
        Canvas canvas(dc);
        auto &g=canvas.g;
        const int line=hairline();
        frame::paint_dialog(g,hwnd,panel.caption,panel.active,S(footer));
        if (state[0])
            dot(g,(float)dot_x,(float)S(24),(float)S(7),app.service.status==Status::Running ? p.success : p.warning);
        box(g,area(24,108,616,172),(float)S(8),p.bg,p.line,(float)line);
        for (int x : {221,418}) fill(g,{S(x),S(118),S(x)+line,S(162)},p.line);
        for (int y : {240,360,476}) fill(g,{S(24),S(y),S(width-24),S(y)+line},p.line);
    }
    EndPaint(hwnd,&ps);
}

INT_PTR CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto *panel=reinterpret_cast<Panel *>(GetWindowLongPtrW(hwnd,DWLP_USER));
    const auto &p=colors();
    if (msg==WM_INITDIALOG) {
        SetWindowLongPtrW(hwnd,DWLP_USER,lp);
        init(hwnd);
        return FALSE;
    }
    if (!panel) return FALSE;
    INT_PTR result=0;
    if (frame::dialog_message(hwnd,panel->caption,panel->active,msg,wp,lp,result)) return result;
    switch (msg) {
        case updated: update(hwnd); return TRUE;
        case WM_COMMAND: {
            int id=LOWORD(wp);
            if (id==IDCANCEL || id==IDOK) { EndDialog(hwnd,IDCANCEL); return TRUE; }
            if (busy() || HIWORD(wp)!=BN_CLICKED || !lp || (HWND)lp!=GetDlgItem(hwnd,id) ||
                !IsWindowEnabled((HWND)lp)) return TRUE;
            for (auto action : actions) {
                if (id!=ID_SVC_FIRST+(int)action) continue;
                if (action==Action::Probe || action==Action::Delayed) {
                    launch(action);
                    update(hwnd);
                } else {
                    panel->selection=action==Action::Stop && app.service.status==Status::Stopped ? Action::Start : action;
                    EndDialog(hwnd,IDOK);
                }
                return TRUE;
            }
            return FALSE;
        }
        case WM_CLOSE: EndDialog(hwnd,IDCANCEL); return TRUE;
        case WM_DRAWITEM: draw_button(reinterpret_cast<DRAWITEMSTRUCT *>(lp)); return TRUE;
        case WM_CTLCOLORSTATIC: {
            int id=GetDlgCtrlID((HWND)lp);
            COLORREF ink=p.text;
            if (id==name_label || id==Version || id==Note || id==Counts || (id>=LatLabel && id<=OffsetLabel)) ink=p.muted;
            if (id==Automatic) {
                auto delivery=app.service.automatic.delivery;
                ink=delivery==Delivery::Confirmed ? p.success : delivery==Delivery::Idle ? p.muted : p.warning;
            }
            if (id==NextSwitch) ink=p.info;
            if (id==Summary) ink=app.service.info.solar==Solar::Ready && app.service.info.state==State::Confirmed ?
                                p.success : app.service.info.solar==Solar::Invalid ? p.error : p.secondary;
            SetBkColor((HDC)wp,id==Note ? p.sub : p.bg);
            SetTextColor((HDC)wp,ink);
            return (INT_PTR)(id==Note ? app.sub_brush : app.bg_brush);
        }
        case WM_ERASEBKGND: return TRUE;
        case WM_PAINT:
            paint(hwnd,*panel);
            return TRUE;
        case WM_DESTROY:
            app.service_dialog=nullptr;
            if (!app.preview) app.service.forget_details();
            return TRUE;
    }
    return FALSE;
}
} // namespace panel

void manage() {
    if (!installed() || busy() || app.stage_dialog) return;
    panel::Panel state;
    app.stage_dialog=true;
    dialogs::run(panel::proc,(LPARAM)&state);
    app.stage_dialog=false;
    if (state.selection!=Action::Inspect) perform(state.selection);
}
