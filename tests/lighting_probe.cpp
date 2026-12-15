// SPDX-License-Identifier: GPL-2.0-or-later
#include "probe.h"
#include "sync.h"
#include "../updater/core/k1_solar.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>

extern "C" int service_reply(const uint8_t *,uint8_t *,unsigned);
extern "C" void service_seed(const solar_record *);
extern "C" void service_manual(bool);
extern "C" unsigned changes;
using namespace lighting;
namespace {
enum class Fault { None, Model, Radio, Profile, Slot, Stale, Short, Retry, NoWrite, Cancel,
                   Checksum, Lost, Partial, OldPart, BadNonce, StopRead, LongRead, Storage, LostAuto, WrongTarget };
struct TestLink {
    Fault fault;
    int requests=0;
    int rgb=0;
    unsigned slot=1;
    uint8_t ack[8]={0xd4,0x51,8,0,1,2,3,4};
    int info(unsigned id,uint8_t *out) {
        if (id==0x2a50) {
            uint8_t pnp[]={2,0x34,0x34,0x10,0x0a,0,0};
            memcpy(out,pnp,sizeof(pnp));
            return sizeof(pnp);
        }
        if (id==0x2a24) {
            memcpy(out,"Keychron K1 Max",15);
            if (fault==Fault::Model) out[10]='?';
            return 15;
        }
        assert(id==0x2a26);
        memcpy(out,fault==Fault::Radio ? "0.2.9" : "0.3.2",5);
        return 5;
    }
    bool control() { return fault!=Fault::Profile; }
    int read(uint8_t *data) {
        memcpy(data,ack,8);
        if (requests>1 && fault==Fault::LongRead) { memset(data,0,64); return 64; }
        return requests && fault==Fault::Short ? 7 : 8;
    }
    bool send(const uint8_t *data) {
        ++requests;
        if (fault==Fault::NoWrite) return false;
        assert(data[0]==0xd3 && data[1]==data[4] && memcmp(data+4,"\1\2\3\4",4));
        if (fault==Fault::Stale || (fault==Fault::Retry && requests<3)) return true;
        if (requests>1 && slot==3) {
            assert(stage_index(data)>=SOLAR_READ && stage_index(data)<SOLAR_SAVE);
            assert(data[7]==0x84);
            if (fault==Fault::Lost && requests==2) return true;
            if (fault==Fault::Partial && requests==4) return false;
        }
        auto prior=ack[1];
        assert(service_reply(data,ack,slot)==8);
        if (stage_index(data)==SOLAR_AUTO) {
            if (fault==Fault::LostAuto && requests==6) ack[1]=prior;
            if (fault==Fault::WrongTarget) ack[2]^=1;
        }
        if (requests>1 && fault==Fault::BadNonce) ack[6]^=1;
        if (requests>1 && fault==Fault::Storage) ack[1]=SOLAR_STORAGE;
        if (ack[1]==SOLAR_WORD+1 && fault==Fault::OldPart) ack[1]=SOLAR_WORD;
        if (ack[1]==SOLAR_WORD+2 && fault==Fault::Checksum) ack[3]^=1;
        if (fault==Fault::Slot) ack[1]=0x20;
        return true;
    }
    bool send_rgb(const uint8_t *data) {
        assert(slot==3 && requests>=5 && !memcmp(data,"K1L",3) && data[3]<=1);
        ++rgb;
        memcpy(ack,data,8);
        ack[2]='A';
        return true;
    }
    bool wait(unsigned ms) {
        assert(ms<=250);
        return fault!=Fault::Cancel && !(requests>1 && fault==Fault::StopRead);
    }
};

Report pull(Session &s,Fault fault,uint64_t time,unsigned slot=3) {
    TestLink link{fault};
    link.slot=slot;
    Report report=s.report;
    solar_record value{};
    report.state=sync_keyboard(link,report,value,0x04030201);
    assert(link.requests<=9);
    if (slot==1 || fault==Fault::Model) assert(link.requests<=1);
    auto automatic=s.automatic;
    if (report.state==State::Confirmed)
        apply_schedule(link,report,value,automatic,0x04030201,[&] { return time; });
    if (slot==4 || report.state!=State::Confirmed || report.solar!=Solar::Ready) assert(!link.rgb);
    else assert(link.rgb==1);
    s.publish_check(s.revision,report,value,time,automatic);
    assert(valid_details(s.report,s.details));
    assert(valid_schedule(s.report,s.automatic));
    return s.report;
}

void check_reconnect() {
    Session s;
    solar_record value{};
    assert(k1_solar_parse("0","0","0",&value));
    service_seed(&value);
    uint64_t now=(11644473600ULL+1782000000)*sun::ticks;
    // The PC remembers a confirmed On, but a newly booted keyboard starts Off.
    s.automatic.plan=sun::calculate(value,now);
    s.automatic.delivery=Delivery::Confirmed;
    s.automatic.last=Target::On;
    s.automatic.confirmed=now-sun::ticks;
    pull(s,Fault::LostAuto,now,4);
    assert(s.automatic.delivery==Delivery::Confirmed && changes==1);
    auto edge=s.report.next;
    solar_disconnect();
    pull(s,Fault::None,now+1,4);
    assert(changes==1 && s.report.next==edge);
    service_manual(false);
    solar_disconnect();
    pull(s,Fault::None,now+2,4);
    assert(s.automatic.delivery==Delivery::Manual && changes==1);
    pull(s,Fault::WrongTarget,now+3,4);
    assert(s.automatic.delivery==Delivery::Unconfirmed && changes==1);
    pull(s,Fault::None,now+4,4);
    assert(s.automatic.delivery==Delivery::Manual && changes==1);
    pull(s,Fault::None,edge,4);
    assert(s.automatic.delivery==Delivery::Confirmed && s.automatic.last==Target::Off && changes==1);
    pull(s,Fault::None,s.report.next,4);
    assert(s.automatic.last==Target::On && changes==2);
    puts("Lighting Service: cold boot, lost reply, reconnect, manual choice and next switch PASS");
}
void check_sync() {
    TestLink guard{Fault::None};
    Reader<TestLink> reader{guard};
    uint8_t request[20]={STAGE_PACKET};
    memcpy(request+8,"K1S1",4);
    for (auto index : {SOLAR_SAVE,SOLAR_CLEAR}) {
        stage_set_index(request,index);
        assert(!reader.send(&reader,request,sizeof(request)));
    }
    stage_set_index(request,SOLAR_READ);
    request[12]=1;
    assert(!reader.send(&reader,request,sizeof(request)) && !guard.requests);
    Session s;
    solar_record blank{},zero{},edge{};
    assert(solar_empty(&s.details.value) && !s.details.pulled);
    assert(k1_solar_parse("0","0","0",&zero));
    assert(k1_solar_parse("-90","180","-32768",&edge));
    service_seed(&zero);
    assert(pull(s,Fault::None,10,1).solar==Solar::Unsupported && !s.details.pulls);
    assert(pull(s,Fault::Lost,20).solar==Solar::Ready);
    assert(s.details.pulls==1 && s.details.pulled==20 && !s.details.edited);
    assert(matches_record(s.report,s.details,zero,false) && !matches_record(s.report,s.details,blank,false));
    service_seed(&edge);
    for (auto fault : {Fault::Checksum,Fault::Partial,Fault::OldPart,Fault::BadNonce,Fault::StopRead,
                       Fault::LongRead,Fault::Storage,Fault::Model}) {
        auto r=pull(s,fault,30);
        assert(r.state!=State::Confirmed && r.solar==Solar::Ready && retry_seconds(r.state,1)==15);
        assert(!matches_record(r,s.details,zero,false));
        assert(s.details.pulls==1 && s.details.pulled==20 && !memcmp(&s.details.value,&zero,8));
    }
    s.edited(Edit::Save,40);
    assert(s.report.solar==Solar::Pending && solar_empty(&s.details.value));
    assert(pull(s,Fault::None,50).solar==Solar::Ready && matches_record(s.report,s.details,edge,false));
    assert(s.details.pulls==2 && s.details.pulled==50 && s.details.edited==40 && s.details.edit==Edit::Save);
    auto old=s;
    s.edited(Edit::Clear,60);
    s.publish_check(old.revision,old.report,edge,61,old.automatic);
    assert(s.report.solar==Solar::Pending && solar_empty(&s.details.value) && s.details.pulled==50);
    assert(pull(s,Fault::Partial,62).solar==Solar::Pending);
    service_seed(&blank);
    assert(pull(s,Fault::None,70).solar==Solar::Empty && matches_record(s.report,s.details,blank,false));
    assert(s.details.pulls==3 && s.details.pulled==70 && s.details.edited==60 && s.details.edit==Edit::Clear);
    service_seed(&edge);
    assert(pull(s,Fault::None,80).solar==Solar::Ready);
    edge.bytes[7]^=1;
    service_seed(&edge);
    assert(pull(s,Fault::None,90).solar==Solar::Invalid && solar_empty(&s.details.value));
    assert(matches_record(s.report,s.details,blank,true) && !matches_record(s.report,s.details,blank,false));
    s.details.value=zero;
    assert(!valid_details(s.report,s.details));
    Session restarted;
    assert(!restarted.details.pulls && !restarted.details.edited && solar_empty(&restarted.details.value));
    assert(pull(restarted,Fault::Model,100).solar==Solar::Pending);
    assert(!restarted.details.pulled);
    puts("Lighting Service: independent pulls, edit notifications, restart and cache integrity PASS");
}
}
int main() {
    check_reconnect();
    check_sync();
    for (unsigned slot: {0u,1u,2u}) {
        TestLink link{Fault::None};
        link.slot=slot;
        Report report{};
        auto result=probe(link,report,0x04030201);
        if (slot==2) { assert(result==State::NoReply);continue; }
        assert(result==State::Confirmed && report.generation==8);
        assert(report.slot==(slot?'B':'A') && !memcmp(report.radio,"0.3.2",5));
    }
    for (Fault f: {Fault::Model,Fault::Radio,Fault::Profile,Fault::Slot,Fault::Stale,Fault::Short,
                   Fault::Retry,Fault::NoWrite,Fault::Cancel}) {
        TestLink link{f};
        Report report{};
        auto result=probe(link,report,0x04030201);
        assert((result==State::Confirmed)==(f==Fault::Retry));
        if (f==Fault::Retry) assert(link.requests==3);
        if (f==Fault::Model || f==Fault::Radio || f==Fault::Profile) assert(!link.requests);
        assert(link.requests<=4);
    }
    assert(retry_seconds(State::Confirmed,0)==0);
    assert(retry_seconds(State::Offline,1)==15 && retry_seconds(State::Offline,2)==60);
    assert(retry_seconds(State::Offline,9)==300 && retry_seconds(State::Busy,4)==15);
    puts("Lighting Service: real keyboard version query, stale and invalid responses, retries and idle policy PASS");
}
