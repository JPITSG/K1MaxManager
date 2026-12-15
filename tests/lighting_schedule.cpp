// SPDX-License-Identifier: GPL-2.0-or-later
// No Windows services, clock changes, radios or physical keyboards.
#include "sync.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

using namespace lighting;
constexpr uint64_t sec=sun::ticks, day=sun::day*sec;
constexpr uint64_t utc(int64_t unix_time) { return (unix_time+11644473600LL)*sec; }
constexpr uint64_t june=utc(1782000000),december=utc(1797811200); // 2026 solstices

static solar_record settings(int lat,int lon,int offset=0) {
    solar_record r{};
    int i=0;
    for (int field : {lat,lon,offset}) {
        r.bytes[i++]=(uint8_t)field;
        r.bytes[i++]=(uint16_t)field>>8;
    }
    r.bytes[6]=SOLAR_FORMAT;
    r.bytes[7]=solar_crc(r.bytes);
    return r;
}

static void check_sun() {
    // Reference instants from PyEphem 4.2.1, Sun center at -50 arcminutes,
    // atmospheric refraction disabled. Allow one minute for model differences.
    struct Example { int lat,lon; uint64_t start; Target target; int first,second; };
    for (auto e : {
        Example{0,0,utc(1709164800),Target::On,6*3600+9*60+5,18*3600+15*60+42}, // leap day
        Example{5148,0,june,Target::On,3*3600+42*60+44,20*3600+20*60+53},
        Example{5148,0,december,Target::On,8*3600+3*60+6,15*3600+53*60+1},
        Example{4071,-7401,june,Target::Off,30*60+32,9*3600+25*60+3},
        Example{-3387,15121,december,Target::Off,9*3600+5*60+24,18*3600+41*60+7}}) {
        auto record=settings(e.lat,e.lon);
        auto a=sun::calculate(record,e.start),b=sun::calculate(record,a.next);
        assert(a.target==e.target && b.target!=a.target);
        assert(std::abs(int((a.next-e.start)/sec)-e.first)<60);
        assert(std::abs(int((b.next-e.start)/sec)-e.second)<60);
        for (int offset : {-3600,-1,0,1,3600}) {
            auto shifted=settings(e.lat,e.lon,offset);
            int64_t delta=a.target==Target::On ? -offset : offset;
            auto first=a.next+delta*sec,second=b.next-delta*sec;
            auto before=sun::calculate(shifted,first-1);
            auto at=sun::calculate(shifted,first);
            assert(before.target==a.target && before.next==first);
            assert(at.target==b.target && at.next==second);
        }
    }
    auto east=sun::calculate(settings(0,18000,3600),december);
    auto west=sun::calculate(settings(0,-18000,3600),december);
    assert(east.target==west.target && east.next==west.next);
    auto short_night=sun::calculate(settings(0,0,32767),june);
    auto short_day=sun::calculate(settings(0,0,-32768),december);
    assert(short_night.target==Target::Off && !short_night.next);
    assert(short_day.target==Target::On && !short_day.next);
    for (int lat : {-9000,-6965,6965,9000}) {
        auto record=settings(lat,0,3600);
        auto a=sun::calculate(record,june),b=sun::calculate(record,december);
        assert(a.target==(lat>0 ? Target::Off : Target::On) && a.target!=b.target);
        assert(a.next>june+day && b.next>december+day);
        assert(sun::calculate(record,a.next).target!=a.target);
        assert(sun::calculate(record,b.next).target!=b.target);
    }
    assert(sun::calculate({},june).target==Target::None);
    assert(midnight(june+sec)==june+day);
    assert(wait_ms(june,0)==UINT32_MAX && wait_ms(june,june-1)==0 && wait_ms(june,june+1)==1);
    assert(wait_ms(june,june+day)==86400000);
}

struct Link {
    bool send(const uint8_t *) { assert(false); return false; }
    int writes=0;
    uint8_t reply[8]{};
    char status='A';
    bool cancel=false;
    int read(uint8_t *v) { memcpy(v,reply,8);return 8; }
    bool wait(unsigned) { return !cancel; }
    bool send_rgb(const uint8_t *data) {
        assert(!memcmp(data,"K1L",3) && data[3]<=1);
        ++writes;
        memcpy(reply,data,8);
        if (status=='?') reply[4]^=1;
        reply[2]=status=='?' ? 'A' : status;
        return true;
    }
};

