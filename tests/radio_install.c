// SPDX-License-Identifier: GPL-2.0-or-later
// Phase 6 device-free integration with the full signed radio image.
// The BLE link, flash controller and radio SPI device are the boundaries.
#include "k1_ota.h"
#include "radio_install.h"
#include "stage_release.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t factory[0x20000+16],slot[STAGE_SLOT],safe[RF_TAIL],packed[RF_FLASH+RF_RAM],raw[K1_STAGE_BYTES];
static ota_metadata tickets[2];
static k1_boot_policy policy;
static k1_owner owner;
static ota_device dev;
static uint8_t ack[8],seq,pending[64],latest[64],prior[64],last_seq;
static unsigned size,frames,requests,acklen,duplicate,enters,exits,blocks,offset,activations,reads,session;
static uint32_t now,running;
static unsigned wake_drops,stale_samples;
static bool power,online,pausing,activated,testing,loading;
static enum { CLEAN,LOSS,DROP_APPLY,SHORT_READ,OLD_MODEL,BAD_PROTOCOL,BAD_ACK,BAD_CRC,NO_SPI,
              REJECT_VERIFY,LOST_ACTIVATE,OLD_VERSION,WRONG_BLE,NO_LINK,INVALID_TICKET,
              CORRUPT_IMAGE,LOW_POWER,KEYBOARD_OLD,PAUSED,STOPPED,BAD_TOKEN,RETRY_LIMIT,TRIAL } fault;

