// SPDX-License-Identifier: MIT
#pragma once
#include "../service/shared.h"
#include <string>

namespace lighting {
enum class Action { Inspect, Install, Update, Start, Stop, Restart, Remove, Probe, Delayed };
enum class Status { Checking, Absent, Stopped, Running, Pending, Conflict, Unavailable };
struct Snapshot {
    Status status = Status::Checking;
    std::wstring version;
    bool auto_start = false, live = false;
    DWORD error = 0;
    Report info{};
    bool detailed = false;
    Details cache{};
    bool scheduling = false;
    Schedule automatic{};
    Monitoring monitoring{};
    bool monitored=false;
    void forget_details() {
        SecureZeroMemory(&cache,sizeof(cache));
        SecureZeroMemory(&automatic,sizeof(automatic));
        monitoring={};
        monitored=scheduling=detailed=false;
    }
};
inline constexpr wchar_t directory[] = L"C:\\Program Files\\K1MaxManager";
inline constexpr wchar_t binary[] = L"C:\\Program Files\\K1MaxManager\\K1MaxLighting.exe";
inline constexpr wchar_t quoted_binary[] = L"\"C:\\Program Files\\K1MaxManager\\K1MaxLighting.exe\"";
const wchar_t *label(Action action);
bool trusted_install_folder();
bool admin_command(const wchar_t *line, DWORD &result);
Snapshot inspect(Command command=Command::Status);
DWORD elevate(HWND parent, Action action);
} // namespace lighting
