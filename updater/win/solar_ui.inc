// SPDX-License-Identifier: GPL-2.0-or-later
// A modal editor keeps the location in memory only for this interaction.
// The BLE worker returns status separately so coordinates never reach logs.
namespace solar_ui {
constexpr UINT finished=WM_APP+28;
constexpr int width=598, height=550, field=510, message=515, sync_label=516;
struct Editor {
    HWND window=nullptr;
    HBRUSH input=nullptr;
    solar_record saved{};
    bool known=false, invalid=false, waiting=false, filling=false, confirming=false;
    Tone tone=Tone::Quiet;
    Tone sync_tone=Tone::Quiet;
};

constexpr int morning=540, evening=541, off_time=542, on_time=543;

bool inputs(const Editor &e,solar_record &value) {
    std::string fields[3];
    for (int i=0;i<3;++i) {
        wchar_t text[96]{};
        GetDlgItemTextW(e.window,field+i,text,96);
        fields[i]=narrow_utf8(text);
    }
    return k1_solar_parse(fields[0].c_str(),fields[1].c_str(),fields[2].c_str(),&value);
}

void preview_times(const Editor &e) {
    solar_record value{};
    auto times=e.known && !e.invalid && inputs(e,value) ?
               service_ui::today(value,lighting::utc_now()) : service_ui::Daylight{};
    service_ui::panel::set(e.window,morning,L"Sunrise    "+times.sunrise);
    service_ui::panel::set(e.window,evening,L"Sunset    "+times.sunset);
    service_ui::panel::set(e.window,off_time,L"RGB off    "+times.off);
    service_ui::panel::set(e.window,on_time,L"RGB on    "+times.on);
}

void sync_status(Editor &e) {
    const auto &s=app.service;
    std::wstring text;
    e.sync_tone=Tone::Quiet;
    if (s.status==lighting::Status::Absent) text=L"Service not installed";
    else if (s.status==lighting::Status::Stopped) text=L"Service stopped";
    else if (!s.live) text=L"Awaiting service";
    else if (s.info.solar==lighting::Solar::Legacy) text=L"Service update available";
    else if (e.waiting || !s.detailed) text=L"Checking service…";
    else if (e.known && !e.invalid && lighting::matches_record(s.info,s.cache,e.saved,false)) {
        text=solar_empty(&e.saved) ? L"Service  ·  Not set" : L"Service  ·  Saved values synced";
        e.sync_tone=Tone::Success;
    } else if (e.known && !e.invalid && s.info.state==lighting::State::Confirmed) {
        text=L"Service  ·  Values differ";
        e.sync_tone=Tone::Warning;
    } else text=L"Service  ·  "+service_ui::sync_status();
    wchar_t current[80]={};
    GetDlgItemTextW(e.window,sync_label,current,80);
    if (text!=current) SetDlgItemTextW(e.window,sync_label,text.c_str());
}

void status(Editor &e,Tone tone,const std::wstring &note) {
    e.tone=tone;
    SetDlgItemTextW(e.window,message,note.c_str());
    InvalidateRect(e.window,nullptr,FALSE);
}

void controls(Editor &e) {
    bool editable=e.known && !e.waiting && !e.invalid && !e.confirming;
    SetDlgItemTextW(e.window,ID_SOLAR_CLEAR,e.confirming ? L"Cancel" : L"Clear");
    SetDlgItemTextW(e.window,ID_SOLAR_SAVE,e.confirming ? L"Confirm clear" : L"Save to keyboard");
    for (int i=0;i<3;++i) EnableWindow(GetDlgItem(e.window,field+i),editable);
    EnableWindow(GetDlgItem(e.window,ID_SOLAR_READ),!e.waiting && !e.confirming);
    EnableWindow(GetDlgItem(e.window,ID_SOLAR_SAVE),editable || (e.confirming && !e.waiting));
    EnableWindow(GetDlgItem(e.window,ID_SOLAR_CLEAR),!e.waiting && e.known && (e.invalid || !solar_empty(&e.saved)));
    EnableWindow(GetDlgItem(e.window,IDCANCEL),!e.waiting);
}

void complete(Editor &e,const BluetoothResult &result) {
    e.waiting=false;
    e.known=result.ble_ok;
    if (result.ble_ok) {
        e.saved=result.solar.value;
        e.invalid=result.solar.invalid;
        bool blank=solar_empty(&e.saved);
        e.filling=true;
        for (int i=0;i<3;++i) {
            int v=solar_value(&e.saved,i);
            std::wstring text=blank ? (i==2 ? L"0" : L"") : i==2 ? std::to_wstring(v) : service_ui::degrees(v);
            SetDlgItemTextW(e.window,field+i,text.c_str());
        }
        e.filling=false;
    }
    controls(e);
    sync_status(e);
    preview_times(e);
    status(e,!result.ble_ok || e.invalid ? Tone::Error : solar_empty(&e.saved) ? Tone::Info : Tone::Success,
           widen(result.message));
}

void submit(Editor &e,solar_action action) {
    if (e.waiting || busy() || (action!=SOLAR_FETCH && !e.known)) return;
    k1_solar_job job{action,e.saved,{},e.invalid};
    if (action==SOLAR_WRITE) {
        if (e.invalid) return;
        if (!inputs(e,job.value)) {
            status(e,Tone::Error,L"Use valid coordinates with up to two decimals and a whole number of seconds in the range shown.");
            return;
        }
    }
    if (action==SOLAR_ERASE && !e.confirming) return;
    e.confirming=false;
    if (app.preview) {
        BluetoothResult simulated;
        simulated.ble_ok=true;
        if (action==SOLAR_FETCH) job.value=e.saved;
        else if (app.service.detailed) {
            auto &s=app.service;
            s.cache.value=job.value;
            s.cache.edit=action==SOLAR_ERASE ? lighting::Edit::Clear : lighting::Edit::Save;
            s.cache.pulled=s.cache.edited=lighting::utc_now();
            ++s.cache.pulls;
            s.info.solar=action==SOLAR_ERASE ? lighting::Solar::Empty : lighting::Solar::Ready;
#ifdef K1_PREVIEW
            if (s.scheduling) service_ui::simulate_schedule(s);
#endif
        }
        simulated.solar=job;
        simulated.message=action==SOLAR_ERASE ? "Preview cleared." : action==SOLAR_WRITE ?
                          "Preview updated. No device accessed." : "Preview only. No device accessed.";
        complete(e,simulated);
        return;
    }
    app.action=BluetoothAction::Solar;
    app.last_ble={};
    e.waiting=true;
    sync_status(e);
    controls(e);
    status(e,Tone::Info,action==SOLAR_FETCH ? L"Reading the paired keyboard…" :
                        action==SOLAR_WRITE ? L"Saving and checking the keyboard…" : L"Clearing and checking the keyboard…");
    start_job(JOB_BLE,false,&job);
    if (!busy()) complete(e,{false,false,false,"Could not start the Bluetooth worker."});
}

void init(HWND hwnd,Editor &e) {
    app.solar_dialog=e.window=hwnd;
    e.input=CreateSolidBrush(colors().inset);
    theme_caption(hwnd);
    SetWindowTextW(hwnd,L"K1 Max Manager · Solar settings");
    auto label=[&](int id,int x,int y,int w,int h,HFONT font,const wchar_t *title) {
        HWND child=CreateWindowExW(0,L"STATIC",title,WS_CHILD|WS_VISIBLE|SS_LEFT|SS_NOPREFIX,
            S(x),S(y),S(w),S(h),hwnd,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
        SendMessageW(child,WM_SETFONT,(WPARAM)font,TRUE);
    };
    label(520,80,22,248,28,app.subtitle,L"Solar settings");
    label(521,80,51,254,25,app.small,L"Stored on the keyboard   ·   Bluetooth");
    label(sync_label,335,35,237,24,app.button,L"");
    auto sync=GetDlgItem(hwnd,sync_label);
    SetWindowLongPtrW(sync,GWL_STYLE,GetWindowLongPtrW(sync,GWL_STYLE)|SS_RIGHT);
    const wchar_t *labels[]={L"Latitude",L"Longitude",L"Offset (seconds)"};
    const wchar_t *limits[]={L"−90.00 to 90.00",L"−180.00 to 180.00",L"−32768 to 32767"};
    for (int i=0;i<3;++i) {
        int x=26+i*187;
        label(525+i,x,100,172,23,app.button,labels[i]);
        HWND entry=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,
            S(x+10),S(134),S(150),S(24),hwnd,(HMENU)(INT_PTR)(field+i),GetModuleHandleW(nullptr),nullptr);
        SendMessageW(entry,WM_SETFONT,(WPARAM)app.mid,TRUE);
        SendMessageW(entry,EM_SETLIMITTEXT,80,0);
        label(530+i,x,171,174,22,app.small,limits[i]);
    }
    label(539,26,207,546,21,app.small,L"Today   ·   Preview in this PC’s local time");
    label(morning,69,247,209,22,app.small,L"");
    label(evening,349,247,209,22,app.small,L"");
    label(off_time,69,270,209,26,app.mid,L"");
    label(on_time,349,270,209,26,app.mid,L"");
    label(537,26,328,546,47,app.body,L"Positive offsets turn RGB on later after sunset and off earlier before sunrise. Negative offsets do the reverse.");
    label(538,26,381,546,42,app.small,L"Use approximate coordinates. Other paired hosts can read them. Service 0.0.3 applies the schedule after saving. Clear to stop automatic switching.");
    label(message,55,432,516,46,app.body,L"");
    auto button=[&](int id,const wchar_t *text,int x,int w) {
        HWND b=make_button(hwnd,id,text);
        MoveWindow(b,S(x),S(489),S(w),S(40),TRUE);
        SendMessageW(b,WM_SETFONT,(WPARAM)app.button,TRUE);
    };
    button(ID_SOLAR_READ,L"Read",26,96);
    button(ID_SOLAR_CLEAR,L"Clear",130,96);
    button(IDCANCEL,L"Close",272,92);
    button(ID_SOLAR_SAVE,L"Save to keyboard",372,200);
    RECT owner{},outer{},client{};
    GetWindowRect(app.window,&owner);
    GetWindowRect(hwnd,&outer);
    GetClientRect(hwnd,&client);
    int w=S(width)+outer.right-outer.left-client.right,h=S(height)+outer.bottom-outer.top-client.bottom;
    SetWindowPos(hwnd,nullptr,(owner.left+owner.right-w)/2,(owner.top+owner.bottom-h)/2,w,h,SWP_NOZORDER);
    SendMessageW(hwnd,DM_SETDEFID,IDCANCEL,0);
    controls(e);
    if (app.preview && app.service.detailed) {
        e.saved=app.service.cache.value;
        e.invalid=app.service.info.solar==lighting::Solar::Invalid;
    }
    PostMessageW(hwnd,WM_COMMAND,ID_SOLAR_READ,0);
}

INT_PTR CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto *e=reinterpret_cast<Editor *>(GetWindowLongPtrW(hwnd,DWLP_USER));
    const auto &p=colors();
    if (msg==WM_INITDIALOG) {
        SetWindowLongPtrW(hwnd,DWLP_USER,lp);
        init(hwnd,*reinterpret_cast<Editor *>(lp));
        return TRUE;
    }
    if (!e) return FALSE;
    switch (msg) {
        case service_ui::updated:
            sync_status(*e);
            preview_times(*e);
            return TRUE;
        case finished:
            complete(*e,*reinterpret_cast<BluetoothResult *>(lp));
            return TRUE;
        case WM_COMMAND: {
            int id=LOWORD(wp);
            if (id>=field && id<field+3 && HIWORD(wp)==EN_CHANGE && !e->filling && e->known && !e->waiting) {
                preview_times(*e);
                status(*e,Tone::Quiet,L"Unsaved edits. Save to keyboard to keep these values.");
                return TRUE;
            }
            if (id>=ID_SOLAR_READ && id<=ID_SOLAR_CLEAR &&
                (HIWORD(wp)!=BN_CLICKED || !IsWindowEnabled(GetDlgItem(hwnd,id)))) return TRUE;
            if (id==ID_SOLAR_READ) submit(*e,SOLAR_FETCH);
            else if (id==ID_SOLAR_SAVE) submit(*e,e->confirming ? SOLAR_ERASE : SOLAR_WRITE);
            else if (id==ID_SOLAR_CLEAR && !e->waiting && e->known) {
                e->confirming=!e->confirming;
                controls(*e);
                status(*e,e->confirming ? Tone::Warning : Tone::Quiet,
                       e->confirming ? L"Remove the saved coordinates and offset? Your keymap, lighting effects and pairings will stay unchanged."
                                     : L"Clear cancelled. Saved settings are unchanged.");
            }
            else if (id==IDCANCEL && !e->waiting) EndDialog(hwnd,IDCANCEL);
            else return FALSE;
            return TRUE;
        }
        case WM_CLOSE:
            if (!e->waiting) EndDialog(hwnd,IDCANCEL);
            return TRUE;
        case WM_DRAWITEM:
            draw_button(reinterpret_cast<DRAWITEMSTRUCT *>(lp));
            return TRUE;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC: {
            int id=GetDlgCtrlID((HWND)lp);
            bool edit=id>=field && id<field+3;
            bool inset=edit || (id>=morning && id<=on_time);
            SetBkColor((HDC)wp,inset ? p.inset : p.card);
            SetTextColor((HDC)wp,id==message ? p.ink(e->tone) : id==sync_label ? p.ink(e->sync_tone) :
                         id==off_time || id==on_time ? p.text : (id==521 || id>=530) ? p.muted : p.text);
            return (INT_PTR)(inset ? e->input : app.card_brush);
        }
        case WM_ERASEBKGND: return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc=BeginPaint(hwnd,&ps);
            FillRect(dc,&ps.rcPaint,app.card_brush);
            {
                G::Graphics g(dc);
                g.SetSmoothingMode(G::SmoothingModeAntiAlias);
                round_rect(g,area(26,22,68,64),S(11),mix(p.card,p.accent,.12f));
                icon(g,Icon::Sun,S(35),S(31),S(24),p.accent);
                G::Pen rule(gdip(p.border));
                g.DrawLine(&rule,S(26),S(84),S(width-26),S(84));
                for (int i=0;i<3;++i) {
                    int x=26+i*187;
                    round_rect(g,area(x,124,x+172,165),S(8),p.inset,p.border);
                }
                round_rect(g,area(26,236,292,307),S(10),p.inset);
                round_rect(g,area(306,236,572,307),S(10),p.inset);
                icon(g,Icon::Sun,S(38),S(249),S(21),p.accent);
                icon(g,Icon::Moon,S(318),S(249),S(21),p.violet);
                icon(g,e->tone==Tone::Success ? Icon::Check : Icon::Info,S(26),S(432),S(18),p.ink(e->tone));
            }
            EndPaint(hwnd,&ps);
            return TRUE;
        }
        case WM_DESTROY:
            DeleteObject(e->input);
            app.solar_dialog=nullptr;
            if (!app.preview) app.service.forget_details();
            return TRUE;
    }
    return FALSE;
}

void show() {
    if (app.stage_dialog || !bluetooth_ready()) return;
    Editor editor;
    struct alignas(DWORD) { DLGTEMPLATE header; WORD menu, window_class, title; } layout={};
    layout.header.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|WS_CLIPCHILDREN;
    app.stage_dialog=true;
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.header,app.window,proc,(LPARAM)&editor);
    SecureZeroMemory(&editor.saved,sizeof(editor.saved));
    app.stage_dialog=false;
    refresh();
}
} // namespace solar_ui
