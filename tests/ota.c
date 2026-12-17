// SPDX-License-Identifier: GPL-2.0-or-later
// Connect the release transfer, receiver, enrollment and boot selector.
// Only the BLE transport, Windows signing provider and MCU flash are modeled.
#include "k1_ota.h"
#include "ota.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t factory[0x20000+16], original[sizeof(factory)], image[K1_SLOT_SIZE], slot[STAGE_SLOT];
static uint8_t modulus_be[256], challenge[320], ack[8], radio_copy[STAGE_SLOT];
static ota_metadata signed_data;
static k1_boot_policy policy;
static k1_owner owner;
static ota_device device;
static unsigned size, length, target, progress, resets, erases, programmed, frames, retires, restarts;
static bool pending, powered, pause_requested;
static unsigned wake_drops, stale_samples;
static enum { NORMAL, LOST, PAUSE, FAIL_PAGE, BAD_SIG, BAD_TABLE, BAD_IMAGE, TAMPER, BAD_COMMIT,
              REVERT, OFFLINE, WRONG, LOW, DROP_COMMIT, STALE, STOP_ACTIVATION, REJECT_ERASE,
              HOLD_TRIAL, BAD_VECTOR, INVALID_PROGRESS, WRONG_HASH, NO_ACTIVATE } scenario;

static unsigned load(const char *file, void *data, size_t max) {
    FILE *f=fopen(file,"rb");
    assert(f);
    unsigned n=fread(data,1,max,f);
    assert(n && fgetc(f)==EOF);
    fclose(f);
    return n;
}
static void save(const char *file, void *data, size_t n) {
    FILE *f=fopen(file,"wb");
    assert(f && fwrite(data,1,n,f)==n);
    fclose(f);
}

static bool sign_stub(void *ctx, const uint8_t *header, uint8_t *sig) {
    (void)ctx;
    const uint8_t *record = !memcmp(header,"K1SLOT4",8) ? signed_data.ticket :
                            !memcmp(header,"K1PAGE5",8) ? signed_data.proof : challenge;
    assert(!memcmp(header,record,64));
    memcpy(sig,record+64,256);
    return true;
}

