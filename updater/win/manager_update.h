// SPDX-License-Identifier: MIT
#pragma once
#include "manager_policy.h"
#include <windows.h>
#include <atomic>
#include <vector>

namespace manager {
struct Check {
    bool automatic=false;
    std::wstring ignored;
    std::atomic<bool> cancel{false};
    std::atomic<int> progress{-1};
    // Only read these fields after the thread exits.
    std::wstring error;
    k1_release available{};
    std::vector<uint8_t> package;
};
extern const k1_release current;
DWORD WINAPI check(void *context);
DWORD install(HWND owner, const std::vector<uint8_t> &package, bool reopen);
bool command(const wchar_t *line, DWORD &result);
bool finish(bool &reopen);
} // namespace manager
