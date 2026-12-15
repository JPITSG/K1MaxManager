// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>

namespace lighting {
inline constexpr wchar_t name[] = L"K1MaxLighting";
inline constexpr wchar_t display[] = L"K1 Max Lighting Service";
inline constexpr wchar_t channel[] = L"\\\\.\\pipe\\K1MaxManager.Lighting.v1";
enum class Command : uint32_t { Status = 1, Probe, Delayed };
enum class State : uint32_t { Waiting, Checking, Confirmed, Offline, Multiple, Identity, Denied,
                              Busy, NoReply, Unsupported, Transport, Retrying };
enum class Step : uint32_t { None, Enumerate, Info, Control, Read, Write, Reply };
struct Report {
    uint32_t format = 1;
    State state = State::Waiting;
    Step step = Step::None;
    uint32_t error = 0;
    uint64_t started = 0, attempted = 0, confirmed = 0, next = 0; // UTC FILETIME values
    uint32_t checks = 0;
    uint16_t generation = 0;
    char slot = 0;
    char radio[5] = {};
    uint32_t reserved = 0;
};
static_assert(sizeof(Report) == 64, "Lighting status ABI");
inline uint32_t retry_seconds(State state, unsigned failures) {
    if (state == State::Confirmed) return 0; // no periodic Bluetooth keepalive
    if (state == State::Busy) return 15;
    return failures <= 1 ? 15 : failures == 2 ? 60 : 300;
}
} // namespace lighting