static unsigned load(const char *file,void *out,unsigned max) {
    FILE *f=fopen(file,"rb");
    assert(f);
    unsigned n=fread(out,1,max,f);
    assert(n && fgetc(f)==EOF);
    fclose(f);
    return n;
}
bool stage_power_ok(void) { return true; }
bool rf_power_ok(void) { return power; }
bool ota_erase(void) { assert(false); return false; }
bool ota_retire(void) { assert(false); return false; }
void ota_schedule_restart(void) { assert(false); }
bool stage_program(uint32_t off,const uint8_t *p,uint32_t n) {
    (void)off;(void)p;(void)n;assert(false);return false;
}
bool rf_program(unsigned off,const uint8_t *data,unsigned n) {
    assert(off<RF_FLASH && n<=RF_FLASH-off && power && !rf_busy());
    for (unsigned i=0;i<n;++i) {
        uint8_t *p=slot+RF_TAIL+off+i;
        assert(*p==255 || *p==data[i]);
        *p=data[i];
    }
    return true;
}
static uint32_t tick(void) { return now; }
static void advance(uint16_t ms) { now+=ms; }
static void begin(void) {
    assert(!testing && power && !enters && rf_busy());
    ++enters; online=false;
}
static void finish(void) {
    assert(enters && !exits && !online);
    ++exits;online=true;
}
static uint8_t sequence(void) { if (!++seq) ++seq; return seq; }
static bool send_spi(uint8_t *p,uint8_t n,bool need_ack,uint8_t sn) {
    assert(!online && enters && !exits && sn);
    assert(need_ack==(p[0]==0x63 || p[0]==0x64));
    memset(pending,0,sizeof(pending));
    pending[0]=sn;pending[1]=p[0];acklen=3;
    switch (p[0]) {
        case 0x60:
            assert(n==1);++reads;
            memcpy(pending+3,fault==OLD_MODEL?"OTHER__":"KCH_KB1",7);
            memcpy(pending+15,activated && fault!=OLD_VERSION?"0.3.2":"0.3.1",5);
            acklen=fault==SHORT_READ?19:44;
            break;
        case 0x61:
            assert(n==1 && reads && !loading);
            pending[3]=pending[4]=pending[5]=1;
            if (fault==BAD_PROTOCOL) pending[4]=0;
            acklen=11;break;
        case 0x62: assert(n==2 && !p[1] && !loading); break;
        case 0x63: assert(n==2 && p[1]==1 && !loading);loading=true;break;
        case 0x64: {
            assert(loading && !activated);
            if (p[1]) {
                assert(p[1]==1 && last_seq==sn && p[2]==(uint8_t)blocks);
                memcpy(pending,latest,8);
                acklen=fault==RETRY_LIMIT?0:8;
                break;
            }
            assert(p[2]==(uint8_t)(blocks+1) && n==(offset+4==sizeof(raw)?7:19));
            assert(!memcmp(raw+offset,p+3,n-3));
            running=k1_crc32_update(running,p+3,n-3);
            offset+=n-3;
            ++blocks;
            pending[3]=p[2];
            memcpy(pending+4,&running,4);acklen=8;
            memcpy(prior,latest,8);memcpy(latest,pending,8);
            last_seq=sn;
            if (blocks==256 && fault==LOSS) duplicate=1;
            if (blocks==257 && (fault==LOSS || fault==RETRY_LIMIT)) acklen=0;
            if (blocks==4321 && fault==BAD_CRC) pending[4]^=1;
            if (blocks==121 && fault==BAD_ACK) pending[3]+=7;
            break;
        }
        case 0x65:
            assert(n==9 && running==0 && offset==sizeof(raw) && blocks==(sizeof(raw)+15)/16);
            for (unsigned i=1;i<n;++i) assert(!p[i]);
            pending[3]=fault==REJECT_VERIFY;
            acklen=4;break;
        case 0x66:
            assert(n==1 && fault!=REJECT_VERIFY && !activations && running==0 && blocks==(sizeof(raw)+15)/16);
            ++activations;activated=true;
            if (fault==LOST_ACTIVATE) acklen=0;
            break;
        default: assert(false);
    }
    return true;
}
static unsigned receive_spi(uint8_t *out) {
    if (fault==NO_SPI) return 0;
    if (duplicate) { duplicate=0; memcpy(out,prior,8); return 8; }
    unsigned n=acklen;acklen=0;
    memcpy(out,pending,n);
    return n;
}
static const rf_io board={tick,advance,begin,finish,sequence,send_spi,receive_spi};
static void wait_ble(void *ctx,unsigned ms) {
    (void)ctx;
    if (rf_busy() && ms>=25000) { ota_disconnect();rf_task(&board); }
    now+=ms;
}
static bool write_ble(void *ctx,const uint8_t *in,unsigned n) {
    (void)ctx;
    assert(online && n==20 && ++frames<12000);
    uint8_t data[20],reply[8];
    memcpy(data,in,n);
    unsigned index=stage_index(in);
    if (index==OTA_INFO && wake_drops) { --wake_drops; return false; }
    bool stale=index==RF_BEGIN && stale_samples;
    if (stale) { --stale_samples; power=false; }
    if (fault==LOSS && frames%103==0) return true;
    if (fault==INVALID_TICKET && index==OTA_FIRST+5) data[8]^=1;
    if (fault==CORRUPT_IMAGE && index==OTA_VERIFY) slot[RF_TAIL+40]^=1;
    if (fault==BAD_TOKEN && index==RF_TOKEN) { data[6]^=1; }
    if (rf_busy()) return false;
    if (ota_receive(&dev,data,reply)) memcpy(ack,reply,8);
    if (stale) power=true;
    if (index==RF_APPLY) {
        ++requests;
        if (fault==DROP_APPLY) return false;
    }
    return true;
}
static int read_ble(void *ctx,uint8_t *out) { (void)ctx;assert(online);memcpy(out,ack,8);return 8; }
static void log_ble(void *ctx,int level,const char *msg) { (void)ctx;(void)level;(void)msg; }
static bool paused(void *ctx) { (void)ctx;return pausing; }
static void report(void *ctx,uint32_t n,uint32_t total) {
    (void)ctx;assert(n<=total && total==size);
    if (fault==PAUSED && n>=4096) pausing=true;
}
static bool sign_stub(void *ctx,const uint8_t *header,uint8_t *sig) {
    (void)ctx;
    const ota_metadata *m=&tickets[testing];
    const uint8_t *expected=!memcmp(header,"K1PAGE5",8)?m->proof:m->ticket;
    assert(!memcmp(header,expected,64));
    memcpy(sig,expected+64,256);
    return true;
}
static bool activate(void *ctx) { (void)ctx;assert(!testing);return fault!=STOPPED; }
static bool reconnect(void *ctx) { (void)ctx;assert(online);return fault!=NO_LINK; }
static bool newest(void *ctx) { (void)ctx;return activated && fault!=WRONG_BLE; }
static const char *run(bool dry) {
    uint8_t nonce[4]={++session,1,2,3};
    char slot_name=0;
    testing=dry;
    online=true;
    power=fault!=LOW_POWER;
    frames=enters=exits=blocks=activations=requests=offset=reads=acklen=duplicate=0;
    activated=loading=pausing=false;
    now=UINT32_MAX-900;
    running=UINT32_MAX;
    dev.generation=fault==KEYBOARD_OLD?7:8;
    k1_ble_io io={NULL,read_ble,write_ble,wait_ble,log_ble,NULL};
    k1_ota_job job={{packed,size,NULL,paused,report},8,NULL,sign_stub,activate,reconnect,policy.a_hash,&slot_name,NULL};
    const char *err=k1_ble_radio(&io,"0.3.1",nonce,&job,policy.b_hash,dry,newest);
    assert(online && !rf_busy() && enters==exits && !memcmp(safe,slot,sizeof(safe)));
    if (!err) assert(slot_name=='B');
    if (dry && !err) {
        // A signed test ticket can never authorize activation, even with
        // the actual session ID immediately after successful verification.
        uint8_t packet[20]={STAGE_PACKET,ack[4]},result[8];
        stage_set_index(packet,RF_APPLY);
        memcpy(packet+4,ack+4,4);
        memcpy(packet+8,OTA_DOMAIN,12);
        assert(ota_receive(&dev,packet,result) && result[1]==STAGE_ORDER && !rf_busy());
    }
    ota_disconnect();
    return err;
}

