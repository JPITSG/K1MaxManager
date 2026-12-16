// SPDX-License-Identifier: MIT
namespace service_ui {
using lighting::Action;
using lighting::Status;
using lighting::State;
using lighting::Solar;

std::wstring degrees(int value) {
    unsigned v=(unsigned)(value<0 ? -value : value);
    return std::wstring(value<0 ? L"-" : L"")+format(L"%u.%02u",v/100,v%100);
}

std::wstring timestamp(uint64_t value,bool date=false) {
    if (!value) return L"—";
    FILETIME ft{(DWORD)value,(DWORD)(value>>32)};
    SYSTEMTIME utc{}, local{};
    if (!FileTimeToSystemTime(&ft,&utc) || !SystemTimeToTzSpecificLocalTime(nullptr,&utc,&local)) return L"—";
    auto clock=format(L"%02u:%02u:%02u",local.wHour,local.wMinute,local.wSecond);
    return date ? format(L"%04u-%02u-%02u   ",local.wYear,local.wMonth,local.wDay)+clock : clock;
}

std::wstring link() {
    const auto &s=app.service;
    if (s.status!=Status::Running) return L"—";
    if (!s.live) return L"Awaiting status";
    switch (s.info.state) {
        case State::Waiting: return L"Scheduled";
        case State::Checking: return L"Checking…";
        case State::Confirmed: return L"Verified";
        case State::Offline: return L"Waiting for device";
        case State::Multiple: return L"Multiple devices";
        case State::Identity: return L"Identity mismatch";
        case State::Denied: return L"Access denied";
        case State::Busy: return L"Device busy";
        case State::NoReply: return L"No fresh reply";
        case State::Unsupported: return L"Profile unavailable";
        case State::Transport: return L"Connection failed";
        default: return L"Retry pending";
    }
}

std::wstring verified() {
    const auto &r=app.service.info;
    if (!app.service.live || !r.confirmed) return L"No successful check yet";
    return format(L"Keyboard %u.%u.%u · Slot %lc · Radio ",r.generation/100,r.generation/10%10,
                  r.generation%10,(wint_t)r.slot)+widen(std::string(r.radio,5));
}

std::wstring sync_status() {
    const auto &s=app.service;
    if (!s.live) return L"—";
    switch (s.info.solar) {
        case Solar::Legacy: return L"Update service";
        case Solar::Ready: return s.info.state==State::Confirmed ? L"Synced" : L"Cached";
        case Solar::Empty: return L"Not set";
        case Solar::Invalid: return L"Invalid record";
        case Solar::Unsupported: return L"Update keyboard";
        default: return s.info.state==State::Checking ? L"Syncing…" : L"Waiting";
    }
}

bool installed() {
    return app.service.status==Status::Running || app.service.status==Status::Stopped;
}
Action primary() {
    if (!installed()) return Action::Install;
    if (app.service.version.empty() ||
        compare_versions(narrow_utf8(app.service.version),K1_SERVICE_VERSION)<0) return Action::Update;
    return app.service.status==Status::Stopped ? Action::Start : Action::Probe;
}

Row row() {
    Row r;
    const auto &s=app.service;
    r.symbol=Icon::Lightbulb;
    r.name=L"Lighting service";
    r.subtitle=!installed() ? L"Windows service" : s.auto_start ? L"Windows · starts automatically" : L"Windows · manual start";
    r.installed=s.version.empty() ? L"—" : s.version;
    r.bundled=widen(K1_SERVICE_VERSION);
    if (installed()) {
        const auto check=link(), sync=sync_status();
        r.detail[0]=check==L"Verified" ? L"Bluetooth verified" : L"Bluetooth: "+check;
        r.detail[1]=sync==L"Synced" ? L"Solar schedule synced" : L"Solar sync: "+sync;
    } else {
        r.detail[0]=L"Switches RGB at sunrise and sunset";
        r.detail[1]=L"Works with Manager closed";
    }
    auto state=[&](const wchar_t *name,Tone tone) {
        r.state=name;
        r.tone=tone;
    };
    auto note=[&](const std::wstring &copy,Tone tone) {
        r.note=copy;
        r.note_tone=tone;
    };
    if (app.job==JOB_SERVICE) {
        state(L"Working",Tone::Info);
        note(L"Waiting for Windows to finish the service operation.",Tone::Info);
    } else if (s.status==Status::Absent) {
        state(L"Not installed",Tone::Quiet);
    } else if (s.status==Status::Running) {
        state(L"Running",Tone::Success);
        if (!s.live) note(L"Windows reports the service is running. Waiting for the local status channel.",Tone::Info);
        else if (s.info.state!=State::Confirmed && s.info.state!=State::Checking)
            note(s.info.next ? L"Next check at "+timestamp(s.info.next)+L". Select this PC’s BT slot and keep the keyboard nearby."
                             : std::wstring(L"Open Manage to see connection details."),Tone::Warning);
    } else if (s.status==Status::Stopped) {
        state(L"Stopped",Tone::Warning);
        note(L"Start the service to apply the solar schedule saved on your keyboard.",Tone::Warning);
    } else if (s.status==Status::Unavailable || s.status==Status::Conflict) {
        state(L"Unavailable",Tone::Error);
        note(s.status==Status::Conflict ? L"Another service uses this name or the installation path has changed."
                                        : L"Windows service status unavailable. See Activity for the error code.",Tone::Error);
    } else {
        state(L"Checking",Tone::Quiet);
    }
    if (installed() && primary()==Action::Update) {
        r.outdated=true;
        state(L"Update available",Tone::Warning);
        note(L"Update the service for automatic reconnect checks and manual RGB overrides.",Tone::Warning);
    }
    return r;
}
} // namespace service_ui