static void check_delivery() {
    Link link;
    Session s;
    auto record=settings(0,0,3600);
    auto run=[&](uint64_t time) {
        auto result=s.automatic;
        auto r=s.report;
        r.solar=Solar::Ready;
        r.state=State::Confirmed;
        apply_schedule(link,r,record,result,123,[&]{return time;});
        s.publish_check(s.revision,r,record,time,result);
        assert(valid_schedule(s.report,s.automatic));
    };
    run(june);
    auto sunrise=s.report.next;
    assert(link.writes==1 && link.reply[3]==1 && s.automatic.confirmed==june);
    run(june+sec);
    run(sunrise-1);
    assert(link.writes==1); // No repeated On, even on a manual check.
    run(sunrise);
    auto sunset=s.report.next;
    assert(link.writes==2 && !link.reply[3] && s.automatic.last==Target::Off);
    auto failed=s.report;
    failed.state=State::Busy;
    s.publish_check(s.revision,failed,{},sunset-2*sec,s.automatic);
    assert(s.report.next==sunset);
    s.publish_check(s.revision,failed,{},sunset,s.automatic);
    assert(s.report.next==sunset+15*sec && s.automatic.delivery==Delivery::Pending);
    link.status='?';
    run(sunset+15*sec);
    assert(s.automatic.delivery==Delivery::Unconfirmed && s.automatic.confirmed==sunrise);
    assert(s.report.next==sunset+30*sec);
    link.status='P';
    run(sunset+30*sec);
    assert(s.report.next==sunset+90*sec && s.automatic.delivery==Delivery::Unconfirmed);
    link.status='N';
    run(sunset+90*sec);
    assert(s.automatic.delivery==Delivery::Declined && s.automatic.last==Target::Off);
    assert(s.report.next==s.automatic.plan.next);
    link.status='A';
    run(sunset+100*sec);
    assert(s.automatic.last==Target::On && s.automatic.confirmed==sunset+100*sec);
    int sent=link.writes;
    s.recheck_clock(june+day);
    assert(s.automatic.delivery==Delivery::Confirmed && link.writes==sent);
    s.recheck_clock(sunrise+sec);
    assert(s.automatic.delivery==Delivery::Pending && s.report.next==sunrise+sec);
    s.edited(Edit::Clear,sunrise+2*sec);
    assert(s.automatic.delivery==Delivery::Idle && !s.automatic.plan.next);
    for (auto state : {Solar::Unsupported,Solar::Empty,Solar::Invalid,Solar::Pending}) {
        s.report.solar=state;
        apply_schedule(link,s.report,record,s.automatic,12,[]{return june;});
        assert(link.writes==sent && s.automatic.plan.target==Target::None);
    }
    record.bytes[7]^=1;
    assert(sun::calculate(record,june).target==Target::None);
}
static void check_wakes() {
    Session s;
    s.report.state=State::Confirmed;
    assert(!s.connection(Watch::Online)); // initial enumeration
    assert(!s.connection(Watch::Online));
    assert(!s.connection(Watch::Offline) && s.report.state==State::Offline);
    assert(!s.connection(Watch::Offline));
    assert(s.connection(Watch::Online) && s.monitoring.reconnects==1);
    assert(!s.connection(Watch::Online) && s.monitoring.reconnects==1);
    s.requested(june+15*sec);
    s.requested(june+2*sec);
    s.requested(june+5*sec);
    assert(s.report.next==june+2*sec);
    s.details.value=settings(0,0);
    s.report.solar=Solar::Ready;
    s.automatic.plan=sun::calculate(s.details.value,june);
    s.automatic.delivery=Delivery::Confirmed;
    // Resume after three transitions. Reconcile only the new daytime state.
    uint64_t resumed=june+day+12*3600*sec;
    s.recheck_clock(resumed);
    assert(s.automatic.plan.target==Target::Off && s.automatic.delivery==Delivery::Pending);
    assert(s.report.next==resumed && s.automatic.plan.next>resumed);
    s.requested(resumed+15*sec);
    assert(s.report.next==resumed);
}
int main() {
    check_sun();
    check_delivery();
    check_wakes();
    puts("Solar clock: seasons, poles, signed offsets, exact edges, automatic RGB, retry and idle policy PASS");
}