bool stage_power_ok(void) { return powered; }
bool ota_erase(void) {
    assert(!device.alternate && powered && !pending);
    ++erases;
    if (scenario==REJECT_ERASE) return false;
    memset(slot,255,sizeof(slot));
    return true;
}
bool ota_retire(void) {
    assert(device.alternate && slot[K1_RETIRED]==255);
    ++retires;
    slot[K1_RETIRED]=0;
    return true;
}
bool stage_program(uint32_t off, const uint8_t *data, uint32_t n) {
    assert(!device.alternate && !pending && powered && off+n<=sizeof(slot));
    assert((off==0 && n==320) || (off==K1_COMMIT && n==4) || (off>=OTA_OFFSET && n<=1024));
    if (off==K1_COMMIT) {
        assert(!memcmp(slot+OTA_OFFSET,image,length));
        assert(!memcmp(slot,signed_data.ticket,320));
    }
    ++programmed;
    bool fail = (scenario==FAIL_PAGE && off==OTA_OFFSET+4096) || (scenario==BAD_COMMIT && off==K1_COMMIT);
    for (unsigned i=0;i<(fail ? n/2:n);++i) {
        assert(slot[off+i]==255);
        slot[off+i]=data[i];
    }
    return !fail;
}
void ota_schedule_restart(void) { assert(!pending); pending=true; ++restarts; }
static bool mark(void) {
    assert(slot[K1_ATTEMPT]==255);
    slot[K1_ATTEMPT]=0;
    return true;
}
static k1_choice boot(void) {
    return k1_choose(&policy,factory+0x8000,slot,mark,&owner);
}
static bool reconnect(void *ctx) {
    (void)ctx;
    if (scenario==OFFLINE) return false;
    if (!pending) return true;
    ++resets;
    pending=false;
    ota_disconnect();
    k1_choice choice=boot();
    if (choice==BOOT_TRIAL) {
        if (scenario!=REVERT && scenario!=HOLD_TRIAL) slot[K1_CONFIRM]=0;
        if (scenario!=HOLD_TRIAL) choice=boot();
    }
    assert(choice!=BOOT_ROM);
    device.alternate = choice!=BOOT_FACTORY;
    device.generation = device.alternate ? target : policy.version;
    if (scenario==WRONG) device.generation++;
    return true;
}
static int read_ble(void *ctx, uint8_t *out) {
    (void)ctx;
    memcpy(out,ack,8);
    if (scenario==STALE || (scenario==LOST && frames%19==0)) out[7]^=1;
    return 8;
}
static bool write_ble(void *ctx,const uint8_t *data,unsigned n) {
    (void)ctx;
    assert(n==20 && ++frames<40000);
    uint8_t p[20];
    memcpy(p,data,20);
    unsigned index=stage_index(p);
    if (index==OTA_INFO && wake_drops) { --wake_drops; return false; }
    bool stale=index==OTA_BEGIN && stale_samples;
    if (stale) {
        --stale_samples;
        powered=false;
    }
    if (scenario==LOST && frames%97==0) return true;
    if (scenario==BAD_SIG && index==OTA_FIRST+4) p[6]^=1;
    if (scenario==BAD_TABLE && index==OTA_FIRST+23) p[6]^=1;
    if (scenario==BAD_IMAGE && index==OTA_DATA+3) p[6]^=1;
    if (scenario==TAMPER && index==OTA_VERIFY) slot[OTA_OFFSET+2000]^=1;
    if (scenario==BAD_VECTOR && index==OTA_VERIFY) slot[OTA_OFFSET+4]=0;
    if (scenario==NO_ACTIVATE && index==OTA_APPLY) return false;
    if (scenario==LOW && index==OTA_DATA+10) powered=false;
    if (pending) return false;
    uint8_t reply[8];
    if (ota_receive(&device,p,reply)) memcpy(ack,reply,8);
    if (stale) powered=true;
    if (scenario==WRONG_HASH && index==OTA_DIGEST+11) ack[2]^=1;
    if (scenario==INVALID_PROGRESS && index==OTA_FIRST+7) stage_set_index(ack,OTA_DATA+13);
    if (scenario==DROP_COMMIT && index==OTA_APPLY) return false;
    return true;
}
static bool pause_now(void *ctx) { (void)ctx; return pause_requested; }
static bool activate(void *ctx) { (void)ctx; return scenario!=STOP_ACTIVATION; }
static void advance(void *ctx,unsigned ms) { (void)ctx;(void)ms; }
static void log_line(void *ctx,int level,const char *msg) { (void)ctx;(void)level;(void)msg; }
static bool info_only(void *ctx,const uint8_t *data,unsigned n) {
    (void)ctx;
    ++frames;
    assert(n==20 && stage_index(data)==OTA_INFO);
    // The first generated ID would match a stale response in the mailbox.
    assert(memcmp(data+4,"\x02\x02\x03\x04",4));
    if (wake_drops) { --wake_drops; return false; }
    return ota_receive(&device,data,ack);
}
static void check_version(char slot_id,const char *expected) {
    const uint8_t nonce[4]={1,2,3,4};
    k1_ble_io io={NULL,read_ble,info_only,advance,log_line,NULL};
    char version[12]="unread";
    memcpy(ack+4,"\x02\x02\x03\x04",4);
    if (scenario==STALE) ack[7]^=1;
    assert(k1_ble_version(&io,nonce,version)==slot_id);
    assert(!strcmp(version,expected));
    assert(!erases && !programmed && !restarts && !retires);
}
static void report(void *ctx,uint32_t done,uint32_t total) {
    (void)ctx;
    assert(done<=total && total==length);
    progress=done;
    if (scenario==PAUSE && done>=8000) pause_requested=true;
}
static const char *run(void) {
    uint8_t nonce[4]={1,2,3,(uint8_t)frames};
    k1_ble_io io={NULL,read_ble,write_ble,advance,log_line,NULL};
    char confirmed=0;
    k1_ota_job job={{image,length,NULL,pause_now,report},target,NULL,sign_stub,activate,reconnect,policy.a_hash,&confirmed,NULL};
    pause_requested=false;
    const char *err=k1_ble_install(&io,"0.3.0",nonce,&job);
    assert(err ? !confirmed : confirmed==(device.alternate ? 'B' : 'A'));
    ota_disconnect();
    assert(!memcmp(factory,original,size));
    return err;
}
static void init(void) {
    memcpy(slot,radio_copy,sizeof(slot));
    device=(ota_device){&policy,&owner,factory+0x8000,slot,policy.version,false};
    powered=true; pending=false;
    memset(ack,0,8);
    frames=erases=programmed=resets=progress=retires=restarts=0;
}