int main(int argc,char **argv) {
    assert(argc==8);
    load(argv[1],factory,sizeof(factory));
    memset(slot,255,sizeof(slot));
    unsigned end=load(argv[2],slot,RF_TAIL);
    assert(end<RF_TAIL);
    slot[K1_ATTEMPT]=slot[K1_CONFIRM]=0;
    memcpy(safe,slot,sizeof(safe));
    size=load(argv[3],packed,sizeof(packed));
    assert(load(argv[4],raw,sizeof(raw))==sizeof(raw));
    assert(load(argv[5],&owner,sizeof(owner))==sizeof(owner));
    assert(load(argv[6],&tickets[0],sizeof(tickets[0]))==sizeof(tickets[0]));
    assert(load(argv[7],&tickets[1],sizeof(tickets[1]))==sizeof(tickets[1]));
    memcpy(&policy,factory+0x3F00,sizeof(policy));
    policy.owner=1;
    dev=(ota_device){&policy,&owner,factory+0x8000,slot,8,true};
    wake_drops=2; stale_samples=2;
    fault=PAUSED; assert(run(true) && !enters && !requests);
    assert(!wake_drops && !stale_samples && pausing);
    fault=LOSS; assert(!run(true) && !enters && !requests);
    assert(!memcmp(slot+RF_TAIL,packed,RF_FLASH));
    // Even internally consistent packed bytes must decode to the pinned
    // raw image. Test the record bounds with a matching outer digest.
    uint8_t digest[32];
    for (unsigned i=0;i<3;++i) {
        uint8_t copy[3];
        memcpy(copy,packed,3);
        if (!i) packed[0]=packed[1]=0;
        if (i==1) packed[0]=packed[1]=255;
        if (i==2) packed[2]=0;
        memcpy(slot+RF_TAIL,packed,3);
        k1_sha256(packed,size,digest);
        assert(!rf_verified(&dev,size,digest));
        memcpy(packed,copy,3);
        memcpy(slot+RF_TAIL,copy,3);
    }
    for (fault=CLEAN;fault<=TRIAL;++fault) {
        if (fault==TRIAL) safe[K1_CONFIRM]=slot[K1_CONFIRM]=255;
        const char *err=run(false);
        if (fault==CLEAN || fault==LOSS || fault==DROP_APPLY) {
            if (err) fprintf(stderr,"unexpected radio error %s\n",err);
            assert(!err && requests==1 && enters==1 && activations==1 && rf_result()==RF_OK);
        } else {
            assert(err);
            if (fault<LOST_ACTIVATE || fault>=INVALID_TICKET) {
                if (fault!=BAD_TOKEN) assert(!activations);
            }
            if (fault==INVALID_TICKET || fault==LOW_POWER || fault==KEYBOARD_OLD ||
                fault==TRIAL || fault==PAUSED || fault==STOPPED || fault==CORRUPT_IMAGE)
                assert(!enters && !requests);
            if (fault==CORRUPT_IMAGE) slot[RF_TAIL+40]^=1;
        }
    }
    puts("Radio OTA: verified staging, all SPI frames, timeout, retry, duplicate, rollback guards and reconnection PASS");
}
