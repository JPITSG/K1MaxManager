// SPDX-License-Identifier: GPL-2.0-or-later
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

Card card() {
    Card c;
    const auto &s=app.service;
    c.title=L"Lighting";
    c.subtitle=L"Windows service";
    c.bundled=widen(K1_SERVICE_VERSION);
    c.installed=s.version.empty() ? L"—" : s.version;
    c.keys[0]=L"Startup";
    c.keys[1]=L"Bluetooth";
    c.keys[2]=L"Solar sync";
    c.values[0]=installed() ? (s.auto_start ? L"Automatic" : L"Manual / disabled") : L"—";
    c.values[1]=link();
    c.values[2]=sync_status();
    if (app.job==JOB_SERVICE) {
        c.pill=L"Working";
        c.tone=Tone::Info;
        c.hint=L"Waiting for Windows to finish the service operation.";
    } else if (s.status==Status::Absent) {
        c.pill=L"Not installed";
        c.hint=L"Use the keyboard’s solar settings to switch RGB automatically, even with Manager closed.";
    } else if (s.status==Status::Running) {
        c.pill=L"Running";
        c.tone=Tone::Success;
        c.hint=!s.live ? L"Windows reports the service is running. Waiting for the local status channel." :
               s.info.state==State::Confirmed && s.info.solar==Solar::Ready ? verified()+L"\nSee Manage for the RGB schedule." :
               s.info.state==State::Confirmed ? verified()+L"\nLast check at "+timestamp(s.info.confirmed)+L"." :
               s.info.state==State::Checking ? L"The service is checking the keyboard over Bluetooth." :
               s.info.next ? L"Next check at "+timestamp(s.info.next)+L". Select this PC’s BT slot and keep the keyboard nearby." :
               L"Open Manage to see connection details.";
    } else if (s.status==Status::Stopped) {
        c.pill=L"Stopped";
        c.tone=Tone::Warning;
        c.hint=L"Start the service to apply the solar schedule saved on your keyboard.";
    } else if (s.status==Status::Unavailable || s.status==Status::Conflict) {
        c.pill=L"Unavailable";
        c.tone=Tone::Error;
        c.hint=s.status==Status::Conflict ? L"Another service uses this name or the installation path has changed." :
                                            L"Windows service status unavailable. See Activity for the error code.";
    } else {
        c.pill=L"Checking";
        c.hint=L"Reading service information from Windows…";
    }
    if (installed() && primary()==Action::Update)
        c.hint=L"Update to enable automatic RGB using the solar settings saved on your keyboard.";
    return c;
}
} // namespace service_ui