int main(int argc,char **argv) {
    assert(argc==10);
    size=load(argv[1],factory,sizeof(factory));
    length=load(argv[2],image,sizeof(image));
    assert(load(argv[3],modulus_be,sizeof(modulus_be))==256);
    assert(load(argv[4],challenge,sizeof(challenge))==320);
    assert(load(argv[5],&signed_data,sizeof(signed_data))==sizeof(signed_data));
    load(argv[6],radio_copy,sizeof(radio_copy));
    challenge[77]^=1;
    assert(!k1_enroll(factory,size,modulus_be,sign_stub,NULL));
    challenge[77]^=1;
    assert(k1_enroll(factory,size,modulus_be,sign_stub,NULL));
    memcpy(&policy,factory+0x3F00,sizeof(policy));
    memcpy(&owner,factory+0x3C00,sizeof(owner));
    assert(policy.owner==1);
    memcpy(original,factory,size);
    save(argv[7],factory,size);
    target=policy.version+1;

    init(); scenario=NORMAL;
    device.generation=12;
    wake_drops=1;
    check_version('A',"0.1.2");
    assert(frames==2);
    device.alternate=true;
    slot[K1_CONFIRM]=0;
    device.generation=9876;
    check_version('B',"98.7.6");
    scenario=STALE;
    check_version(0,"");
    scenario=NORMAL;
    slot[K1_CONFIRM]=255;
    check_version(0,""); // Still in trial boot.
    slot[K1_CONFIRM]=0;
    device.generation=10000;
    check_version(0,"");
    device.generation=0;
    check_version(0,"");
    init();

    assert(!run() && device.alternate && erases==1 && resets==1 && progress==length);
    assert(!memcmp(slot+OTA_OFFSET,image,length) && boot()==BOOT_ALTERNATE);
    unsigned ops=programmed;
    assert(!run() && programmed==ops && erases==1 && resets==1);
    save(argv[8],slot,sizeof(slot));
    init(); policy.owner=0;
    assert(run() && !erases && !programmed);
    // A current USB recovery image can verify without creating any key.
    target=policy.version;
    assert(!run() && !erases && !programmed && !restarts);
    scenario=WRONG_HASH;
    assert(run() && !erases && !programmed && !restarts);
    scenario=NORMAL;
    target=policy.version+1;
    policy.owner=1;
    init(); wake_drops=2; stale_samples=2;
    assert(!run() && !wake_drops && !stale_samples && device.alternate && erases==1);
    init(); device.slot=NULL; assert(run() && !erases);
    init(); powered=false; assert(run() && !erases && !programmed);
    init(); factory[0x8800]^=1; original[0x8800]^=1;
    assert(run() && !erases && !programmed);
    factory[0x8800]^=1; original[0x8800]^=1;
    for (scenario=LOST;scenario<=NO_ACTIVATE;++scenario) {
        init();
        const char *err=run();
        if (!err && scenario!=LOST && scenario!=DROP_COMMIT) fprintf(stderr,"unexpected success in scenario %d\n",scenario);
        if (scenario==LOST || scenario==DROP_COMMIT) {
            assert(!err && erases==1 && resets==1 && device.alternate);
        } else {
            assert(err);
            if (scenario==BAD_SIG || scenario==BAD_TABLE || scenario==STALE || scenario==INVALID_PROGRESS)
                assert(!erases && !programmed && !memcmp(slot,radio_copy,sizeof(slot)));
            if (scenario==REVERT) {
                assert(boot()==BOOT_FACTORY && !device.alternate && strstr(err,"recovered"));
                assert(run() && erases==1 && resets==1);
            }
            if (scenario==PAUSE || scenario==FAIL_PAGE || scenario==BAD_COMMIT || scenario==STOP_ACTIVATION ||
                scenario==TAMPER || scenario==LOW || scenario==NO_ACTIVATE) {
                assert(!pending && !restarts && boot()==BOOT_FACTORY);
                int old=scenario;
                powered=true;
                scenario=NORMAL;
                assert(!run() && device.alternate && resets==1);
                if (old==PAUSE || old==STOP_ACTIVATION) assert(erases==1);
                scenario=old;
            }
        }
    }
    // A confirmed B needs a signed, higher generation before returning to A.
    init(); scenario=NORMAL;
    assert(!run() && device.alternate);
    ++target;
    assert(load(argv[9],&signed_data,sizeof(signed_data))==sizeof(signed_data));
    scenario=BAD_SIG;
    assert(run() && !retires && erases==1 && device.alternate);
    scenario=NORMAL;
    assert(!run() && erases==2 && retires==1 && device.alternate && resets==3);
    puts("OTA: enrollment, signed pages, loss, pause, power, interrupted commit, rollback, B-to-A update and reconnect PASS");
}

bool rf_power_ok(void) { return stage_power_ok(); }
bool rf_program(unsigned offset,const uint8_t *data,unsigned length) {
    (void)offset; (void)data; (void)length;
    assert(false);
    return false;
}
