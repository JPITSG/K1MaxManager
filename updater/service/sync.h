// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "automation.h"

namespace lighting {
// The worker runs GATT outside the lock. A save notification can arrive
// between its last read and publication, even with the device mutex held
// during all Bluetooth I/O. Never republish a pre-edit snapshot.
struct Session {
    Report report{};
    Details details{};
    Schedule automatic{};
    Monitoring monitoring{};
    uint64_t revision=0;
    unsigned failures=0;

    bool connection(Watch next) {
        auto prior=monitoring.watch;
        monitoring.watch=next;
        if (next==Watch::Offline && prior==Watch::Online && report.state==State::Confirmed)
            report.state=State::Offline;
        if (next!=Watch::Online || prior!=Watch::Offline) return false;
        if (monitoring.reconnects!=UINT32_MAX) ++monitoring.reconnects;
        failures=0;
        return true;
    }

    void requested(uint64_t due) {
        // A delayed check must not postpone a retry, an edit or a switch.
        report.next=earlier(earlier(report.next,automatic.plan.next),due);
        report.state=State::Waiting;
    }

    void edited(Edit action,uint64_t now) {
        ++revision;
        details.edit=action;
        details.edited=now;
        details.value={};
        retarget(automatic,{},now);
        failures=0;
        report.solar=Solar::Pending;
        report.state=State::Waiting;
        report.next=now;
        report.error=0;
        report.step=Step::None;
    }

    void publish_check(uint64_t version,Report next,const solar_record &value,uint64_t now,
                       const Schedule &result) {
        if (version!=revision) return;
        if (next.state==State::Confirmed) {
            next.confirmed=now;
            automatic=result;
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
            if (next.solar==Solar::Ready) retarget(automatic,sun::calculate(details.value,now),now);
        }
        bool retry=next.state!=State::Confirmed || automatic.delivery==Delivery::Unconfirmed;
        if (!retry) failures=0;
        // Waiting for Manager's device lease is not a failed radio exchange.
        else if (next.state!=State::Busy && failures<3) ++failures;
        auto reason=next.state==State::Confirmed && retry ? State::Retrying : next.state;
        unsigned delay=retry_seconds(reason,failures);
        // A scheduled switch may be sooner than the next transport retry.
        // If a switch elapsed during a successful exchange, recheck now.
        next.next=earlier(automatic.plan.next,delay ? now+delay*sun::ticks : 0);
        report=next;
    }

    // Recalculate from RAM only. Revalidate over Bluetooth before acting.
    void recheck_clock(uint64_t now) {
        if (report.solar!=Solar::Ready) return;
        auto before=automatic.plan;
        retarget(automatic,sun::calculate(details.value,now),now);
        if (before.target!=automatic.plan.target || (before.next && before.next<=now))
            report.next=now;
        else if (report.next==before.next) report.next=automatic.plan.next;
        else report.next=earlier(report.next,automatic.plan.next);
    }
};
} // namespace lighting
