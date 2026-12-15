// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "solar_clock.h"
#include "probe.h"
#include "../core/rgb_wire.h"

namespace lighting {
// Track successful delivery separately from the calculated target. A normal
// status refresh must not renew the keyboard idle timeout or a manual change.
inline void retarget(Schedule &s,Plan plan,uint64_t now) {
    if (plan.target!=s.plan.target || (s.plan.next && now>=s.plan.next)) {
        s.delivery=plan.target==Target::None ? Delivery::Idle : Delivery::Pending;
        s.error=0;
    }
    s.plan=plan;
}

inline uint64_t earlier(uint64_t a,uint64_t b) {
    return !a || (b && b<a) ? b : a;
}

inline uint32_t wait_ms(uint64_t now,uint64_t due) {
    if (!due) return UINT32_MAX;
    if (due<=now) return 0;
    uint64_t ms=(due-now+9999)/10000;
    return ms>=UINT32_MAX ? UINT32_MAX-1 : (uint32_t)ms;
}

inline uint64_t midnight(uint64_t now) {
    constexpr uint64_t span=sun::day*sun::ticks;
    return (now/span+1)*span;
}

// The keyboard keeps the interval identity in volatile RAM. Only it can
// distinguish a cold start from a manual choice or an expired idle timer.
template<class Link> int reconcile(Link &link,const Plan &plan,uint32_t nonce) {
    Reader<Link> reader{link};
    auto write=[](void *ctx,const uint8_t *p,unsigned n) {
        auto &r=*static_cast<Reader<Link> *>(ctx);
        return !r.stopped && n==20 && p[0]==STAGE_PACKET && stage_index(p)==SOLAR_AUTO &&
               !memcmp(p+8,"K1S1",4) && p[12]<=1 && p[13]==SOLAR_INTERVAL && r.link.send(p);
    };
    k1_ble_io io{&reader,reader.read,write,reader.wait,nullptr,nullptr};
    uint8_t body[8]={uint8_t(plan.target==Target::On),SOLAR_INTERVAL};
    auto until=plan.next/sun::ticks;
    for (unsigned i=0;i<6;++i) body[i+2]=uint8_t(until>>(8*i));
    return k1_solar_request(&io,nonce,SOLAR_AUTO,body,nullptr);
}

// Run only after a fresh settings read on this same encrypted connection.
template<class Link,class Clock> void apply_schedule(Link &link,Report &report,const solar_record &record,
                                                     Schedule &s,uint32_t nonce,Clock clock) {
    uint64_t now=clock();
    retarget(s,report.solar==Solar::Ready ? sun::calculate(record,now) : Plan{},now);
    if (s.delivery==Delivery::Idle) return;
    if (report.generation>=10) {
        auto result=reconcile(link,s.plan,solar_nonce(nonce));
        s.error=report.error;
        report.error=0;
        if (result==SOLAR_APPLIED || result==SOLAR_HELD) {
            if (result==SOLAR_APPLIED && s.commands!=UINT32_MAX) ++s.commands;
            if (result==SOLAR_APPLIED || s.delivery!=Delivery::Confirmed) s.confirmed=clock();
            s.last=s.plan.target;
            s.delivery=Delivery::Confirmed;
        } else if (result==SOLAR_MANUAL) {
            s.delivery=Delivery::Manual;
        } else {
            s.delivery=result==SOLAR_REFUSED ? Delivery::Declined : Delivery::Unconfirmed;
        }
        return;
    }
    // Phase 4 compatibility for a keyboard awaiting its 0.1.0 upgrade.
    if (s.delivery==Delivery::Confirmed || s.delivery==Delivery::Manual) return;
    Reader<Link> reader{link};
    auto write=[](void *ctx,const uint8_t *packet,unsigned size) {
        auto &r=*static_cast<Reader<Link> *>(ctx);
        return !r.stopped && size==K1_RGB_SIZE && !memcmp(packet,"K1L",3) &&
               packet[3]<=1 && r.link.send_rgb(packet);
    };
    k1_ble_io io{&reader,reader.read,write,reader.wait,nullptr,nullptr};
    if (s.commands!=UINT32_MAX) ++s.commands;
    auto result=k1_rgb_exchange(&io,s.plan.target==Target::On,(const uint8_t *)&nonce);
    s.error=report.error;
    report.error=0; // A delivery failure does not invalidate the verified settings.
    if (result==K1_RGB_APPLIED) {
        s.delivery=Delivery::Confirmed;
        s.confirmed=clock();
        s.last=s.plan.target;
    } else {
        s.delivery=result==K1_RGB_DECLINED ? Delivery::Declined : Delivery::Unconfirmed;
    }
}
} // namespace lighting
