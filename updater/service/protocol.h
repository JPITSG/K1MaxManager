// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include "../../firmware/k1max_ansi_rgb/app/solar.h"

namespace lighting {
inline constexpr wchar_t name[] = L"K1MaxLighting";
inline constexpr wchar_t display[] = L"K1 Max Lighting Service";
inline constexpr wchar_t channel[] = L"\\\\.\\pipe\\K1MaxManager.Lighting.v1";
enum class Command : uint32_t { Status = 1, Probe, Delayed, Details, Saved, Cleared, Schedule, Monitor };
enum class Solar : uint32_t { Legacy, Pending, Ready, Empty, Invalid, Unsupported };
enum class Edit : uint32_t { None, Save, Clear };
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
    Solar solar = Solar::Pending; // 0.0.1 set this reserved word to zero.
};
static_assert(sizeof(Report) == 64, "Lighting status ABI");

// Only an explicit Details request receives this second pipe message.
// Status, edit notifications and diagnostic logs contain no coordinates.
struct Details {
    uint64_t pulled = 0, edited = 0; // UTC FILETIME values for this service session
    uint32_t pulls = 0;
    Edit edit = Edit::None;
    solar_record value{};
};
static_assert(sizeof(Details) == 32, "Lighting details ABI");

enum class Target : uint32_t { None, Off, On };
enum class Delivery : uint32_t { Idle, Pending, Confirmed, Declined, Unconfirmed, Manual };
enum class Watch : uint32_t { Waiting, Unavailable, Online, Offline };
struct Monitoring {
    Watch watch=Watch::Waiting;
    uint32_t reconnects=0;
};
static_assert(sizeof(Monitoring)==8,"Connection status ABI");
struct Plan {
    uint64_t next=0; // next actual change, UTC FILETIME, zero for a constant target
    Target target=Target::None;
    uint32_t reserved=0;
};
// Only Schedule requests receive this third message. Keep the original
// Status and Details exchanges compatible with the older Manager.
struct Schedule {
    Plan plan{};
    uint64_t confirmed=0;
    Target last=Target::None;
    Delivery delivery=Delivery::Idle;
    uint32_t error=0, commands=0;
};
static_assert(sizeof(Schedule)==40,"Lighting schedule ABI");

inline bool valid_schedule(const Report &r,const Schedule &s) {
    if (s.plan.target>Target::On || s.last>Target::On || s.delivery>Delivery::Manual ||
        bool(s.confirmed)!=(s.last!=Target::None)) return false;
    if (r.solar!=Solar::Ready) return s.plan.target==Target::None && !s.plan.next && s.delivery==Delivery::Idle;
    return s.plan.target!=Target::None && s.delivery!=Delivery::Idle &&
           (s.delivery!=Delivery::Confirmed || s.last==s.plan.target);
}

inline bool valid_details(const Report &r,const Details &d) {
    if (r.solar==Solar::Legacy || r.solar>Solar::Unsupported || d.edit>Edit::Clear ||
        bool(d.edited)!=(d.edit!=Edit::None) || bool(d.pulled)!=bool(d.pulls)) return false;
    if (r.solar==Solar::Ready) return d.pulled && solar_valid(&d.value);
    if ((r.solar==Solar::Empty || r.solar==Solar::Invalid) && !d.pulled) return false;
    return solar_empty(&d.value);
}
inline bool matches_record(const Report &r,const Details &d,const solar_record &value,bool invalid) {
    if (r.state!=State::Confirmed) return false;
    if (invalid) return r.solar==Solar::Invalid;
    if (solar_empty(&value)) return r.solar==Solar::Empty;
    return r.solar==Solar::Ready && !memcmp(&d.value,&value,sizeof(value));
}
inline uint32_t retry_seconds(State state, unsigned failures) {
    if (state == State::Confirmed) return 0; // no periodic Bluetooth keepalive
    if (state == State::Busy) return 15;
    return failures <= 1 ? 15 : failures == 2 ? 60 : 300;
}
} // namespace lighting
