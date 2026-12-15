// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "protocol.h"

namespace lighting {
// The worker runs GATT outside the lock. A save notification can arrive
// between its last read and publication, even with the device mutex held
// during all Bluetooth I/O. Never republish a pre-edit snapshot.
struct Session {
    Report report{};
    Details details{};
    uint64_t revision=0;

    void edited(Edit action,uint64_t now) {
        ++revision;
        details.edit=action;
        details.edited=now;
        details.value={};
        report.solar=Solar::Pending;
        report.state=State::Waiting;
        report.next=now;
        report.error=0;
        report.step=Step::None;
    }

    void publish_check(uint64_t version,Report next,const solar_record &value,uint64_t now) {
        if (version!=revision) return;
        if (next.state==State::Confirmed) {
            next.confirmed=now;
            details.value=next.solar==Solar::Ready ? value : solar_record{};
            if (next.solar!=Solar::Unsupported) {
                details.pulled=now;
                if (details.pulls!=UINT32_MAX) ++details.pulls;
            }
        } else {
            // A partial reply cannot replace any part of the last good sample.
            next.generation=report.generation;
            next.slot=report.slot;
            memcpy(next.radio,report.radio,sizeof(next.radio));
            next.solar=report.solar;
        }
        report=next;
    }
};
} // namespace lighting
