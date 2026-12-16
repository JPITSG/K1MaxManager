// SPDX-License-Identifier: MIT
// A modal editor keeps the location in memory only for this interaction.
// The BLE worker returns status separately so coordinates never reach logs.
namespace settings_ui {
constexpr UINT finished=WM_APP+28;
constexpr int width=600, field=510, message=515, sync_label=516;
constexpr int sync_right=546; // Left of the close button.
struct Editor {
    HWND window=nullptr;
    solar_record saved{};
    bool timers=false;
    int footer() const { return timers ? 308 : 392; }
    bool known=false, invalid=false, waiting=false, filling=false, confirming=false;
    Tone tone=Tone::Quiet;
    Tone sync_tone=Tone::Quiet;
    ui::Caption caption;
    bool active=true;
};

constexpr int morning=540, evening=541, off_time=542, on_time=543;

bool inputs(const Editor &e,solar_record &value) {
    std::string fields[3];
    for (int i=0;i<3;++i) {
        wchar_t text[96]{};
        GetDlgItemTextW(e.window,field+i,text,96);
        fields[i]=narrow_utf8(text);
    }
    if (e.timers) return k1_timeout_parse(fields[0].c_str(),fields[1].c_str(),fields[2].c_str(),&value);
    return k1_solar_parse(fields[0].c_str(),fields[1].c_str(),fields[2].c_str(),&value);
}

void preview_times(const Editor &e) {
    if (e.timers) return;
    solar_record value{};
    auto times=e.known && !e.invalid && inputs(e,value) ?
               service_ui::today(value,lighting::utc_now()) : service_ui::Daylight{};
    service_ui::panel::set(e.window,morning,L"Sunrise  "+times.sunrise);
    service_ui::panel::set(e.window,evening,L"Sunset  "+times.sunset);
    service_ui::panel::set(e.window,off_time,L"RGB off  "+times.off);
    service_ui::panel::set(e.window,on_time,L"RGB on  "+times.on);
}

void sync_status(Editor &e) {
    if (e.timers) return;
    const auto &s=app.service;
    std::wstring text;
    e.sync_tone=Tone::Quiet;
    if (s.status==lighting::Status::Absent) text=L"Service not installed";
    else if (s.status==lighting::Status::Stopped) text=L"Service stopped";
    else if (!s.live) text=L"Awaiting service";
    else if (s.info.solar==lighting::Solar::Legacy) text=L"Service update available";
    else if (e.waiting || !s.detailed) text=L"Checking service…";
    else if (e.known && !e.invalid && lighting::matches_record(s.info,s.cache,e.saved,false)) {
        text=solar_empty(&e.saved) ? L"Service: not set" : L"Synced with service";
        e.sync_tone=Tone::Success;
    } else if (e.known && !e.invalid && s.info.state==lighting::State::Confirmed) {
        text=L"Service values differ";
        e.sync_tone=Tone::Warning;
    } else text=L"Service: "+service_ui::sync_status();
    wchar_t current[80]={};
    GetDlgItemTextW(e.window,sync_label,current,80);
    if (text!=current) {
        // Fit the label to its text so the status icon can sit beside it.
        HDC dc=GetDC(e.window);
        const int w=text_width(dc,app.fonts.button,text);
        ReleaseDC(e.window,dc);
        HWND label=GetDlgItem(e.window,sync_label);
        SetWindowPos(label,nullptr,S(sync_right)-w,S(14),w,S(20),SWP_NOZORDER|SWP_NOACTIVATE);
        SetWindowTextW(label,text.c_str());
    }
    const RECT header={S(280),0,S(sync_right),S(frame::dialog_header)};
    InvalidateRect(e.window,&header,FALSE);
}

void status(Editor &e,Tone tone,const std::wstring &note) {
    e.tone=tone;
    SetDlgItemTextW(e.window,message,note.c_str());
    InvalidateRect(e.window,nullptr,FALSE);
}

void controls(Editor &e) {
    bool editable=e.known && !e.waiting && !e.invalid && !e.confirming;
    if (!e.timers) SetDlgItemTextW(e.window,ID_SOLAR_CLEAR,e.confirming ? L"Cancel" : L"Clear");
    SetDlgItemTextW(e.window,ID_SETTINGS_SAVE,e.confirming ? L"Confirm clear" : L"Save to keyboard");
    for (int i=0;i<3;++i) EnableWindow(GetDlgItem(e.window,field+i),editable);
    EnableWindow(GetDlgItem(e.window,ID_SETTINGS_READ),!e.waiting && !e.confirming);
    EnableWindow(GetDlgItem(e.window,ID_SETTINGS_SAVE),editable || (e.confirming && !e.waiting));
    if (e.timers) EnableWindow(GetDlgItem(e.window,ID_DEFAULTS),editable);
    else EnableWindow(GetDlgItem(e.window,ID_SOLAR_CLEAR),!e.waiting && e.known && (e.invalid || !solar_empty(&e.saved)));
    EnableWindow(GetDlgItem(e.window,IDCANCEL),!e.waiting);
}

void fill(Editor &e,const solar_record &value) {
    e.filling=true;
    if (e.timers) {
        int minutes=timeout_minutes(&value);
        SetDlgItemInt(e.window,field,minutes/60,FALSE);
        SetDlgItemInt(e.window,field+1,minutes%60,FALSE);
        SetDlgItemInt(e.window,field+2,timeout_seconds(&value),FALSE);
    } else {
        for (int i=0;i<3;++i) {
            int v=solar_value(&value,i);
            std::wstring text=solar_empty(&value) ? (i==2 ? L"0" : L"") : i==2 ? std::to_wstring(v) : service_ui::degrees(v);
            SetDlgItemTextW(e.window,field+i,text.c_str());
        }
    }
    e.filling=false;
}

void complete(Editor &e,const BluetoothResult &result) {
    e.waiting=false;
    e.known=result.ble_ok;
    if (result.ble_ok) {
        e.saved=result.settings.value;
        e.invalid=result.settings.invalid;
        fill(e,e.saved);
    }
    controls(e);
    sync_status(e);
    preview_times(e);
    status(e,!result.ble_ok || e.invalid ? Tone::Error : solar_empty(&e.saved) ? Tone::Info : Tone::Success,
           widen(result.message));
}

void submit(Editor &e,settings_action action) {
    bool reading=action==SOLAR_FETCH || action==TIMEOUT_FETCH;
    if (e.waiting || busy() || (!reading && !e.known)) return;
    k1_settings_job job{action,e.saved,{},e.invalid};
    if (action==SOLAR_WRITE || action==TIMEOUT_WRITE) {
        if (e.invalid) return;
        if (!inputs(e,job.value)) {
            status(e,Tone::Error,e.timers ? L"Use whole numbers. Set Bluetooth to 1 minute through 36 h 24 min and RGB to 1–3600 seconds." :
                   L"Use valid coordinates with up to two decimals and a whole number of seconds in the range shown.");
            return;
        }
    }
    if (action==SOLAR_ERASE && !e.confirming) return;
    e.confirming=false;
    if (app.preview) {
        BluetoothResult simulated;
        simulated.ble_ok=true;
        if (reading) job.value=e.saved;
        else if (!e.timers && app.service.detailed) {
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
        simulated.settings=job;
        simulated.message=action==SOLAR_ERASE ? "Preview cleared." : !reading ?
                          "Preview updated. No device accessed." : "Preview only. No device accessed.";
        complete(e,simulated);
        return;
    }
    app.action=e.timers ? BluetoothAction::Timeouts : BluetoothAction::Solar;
    app.last_ble={};
    e.waiting=true;
    sync_status(e);
    controls(e);
    status(e,Tone::Info,reading ? L"Reading the paired keyboard…" :
                        action!=SOLAR_ERASE ? L"Saving and checking the keyboard…" : L"Clearing and checking the keyboard…");
    start_job(JOB_BLE,false,&job);
    if (!busy()) complete(e,{false,false,false,"Could not start the Bluetooth worker."});
}

void init(HWND hwnd,Editor &e) {
    e.window=hwnd;
    if (e.timers) app.timeout_dialog=hwnd;
    else app.solar_dialog=hwnd;
    SetWindowTextW(hwnd,e.timers ? L"K1 Max Manager · Idle timeouts" : L"K1 Max Manager · Solar settings");
    auto label=[&](int id,int x,int y,int w,int h,HFONT font,const wchar_t *title,DWORD align=SS_LEFT) {
        HWND child=CreateWindowExW(0,L"STATIC",title,WS_CHILD|WS_VISIBLE|SS_NOPREFIX|align,
            S(x),S(y),S(w),S(h),hwnd,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
        SendMessageW(child,WM_SETFONT,(WPARAM)font,TRUE);
    };
    label(520,24,10,260,28,app.fonts.large,e.timers ? L"Idle timeouts" : L"Solar settings");
    label(521,24,40,300,18,app.fonts.small,L"Stored on the keyboard  ·  Bluetooth");
    if (e.timers) {
        label(522,50,82,320,22,app.fonts.name,L"Bluetooth connection");
        label(523,432,82,144,22,app.fonts.name,L"Wireless RGB");
    } else label(sync_label,sync_right-1,14,1,20,app.fonts.button,L"",SS_RIGHT);
    const wchar_t *labels[]={L"Latitude",L"Longitude",L"Offset (seconds)"};
    const wchar_t *limits[]={L"−90.00 to 90.00",L"−180.00 to 180.00",L"−32768 to 32767"};
    const wchar_t *units[]={L"Hours",L"Minutes",L"Seconds"};
    const wchar_t *ranges[]={L"0 to 36",L"0 to 59",L"1 to 3600"};
    const int dy=e.timers ? 34 : 0;
    for (int i=0;i<3;++i) {
        int x=24+i*191;
        label(525+i,x,80+dy,170,19,e.timers ? app.fonts.small : app.fonts.name,e.timers ? units[i] : labels[i]);
        HWND entry=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,
            S(x+11),S(112+dy),S(148),S(20),hwnd,(HMENU)(INT_PTR)(field+i),GetModuleHandleW(nullptr),nullptr);
        SendMessageW(entry,WM_SETFONT,(WPARAM)app.fonts.field,TRUE);
        SendMessageW(entry,EM_SETLIMITTEXT,80,0);
        label(530+i,x,146+dy,170,16,app.fonts.caption,e.timers ? ranges[i] : limits[i]);
    }
    if (e.timers) {
        label(537,24,210,355,50,app.fonts.small,L"Stay connected for 1 minute to 36 h 24 min of idle time. The host can disconnect earlier.");
        label(538,406,210,170,50,app.fonts.small,L"Turn off the backlight after the last keystroke while connected.");
    } else {
        label(539,24,174,552,18,app.fonts.small,L"Today, in this PC’s local time");
        label(morning,68,206,218,18,app.fonts.small,L"");
        label(evening,350,206,218,18,app.fonts.small,L"");
        label(off_time,68,226,218,22,app.fonts.value,L"");
        label(on_time,350,226,218,22,app.fonts.value,L"");
        label(537,24,270,552,34,app.fonts.small,L"Positive offsets turn RGB on later after sunset and off earlier before sunrise. Negative offsets do the reverse.");
        label(538,24,308,552,34,app.fonts.small,L"Use approximate coordinates. Other paired hosts can read them. The service applies the schedule after saving. Clear to stop automatic switching.");
    }
    const int footer=e.footer();
    label(message,48,footer-40,528,32,app.fonts.small,L"");
    auto button=[&](int id,const wchar_t *text,int x,int w) {
        HWND b=make_button(hwnd,id,text);
        MoveWindow(b,S(x),S(footer+14),S(w),S(32),TRUE);
    };
    button(ID_SETTINGS_READ,L"Read",20,92);
    if (e.timers) button(ID_DEFAULTS,L"Defaults",120,110);
    else button(ID_SOLAR_CLEAR,L"Clear",120,92);
    button(IDCANCEL,L"Close",width-20-168-8-92,92);
    button(ID_SETTINGS_SAVE,L"Save to keyboard",width-20-168,168);
    frame::place_dialog(hwnd,S(width),S(footer+60),app.window);
    SendMessageW(hwnd,DM_SETDEFID,IDCANCEL,0);
    controls(e);
    if (e.timers) e.saved=timeout_record(BT_MINUTES_DEFAULT,RGB_SECONDS_DEFAULT);
    else if (app.preview && app.service.detailed) {
        e.saved=app.service.cache.value;
        e.invalid=app.service.info.solar==lighting::Solar::Invalid;
    }
    PostMessageW(hwnd,WM_COMMAND,ID_SETTINGS_READ,0);
}

void paint(HWND hwnd,const Editor &e) {
    const auto &p=colors();
    PAINTSTRUCT ps;
    HDC dc=BeginPaint(hwnd,&ps);
    FillRect(dc,&ps.rcPaint,app.bg_brush);
    wchar_t sync[80]={};
    if (!e.timers) GetDlgItemTextW(hwnd,sync_label,sync,80);
    const int sync_x=S(sync_right)-text_width(dc,app.fonts.button,sync)-S(21);
    {
        Canvas canvas(dc);
        auto &g=canvas.g;
        frame::paint_dialog(g,hwnd,e.caption,e.active,S(e.footer()));
        for (int i=0;i<3;++i) {
            int x=24+i*191;
            int y=e.timers ? 138 : 104;
            box(g,area(x,y,x+170,y+36),(float)S(6),p.bg,p.line2,(float)hairline());
        }
        if (e.timers) {
            icon(g,Icon::Bluetooth,(float)S(24),(float)S(82),(float)S(18),p.text);
            icon(g,Icon::Lightbulb,(float)S(406),(float)S(82),(float)S(18),p.text);
        } else {
            box(g,area(24,196,294,258),(float)S(8),p.bg,p.line,(float)hairline());
            box(g,area(306,196,576,258),(float)S(8),p.bg,p.line,(float)hairline());
            icon(g,Icon::Sun,(float)S(38),(float)S(217),(float)S(18),p.text);
            icon(g,Icon::Moon,(float)S(320),(float)S(217),(float)S(18),p.text);
            if (sync[0])
                icon(g,e.sync_tone==Tone::Success ? Icon::CircleCheck : e.sync_tone==Tone::Warning ? Icon::TriangleAlert : Icon::Info,
                     (float)sync_x,(float)S(16),(float)S(15),p.ink(e.sync_tone));
        }
        const Icon mark=e.tone==Tone::Success ? Icon::CircleCheck : e.tone==Tone::Warning || e.tone==Tone::Error ?
                        Icon::TriangleAlert : Icon::Info;
        icon(g,mark,(float)S(24),(float)S(e.footer()-39),(float)S(15),p.ink(e.tone));
    }
    EndPaint(hwnd,&ps);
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
    INT_PTR result=0;
    if (frame::dialog_message(hwnd,e->caption,e->active,msg,wp,lp,result)) return result;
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
            if (id>=ID_SETTINGS_READ && id<=ID_DEFAULTS &&
                (HIWORD(wp)!=BN_CLICKED || !IsWindowEnabled(GetDlgItem(hwnd,id)))) return TRUE;
            if (id==ID_SETTINGS_READ) submit(*e,e->timers ? TIMEOUT_FETCH : SOLAR_FETCH);
            else if (id==ID_SETTINGS_SAVE) submit(*e,e->timers ? TIMEOUT_WRITE : e->confirming ? SOLAR_ERASE : SOLAR_WRITE);
            else if (id==ID_DEFAULTS && e->timers && !e->waiting && e->known) {
                fill(*e,timeout_record(BT_MINUTES_DEFAULT,RGB_SECONDS_DEFAULT));
                status(*e,Tone::Quiet,L"Defaults selected. Save to keyboard to apply them.");
            }
            else if (id==ID_SOLAR_CLEAR && !e->timers && !e->waiting && e->known) {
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
            COLORREF ink=p.text;
            if (id==message) ink=e->tone==Tone::Quiet ? p.secondary : p.ink(e->tone);
            else if (id==sync_label) ink=e->sync_tone==Tone::Quiet ? p.muted : p.ink(e->sync_tone);
            else if (id==521 || (id>=530 && id<=532) || id==539) ink=p.muted;
            else if (id==537 || id==538 || id==morning || id==evening) ink=p.secondary;
            SetBkColor((HDC)wp,p.bg);
            SetTextColor((HDC)wp,ink);
            return (INT_PTR)app.bg_brush;
        }
        case WM_ERASEBKGND: return TRUE;
        case WM_PAINT:
            paint(hwnd,*e);
            return TRUE;
        case WM_DESTROY:
            if (e->timers) app.timeout_dialog=nullptr;
            else {
                app.solar_dialog=nullptr;
                if (!app.preview) app.service.forget_details();
            }
            return TRUE;
    }
    return FALSE;
}

void show(bool timers) {
    if (app.stage_dialog || !bluetooth_ready()) return;
    Editor editor;
    editor.timers=timers;
    app.stage_dialog=true;
    dialogs::run(proc,(LPARAM)&editor);
    SecureZeroMemory(&editor.saved,sizeof(editor.saved));
    app.stage_dialog=false;
    refresh();
}
} // namespace settings_ui
