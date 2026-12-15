// SPDX-License-Identifier: GPL-2.0-or-later
// Live service details. Keep location data off the dashboard and out of logs.
namespace panel {
constexpr int width=634, height=776;
enum { Version=601, Running, Summary, Latitude, Longitude, Offset, LatLabel, LonLabel, OffsetLabel,
       LastPull, LastEdit, Counts, Connection, Started, Latest, Success, Next, Note, Automatic, Morning, Evening, NextSwitch, LastCommand };
constexpr Action actions[]={Action::Probe,Action::Delayed,Action::Stop,Action::Restart,Action::Update,Action::Remove};

void set(HWND hwnd,int id,const std::wstring &value) {
    wchar_t current[256]{};
    GetDlgItemTextW(hwnd,id,current,256);
    if (value!=current) SetDlgItemTextW(hwnd,id,value.c_str());
}

void update(HWND hwnd) {
    const auto &s=app.service;
    const auto &r=s.info;
    const auto &d=s.cache;
    bool running=s.status==Status::Running;
    bool ready=s.detailed && r.solar==Solar::Ready;
    set(hwnd,Version,L"Version "+(s.version.empty() ? L"—" : s.version)+
        (s.auto_start ? L"   ·   Automatic startup" : L"   ·   Manual or disabled"));
    set(hwnd,Running,running ? L"Running" : s.status==Status::Stopped ? L"Stopped" : L"Unavailable");
    set(hwnd,Summary,s.live ? sync_status() : L"No live data");
    set(hwnd,Latitude,ready ? degrees(solar_value(&d.value,0))+L"°" : L"—");
    set(hwnd,Longitude,ready ? degrees(solar_value(&d.value,1))+L"°" : L"—");
    set(hwnd,Offset,ready ? format(L"%+d s",solar_value(&d.value,2)) : L"—");
    set(hwnd,LastPull,timestamp(d.pulled,true));
    set(hwnd,LastEdit,!s.detailed ? L"—" : !d.edited ? L"No edits this session" :
        (d.edit==lighting::Edit::Save ? L"Saved   " : L"Cleared   ")+timestamp(d.edited,true));
    const auto &a=s.automatic;
    set(hwnd,Automatic,automatic_status(s));
    auto times=ready ? today(d.value,lighting::utc_now()) : Daylight{};
    set(hwnd,Morning,L"Sunrise   "+times.sunrise+L"   ·   Off   "+times.off);
    set(hwnd,Evening,L"Sunset   "+times.sunset+L"   ·   On   "+times.on);
    set(hwnd,NextSwitch,next_switch(a.plan));
    set(hwnd,LastCommand,!a.confirmed ? L"—" :
        (a.last==Target::On ? L"On   " : L"Off   ")+timestamp(a.confirmed,true));
    auto counts=std::to_wstring(r.checks)+(r.checks==1 ? L" check" : L" checks");
    if (s.detailed) counts+=L"   ·   "+std::to_wstring(d.pulls)+(d.pulls==1 ? L" pull" : L" pulls");
    set(hwnd,Counts,s.live ? counts : L"—");
    auto connection=s.live && r.state==State::Confirmed ? verified() : detail();
    if (s.monitored) {
        switch (s.monitoring.watch) {
            case lighting::Watch::Online: connection+=L"   ·   Watching reconnects"; break;
            case lighting::Watch::Offline: connection+=L"   ·   Disconnected"; break;
            case lighting::Watch::Unavailable: connection+=L"   ·   Watch unavailable"; break;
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
        r.generation==9 ? L"Update the keyboard to 0.1.0 to preserve manual changes." :
        s.version==L"0.0.3" ? L"Update the service to monitor keyboard reconnects." :
        r.solar==Solar::Ready && r.state!=State::Confirmed ? L"Showing the last reading. A fresh check is pending." :
        a.delivery==Delivery::Manual ? L"Manual RGB stays in effect until the next scheduled switch." :
        a.delivery==Delivery::Declined ? L"Keyboard declined RGB. Check power, then choose Check now." :
        a.delivery==Delivery::Unconfirmed ? (a.error ? format(L"RGB unconfirmed   ·   Windows 0x%08lX   ·   Retrying",(unsigned long)a.error) :
                                                      L"Waiting to retry an unconfirmed RGB command.") :
        s.monitoring.watch==lighting::Watch::Unavailable ? L"Use Check now after reconnecting. Scheduled switches still run." :
        s.monitored ? format(L"Reconnects this session   %lu     ·     Times shown in local time",(unsigned long)s.monitoring.reconnects) :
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
    HBRUSH inset=nullptr;
};

void init(HWND hwnd,Panel &panel) {
    app.service_dialog=hwnd;
    panel.inset=CreateSolidBrush(colors().inset);
    SetWindowTextW(hwnd,L"K1 Max Lighting Service");
    theme_caption(hwnd);
    auto label=[&](int id,int x,int y,int w,int h,HFONT font,const wchar_t *title=L"",DWORD align=SS_LEFT) {
        HWND child=CreateWindowExW(0,L"STATIC",title,WS_CHILD|WS_VISIBLE|SS_NOPREFIX|SS_CENTERIMAGE|align,
            S(x),S(y),S(w),S(h),hwnd,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
        SendMessageW(child,WM_SETFONT,(WPARAM)font,TRUE);
    };
    label(-1,80,19,350,28,app.subtitle,L"Lighting service");
    label(-1,54,96,260,28,app.mid,L"Solar settings");
    label(-1,54,302,245,28,app.mid,L"Automatic RGB");
    label(Automatic,300,302,308,28,app.button,L"",SS_RIGHT);
    label(Morning,26,336,298,23,app.button);
    label(Evening,322,336,286,23,app.button,L"",SS_RIGHT);
    label(-2,26,367,200,25,app.body,L"Next switch");
    label(NextSwitch,240,367,368,25,app.body,L"",SS_RIGHT);
    label(-2,26,396,210,25,app.body,L"Last schedule confirmation");
    label(LastCommand,240,396,368,25,app.body,L"",SS_RIGHT);
    label(-1,54,456,240,28,app.mid,L"Service session");
    label(Version,80,47,370,23,app.small);
    label(Running,440,30,168,26,app.button,L"",SS_RIGHT);
    label(Summary,372,97,236,26,app.button,L"",SS_RIGHT);
    const wchar_t *fields[]={L"Latitude",L"Longitude",L"Offset"};
    for (int i=0;i<3;++i) {
        label(LatLabel+i,35+194*i,143,176,21,app.small,fields[i],SS_CENTER);
        label(Latitude+i,35+194*i,165,176,32,app.big,L"",SS_CENTER);
    }
    label(-2,26,220,200,25,app.body,L"Last pull from keyboard");
    label(-2,26,249,200,25,app.body,L"Last edit in Manager");
    label(LastPull,240,220,368,25,app.body,L"",SS_RIGHT);
    label(LastEdit,240,249,368,25,app.body,L"",SS_RIGHT);
    label(Counts,316,456,292,28,app.small,L"",SS_RIGHT);
    label(Connection,26,488,582,26,app.body);
    const wchar_t *names[]={L"Started",L"Last attempt",L"Last success",L"Next check"};
    for (int i=0;i<4;++i) {
        int x=26+(i%2)*306,y=524+(i/2)*28;
        label(-2,x,y,102,24,app.body,names[i]);
        label(Started+i,x+102,y,174,24,app.body,L"",SS_RIGHT);
    }
    label(Note,26,720,470,30,app.small);
    const wchar_t *buttons[]={L"Check now",L"Check in 15 s",L"Stop",L"Restart",L"Reinstall",L"Uninstall"};
    for (int i=0;i<6;++i) {
        HWND b=make_button(hwnd,ID_SVC_FIRST+(int)actions[i],buttons[i]);
        MoveWindow(b,S(26+(i%3)*197),S(612+(i/3)*49),S(188),S(40),TRUE);
    }
    HWND close=make_button(hwnd,IDCANCEL,L"Close");
    MoveWindow(close,S(508),S(716),S(100),S(40),TRUE);
    RECT owner{},outer{},client{};
    GetWindowRect(app.window,&owner);
    GetWindowRect(hwnd,&outer);
    GetClientRect(hwnd,&client);
    int w=S(width)+outer.right-outer.left-client.right,h=S(height)+outer.bottom-outer.top-client.bottom;
    SetWindowPos(hwnd,nullptr,(owner.left+owner.right-w)/2,(owner.top+owner.bottom-h)/2,w,h,SWP_NOZORDER);
    update(hwnd);
    launch(Action::Inspect);
    SendMessageW(hwnd,DM_SETDEFID,IDCANCEL,0);
    SetFocus(close);
}

INT_PTR CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto *panel=reinterpret_cast<Panel *>(GetWindowLongPtrW(hwnd,DWLP_USER));
    const auto &p=colors();
    if (msg==WM_INITDIALOG) {
        SetWindowLongPtrW(hwnd,DWLP_USER,lp);
        init(hwnd,*reinterpret_cast<Panel *>(lp));
        return FALSE;
    }
    if (!panel) return FALSE;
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
            bool inset=id>=Latitude && id<=OffsetLabel;
            COLORREF ink=(id==-2 || id==Version || id==Note || id==Counts || (inset && id>=LatLabel)) ? p.muted : p.text;
            if (id==Automatic) {
                auto result=app.service.automatic.delivery;
                ink=result==Delivery::Confirmed ? p.success : result==Delivery::Idle ? p.muted : p.warning;
            }
            if (id==NextSwitch) ink=p.accent;
            if (id==Running) ink=app.service.status==Status::Running ? p.success : p.warning;
            if (id==Summary) ink=app.service.info.solar==Solar::Ready && app.service.info.state==State::Confirmed ?
                                p.success : app.service.info.solar==Solar::Invalid ? p.error : p.secondary;
            SetBkColor((HDC)wp,inset ? p.inset : p.card);
            SetTextColor((HDC)wp,ink);
            return (INT_PTR)(inset ? panel->inset : app.card_brush);
        }
        case WM_ERASEBKGND: return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc=BeginPaint(hwnd,&ps);
            FillRect(dc,&ps.rcPaint,app.card_brush);
            {
                G::Graphics g(dc);
                g.SetSmoothingMode(G::SmoothingModeAntiAlias);
                round_rect(g,area(26,22,68,64),S(11),mix(p.card,p.success,.12f));
                icon(g,Icon::Bulb,S(35),S(31),S(24),p.success);
                icon(g,Icon::Sun,S(26),S(100),S(20),p.accent);
                icon(g,Icon::Moon,S(26),S(306),S(20),p.violet);
                icon(g,Icon::Clock,S(26),S(460),S(20),p.violet);
                round_rect(g,area(26,134,608,210),S(11),p.inset);
                G::Pen rule(gdip(p.border));
                for (int y : {82,287,440,594}) g.DrawLine(&rule,S(26),S(y),S(width-26),S(y));
                for (int x : {220,414}) g.DrawLine(&rule,S(x),S(149),S(x),S(195));
            }
            EndPaint(hwnd,&ps);
            return TRUE;
        }
        case WM_DESTROY:
            DeleteObject(panel->inset);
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
    struct alignas(DWORD) { DLGTEMPLATE header; WORD menu, window_class, title; } layout={};
    layout.header.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|WS_CLIPCHILDREN;
    app.stage_dialog=true;
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.header,app.window,panel::proc,(LPARAM)&state);
    app.stage_dialog=false;
    if (state.selection!=Action::Inspect) perform(state.selection);
}
