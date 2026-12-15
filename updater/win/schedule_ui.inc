// SPDX-License-Identifier: GPL-2.0-or-later
// Convert each UTC instant separately. The offset can cross a day boundary
// or a daylight-saving change. Never derive the time zone from longitude.
namespace service_ui {
using lighting::Target;
using lighting::Delivery;
struct Daylight {
    std::wstring sunrise=L"—",sunset=L"—",off=L"—",on=L"—";
};

Daylight today(const solar_record &record,uint64_t now) {
    namespace sun=lighting::sun;
    Daylight view;
    if (!solar_valid(&record)) return view;
    auto date=timestamp(now,true).substr(0,10);
    int offset=solar_value(&record,2);
    int64_t start=(int64_t(now/sun::ticks)/sun::day-2)*sun::day;
    int64_t previous=0;
    bool previous_today=false;
    sun::Sky sky(record);
    sky.crossings(start,start+5*sun::day,[&](int64_t time,bool rise) {
        auto raw=timestamp(time*sun::ticks,true);
        bool in_day=raw.substr(0,10)==date;
        if (in_day) {
            uint64_t event=(time+(rise ? -offset : offset))*sun::ticks;
            auto shifted=timestamp(event,true).substr(0,10);
            (rise ? view.sunrise : view.sunset)=timestamp(time*sun::ticks);
            (rise ? view.off : view.on)=timestamp(event)+(shifted<date ? L"  (−1d)" : shifted>date ? L"  (+1d)" : L"");
        }
        // Both candidate switches disappear if this interval was trimmed away.
        if (previous && rise==(offset>=0) && time-previous<=2*std::abs(offset)) {
            if (in_day) (rise ? view.off : view.on)=L"Skipped";
            if (previous_today) (rise ? view.on : view.off)=L"Skipped";
        }
        previous=time;
        previous_today=in_day;
        return false;
    });
    return view;
}

std::wstring next_switch(const lighting::Plan &plan) {
    if (plan.target==Target::None) return L"—";
    bool on=plan.target==Target::On;
    if (!plan.next) return on ? L"Always on" : L"Always off";
    return (on ? L"Off   " : L"On   ")+timestamp(plan.next,true);
}

std::wstring automatic_status(const lighting::Snapshot &s) {
    if (!s.live) return L"Inactive";
    if (s.version==L"0.0.2" || s.info.solar==Solar::Legacy) return L"Update service";
    if (!s.scheduling) return L"Reading…";
    const auto &a=s.automatic;
    if (a.plan.target==Target::None) return L"Inactive";
    std::wstring target=a.plan.target==Target::On ? L"On" : L"Off";
    switch (a.delivery) {
        case Delivery::Manual: return a.plan.target==Target::On ? L"Off   ·   Manual" : L"On   ·   Manual";
        case Delivery::Confirmed: return target+L"   ·   Confirmed";
        case Delivery::Declined: return target+L"   ·   Declined";
        case Delivery::Unconfirmed: return target+L"   ·   Retry pending";
        default: return target+L"   ·   Pending";
    }
}
#ifdef K1_PREVIEW
void simulate_schedule(lighting::Snapshot &s) {
    s.automatic={};
    if (s.info.solar!=Solar::Ready) return;
    auto &a=s.automatic;
    a.plan=lighting::sun::calculate(s.cache.value,lighting::utc_now());
    a.confirmed=s.cache.pulled;
    a.last=a.plan.target;
    a.delivery=Delivery::Confirmed;
    a.commands=1;
    s.info.next=a.plan.next;
}
#endif
} // namespace service_ui
