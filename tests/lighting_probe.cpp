// SPDX-License-Identifier: GPL-2.0-or-later
#include "probe.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>

extern "C" int service_reply(const uint8_t *,uint8_t *,unsigned);
using namespace lighting;
namespace {
enum class Fault { None, Model, Radio, Profile, Slot, Stale, Short, Retry, NoWrite, Cancel };
struct TestLink {
    Fault fault;
    int requests=0;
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
        return requests && fault==Fault::Short ? 7 : 8;
    }
    bool send(const uint8_t *data) {
        ++requests;
        if (fault==Fault::NoWrite) return false;
        assert(data[0]==0xd3 && data[1]==data[4] && memcmp(data+4,"\1\2\3\4",4));
        if (fault==Fault::Stale || (fault==Fault::Retry && requests<3)) return true;
        assert(service_reply(data,ack,slot)==8);
        if (fault==Fault::Slot) ack[1]=0x20;
        return true;
    }
    bool wait(unsigned ms) { assert(ms<=250); return fault!=Fault::Cancel; }
};
}
int main() {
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
