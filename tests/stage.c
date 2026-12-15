// SPDX-License-Identifier: GPL-2.0-or-later
// Real Windows transfer engine and STM32 receiver, simulated BLE + blank flash.
#include "k1_ble.h"
#include "stage.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t chip[2*STAGE_SLOT], image[STAGE_SLOT], ack[8];
static uint8_t *const slot = chip+STAGE_SLOT;
static unsigned size, writes, frames, progress, pause_at, first_block, fail_page;
static bool unavailable, low, dropped;
static enum { NORMAL, LOST, TARGET, SIGNATURE, BODY, CORRUPT, FINAL_SIGNATURE, STALE, EARLY, TORN, INTERRUPT, LATE_ACK } fault;

const uint8_t *stage_storage(void) { return unavailable ? NULL : slot; }
bool stage_power_ok(void) { return !low; }

bool stage_program(uint32_t offset, const uint8_t *src, uint32_t n) {
    assert(offset < STAGE_SLOT && n <= STAGE_SLOT-offset && !low && !unavailable);
    ++writes;
    for (unsigned i=0;i<n;++i) {
        assert(slot[offset+i] == 255 || slot[offset+i]==src[i]);
        if (fault==TORN && offset==fail_page && i==93) return false;
        slot[offset+i]=src[i];
    }
    return true;
}

static int read_ble(void *ctx, uint8_t *value) {
    (void)ctx;
    memcpy(value,ack,8);
    if (fault==STALE) value[5]^=1;
    // The previous burst reached flash but Windows initially saw the
    // preceding cursor. A one-block retry can recover a larger jump.
    if (fault==LATE_ACK && stage_index(value)==STAGE_FIRST+8 && !dropped) {
        dropped=true;
        stage_set_index(value, STAGE_FIRST);
    }
    return 8;
}
static bool write_ble(void *ctx, const uint8_t *value, unsigned length) {
    (void)ctx;
    assert(length==20 && value[0]==STAGE_PACKET);
    ++frames;
    uint8_t copy[20], response[8];
    memcpy(copy,value,20);
    unsigned idx=stage_index(copy);
    if (idx >= STAGE_FIRST && idx < STAGE_FINISH && !first_block) first_block=idx;
    if (fault==LOST && idx==STAGE_FIRST+2 && !dropped) { dropped=true; return true; }
    if (fault==TARGET && idx==1) copy[4]^=1;
    if (fault==SIGNATURE && idx==16) copy[12]^=1;
    if (fault==BODY && idx==STAGE_FIRST+7) copy[6]^=1;
    if (fault==INTERRUPT && idx==STAGE_FIRST+140) return false;
    if (idx==STAGE_FINISH) {
        if (fault==CORRUPT) slot[STAGE_TICKET+3]^=1;
        if (fault==FINAL_SIGNATURE) slot[80]^=1;
    }
    if (stage_receive(copy,response)) {
        if (fault==EARLY) response[1]=STAGE_VERIFIED;
        memcpy(ack,response,8);
        if (fault==LOST && idx==STAGE_FIRST+17) {
            assert(stage_receive(copy,response) && !memcmp(ack,response,8));
        }
    }
    return true;
}
static void log_message(void *ctx, int level, const char *line) { (void)ctx; (void)level; assert(*line); }
static void wait_ms(void *ctx, unsigned ms) { (void)ctx; assert(ms<=200); }
static void status(void *ctx, uint32_t done, uint32_t total) {
    (void)ctx; assert(total==size && done>=progress && done<=total);
    progress=done;
}
static bool pause_now(void *ctx) { (void)ctx; return pause_at && progress>=pause_at; }
static const char *run(const char *version) {
    k1_ble_io io={NULL,read_ble,write_ble,wait_ms,log_message,NULL};
    k1_stage_job job={image,size,NULL,pause_now,status};
    uint8_t id[4]={1,2,3,4};
    first_block=progress=0;
    const char *result=k1_ble_stage(&io,version,id,&job);
    for (unsigned i=0; i<STAGE_SLOT; ++i) assert(chip[i]==(uint8_t)(i*37));
    for (unsigned i=STAGE_TICKET+size;i<STAGE_SLOT;++i) assert(slot[i]==255);
    return result;
}
static void reset(void) {
    stage_disconnect();
    for (unsigned i=0;i<STAGE_SLOT;++i) chip[i]=(uint8_t)(i*37);
    memset(slot,255,STAGE_SLOT);
    memset(ack,0,8);
    fault=NORMAL;
    frames=writes=pause_at=0;
    low=unavailable=dropped=false;
}
int main(int argc, char **argv) {
    assert(argc==2);
    FILE *f=fopen(argv[1],"rb"); assert(f);
    size=(unsigned)fread(image,1,sizeof(image),f); fclose(f);
    assert(size>90000 && size+STAGE_TICKET<STAGE_SLOT);
    reset();
    const char *mismatch=run("0.2.9");
    assert(mismatch && strstr(mismatch,"radio 0.3.2") && !strstr(mismatch,"keyboard") && !frames);
    image[99]^=1; assert(run("0.3.2") && !frames); image[99]^=1;
    unavailable=true; assert(run("0.3.2") && !writes);
    reset(); low=true; assert(run("0.3.2") && !writes);
    reset(); slot[10]=0x4C; assert(run("0.3.2") && !writes);
    reset(); slot[STAGE_TICKET+200]=0; assert(run("0.3.2") && !writes);
    reset(); fault=TARGET; assert(run("0.3.2") && !writes);
    reset(); fault=SIGNATURE; assert(run("0.3.2") && !writes);
    reset(); fault=STALE; assert(run("0.3.2") && !writes && frames<=12);
    reset(); fault=EARLY; assert(run("0.3.2") && !writes);
    reset(); fault=BODY; assert(run("0.3.2") && writes==1);
    reset(); fault=LATE_ACK;
    assert(!run("0.3.2") && dropped && !memcmp(slot+STAGE_TICKET,image,size));
    reset(); fault=LOST;
    const char *why=run("0.3.2");
    if (why) fprintf(stderr,"unexpected: %s (%u frames)\n",why,frames);
    assert(!why && dropped && progress==size && !memcmp(slot+STAGE_TICKET,image,size));
    unsigned saved=writes;
    stage_disconnect(); fault=NORMAL;
    assert(!run("0.3.2") && saved==writes && !first_block);
    fault=CORRUPT; assert(run("0.3.2") && saved==writes);
    assert(run("0.3.2") && saved==writes); // incompatible non-blank page
    reset(); fault=FINAL_SIGNATURE; assert(run("0.3.2"));
    reset(); pause_at=16500; assert(run("0.3.2") && progress>=pause_at);
    stage_disconnect(); pause_at=0;
    assert(!run("0.3.2") && first_block==STAGE_FIRST+16*64 && !memcmp(slot+STAGE_TICKET,image,size));
    reset(); fault=INTERRUPT; assert(run("0.3.2")); stage_disconnect(); fault=NORMAL;
    assert(!run("0.3.2") && first_block==STAGE_FIRST+128);
    for (unsigned i=0;i<2;++i) {
        reset(); fault=TORN; fail_page=i ? STAGE_TICKET+STAGE_PAGE : 0;
        assert(run("0.3.2"));
        stage_disconnect(); fault=NORMAL;
        assert(!run("0.3.2") && !memcmp(slot+STAGE_TICKET,image,size));
    }
    puts("stage: signature, hash, power, boundaries, loss, pause, disconnect, torn writes and reboot resume PASS");
}
