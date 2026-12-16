// SPDX-License-Identifier: GPL-2.0-or-later
// Real QMK wear-leveling, board storage, BLE receiver and Manager client.
// Only the physical flash and Bluetooth transport are emulated.
#include "k1_timeouts.h"
#include "wear_leveling.h"
#include "wear_leveling_internal.h"
#include "eeconfig.h"
#include <assert.h>
#include <stdio.h>

static uint8_t flash[4096],saved[32][4096],settings[2048],reply[8];
static bool locked=true,fail,trace,drop_ack,deny,stale,corrupt_read;
static unsigned writes,steps,erases;
static unsigned rgb_calls,applied;
static bool lose_verification;
static solar_record active;
void k1_apply_timeouts(const solar_record *before,const solar_record *after) {
    assert(!memcmp(before,&active,8));
    active=*after;
    ++applied;
    if (lose_verification) corrupt_read=true;
}
uint8_t solar_rgb(bool on,bool fresh) {
    assert(on && fresh);
    ++rgb_calls;
    return SOLAR_APPLIED;
}
static uint32_t now=UINT32_MAX-200,nonce=0x12345678;
static const unsigned start=offsetof(eeprom_core_t,keyboard);

bool backing_store_init(void) { return true; }
bool backing_store_unlock(void) { locked=false;return true; }
bool backing_store_lock(void) { locked=true;return true; }
bool backing_store_erase(void) { assert(!locked);++erases;memset(flash,0,sizeof(flash));return true; }
bool backing_store_read(uint32_t off,backing_store_int_t *v) {
    assert(off<=sizeof(flash)-4 && off%4==0);
    memcpy(v,flash+off,4);
    return true;
}
bool backing_store_write(uint32_t off,backing_store_int_t v) {
    assert(!locked && off<=sizeof(flash)-4 && off%4==0);
    if (fail) return false;
    ++writes;
    memcpy(flash+off,&v,4);
    if (trace) {
        assert(steps<32);
        memcpy(saved[steps++],flash,sizeof(flash));
    }
    return true;
}
static void reboot(void) {
    solar_disconnect();
    assert(wear_leveling_init()!=WEAR_LEVELING_FAILED);
    uint8_t image[2048];
    assert(wear_leveling_read(0,image,sizeof(image))!=WEAR_LEVELING_FAILED);
    assert(!memcmp(image,settings,6) && image[14]==settings[14] &&
           !memcmp(image+start+8,settings+start+8,sizeof(image)-start-8));
}
static int read_ble(void *ctx,uint8_t *out) {
    (void)ctx;
    memcpy(out,reply,8);
    if (stale) out[7]^=1;
    if (corrupt_read && out[1]==SOLAR_WORD+1) out[2]^=1;
    return 8;
}
static bool send_ble(void *ctx,const uint8_t *p,unsigned n) {
    (void)ctx;
    assert(n==20 && (solar_index(stage_index(p)) || timeout_index(stage_index(p))));
    uint8_t response[8];
    assert(solar_receive(p,response,now,!deny));
    if (drop_ack && (response[1]==SOLAR_SAVED || response[1]==SOLAR_CLEARED)) {
        drop_ack=false;return true;
    }
    memcpy(reply,response,8);
    return true;
}
static void wait_ble(void *ctx,unsigned ms) { (void)ctx;now+=ms; }
static const char *run(k1_settings_job *job) {
    k1_ble_io io={NULL,read_ble,send_ble,wait_ble,NULL,NULL};
    nonce+=101;
    return job->action==TIMEOUT_FETCH || job->action==TIMEOUT_WRITE ?
           k1_timeout_exchange(&io,nonce,job) : k1_solar_exchange(&io,nonce,job);
}
static void readback(solar_record expected) {
    k1_settings_job get={.action=SOLAR_FETCH};
    assert(!run(&get) && !get.invalid && !memcmp(&get.value,&expected,8));
}

static void timer_test(void) {
    solar_record defaults=timeout_record(1440,60),minimum,maximum,tmp;
    assert(k1_timeout_parse("0","1","1",&minimum));
    assert(k1_timeout_parse("36","24","3600",&maximum));
    assert(solar_value(&maximum,0)==2184 && solar_value(&maximum,1)==3600);
    assert(!k1_timeout_parse("36","25","1",&tmp) && !k1_timeout_parse("0","0","1",&tmp));
    assert(!k1_timeout_parse("1","60","1",&tmp) && !k1_timeout_parse("0","1","0",&tmp));
    assert(!k1_timeout_parse("1","30","3601",&tmp));
    const char *bad[]={"","-1","1.5"," 2","2x","999999999999"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);++i) assert(!k1_timeout_parse("1","0",bad[i],&tmp));
    for (unsigned i=0;i<64;++i) {
        tmp=maximum; tmp.bytes[i/8]^=1u<<(i%8);
        assert(!timeout_valid(&tmp));
    }
    active=defaults;
    k1_settings_job read={.action=TIMEOUT_FETCH};
    assert(!run(&read) && !memcmp(&read.value,&defaults,8));
    k1_settings_job job={.action=TIMEOUT_WRITE,.expected=defaults,.value=minimum};
    unsigned initial=writes;
    stale=true;assert(run(&job));stale=false;
    deny=true;assert(run(&job));deny=false;
    corrupt_read=true;assert(run(&job));corrupt_read=false;
    job.value=timeout_record(2185,1);assert(run(&job));
    job.value=minimum;

    uint8_t p[20]={STAGE_PACKET,1,0,0,1,2,3,4,'K','1','S','1'},r[8];
    stage_set_index(p,TIMEOUT_READ);
    assert(solar_receive(p,r,now,true));
    stage_set_index(p,TIMEOUT_SAVE);memcpy(p+12,&minimum,8);
    assert(solar_receive(p,r,now,true) && r[1]==SOLAR_CONFLICT);
    memset(p+12,0,8);
    for (unsigned i=0;i<4;i++) {
        stage_set_index(p,TIMEOUT_READ+i);
        assert(solar_receive(p,r,now,true) && r[1]==SOLAR_WORD+i);
    }
    stage_set_index(p,TIMEOUT_SAVE);
    tmp=timeout_record(0,30);memcpy(p+12,&tmp,8);
    assert(!solar_receive(p,r,now,true));
    memcpy(p+12,&minimum,8);
    assert(solar_receive(p,r,now+15000,true) && r[1]==SOLAR_CONFLICT);
    solar_disconnect();
    assert(solar_receive(p,r,now,true) && r[1]==SOLAR_CONFLICT);
    memset(p+12,0,8);stage_set_index(p,SOLAR_READ);
    assert(solar_receive(p,r,now,true));
    stage_set_index(p,TIMEOUT_SAVE);memcpy(p+12,&minimum,8);
    assert(solar_receive(p,r,now,true) && r[1]==SOLAR_CONFLICT);
    assert(writes==initial && !applied);
    drop_ack=true;assert(!run(&job) && !drop_ack && applied==1);
    reboot();
    assert(!run(&read) && !memcmp(&read.value,&minimum,8));
    initial=writes;
    assert(run(&job)); // stale editor
    job.expected=minimum;
    assert(!run(&job) && writes==initial && applied==1);

    steps=0;trace=lose_verification=true;job.value=maximum;
    assert(run(&job) && applied==2 && steps>1);
    trace=lose_verification=corrupt_read=false;
    for (unsigned i=0;i<steps;++i) {
        memcpy(flash,saved[i],sizeof(flash));reboot();
        assert(timeout_load(&tmp));
        assert(!memcmp(&tmp,&minimum,8) || !memcmp(&tmp,&maximum,8) || !memcmp(&tmp,&defaults,8));
    }
    assert(!run(&read) && !memcmp(&read.value,&maximum,8));
    job.expected=maximum;job.value=defaults;
    assert(!run(&job) && applied==3);
    reboot();
    assert(!run(&read) && !memcmp(&read.value,&defaults,8));
}

int main(int argc,char **argv) {
    assert(start==15 && sizeof(eeprom_core_t)==36);
    assert(wear_leveling_init()!=WEAR_LEVELING_FAILED);
    for (unsigned i=0;i<sizeof(settings);++i) settings[i]=(uint8_t)(i*11+57);
    memset(settings+start,0,8);
    memset(settings+6,0,8);
    assert(wear_leveling_write(0,settings,sizeof(settings))!=WEAR_LEVELING_FAILED);
    reboot();
    if (argc>1) {
        assert(argc==2 && !strcmp(argv[1],"failure"));
        k1_settings_job job={.action=TIMEOUT_WRITE,.expected=timeout_record(1440,60),.value=timeout_record(3,5)};
        fail=true;
        assert(run(&job) && !applied);
        fail=false; // A cached record cannot turn this retry into a success.
        assert(run(&job) && !applied);
        solar_record fallback;
        assert(!timeout_load(&fallback) && !memcmp(&fallback,&job.expected,8));
        return 0;
    }
    solar_record blank={{0}},zero,first,last;
    assert(k1_solar_parse("0","0","0",&zero) && !solar_empty(&zero));
    assert(k1_solar_parse("-90.00","180","-32768",&first));
    assert(k1_solar_parse("+90"," -180,00 ","+32767",&last));
    assert(solar_value(&first,0)==-9000 && solar_value(&first,1)==18000 && solar_value(&first,2)==-32768);
    assert(solar_value(&last,0)==9000 && solar_value(&last,1)==-18000 && solar_value(&last,2)==32767);
    solar_record tmp;
    for (unsigned i=0;i<64;++i) {
        tmp=first;tmp.bytes[i/8]^=(1u<<(i%8));assert(!solar_valid(&tmp));
    }
    assert(k1_solar_parse("-0.05","+0,6","3600",&tmp));
    assert(solar_value(&tmp,0)==-5 && solar_value(&tmp,1)==60 && solar_value(&tmp,2)==3600);
    assert(!k1_solar_parse("90.01","0","0",&tmp));
    assert(!k1_solar_parse("0","-180.01","0",&tmp));
    assert(!k1_solar_parse("0","0","-32769",&tmp));
    assert(!k1_solar_parse("0","0","32768",&tmp));
    const char *bad[]={"","nan","1e4","3x","--1","1.234","0.","10000000000","- 1","  "};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);++i) assert(!k1_solar_parse(bad[i],"0","1",&tmp));
    readback(blank);
    k1_settings_job job={.action=SOLAR_WRITE,.value=first};
    unsigned initial=writes;
    stale=true;assert(run(&job) && writes==initial);stale=false;
    deny=true;assert(run(&job) && writes==initial);deny=false;
    drop_ack=true;assert(!run(&job) && !drop_ack);
    reboot();readback(first);
    unsigned committed=writes;
    assert(run(&job) && writes==committed); // stale initial editor
    job.expected=first;
    assert(!run(&job) && writes==committed);
    corrupt_read=true;assert(run(&job) && writes==committed);corrupt_read=false;

    uint8_t p[20]={STAGE_PACKET,1,0,0,1,2,3,4,'K','1','S','1'},r[8];
    stage_set_index(p,SOLAR_READ);
    assert(solar_receive(p,r,now,true));
    stage_set_index(p,SOLAR_AUTO);
    p[12]=1;p[13]=SOLAR_INTERVAL;
    assert(solar_receive(p,r,now,true) && r[1]==SOLAR_CONFLICT); // incomplete snapshot
    p[12]=2;assert(!solar_receive(p,r,now,true));
    p[12]=1;p[13]=0;assert(!solar_receive(p,r,now,true));
    p[12]=0;
    for (unsigned i=0;i<4;i++) {
        stage_set_index(p,SOLAR_READ+i);
        assert(solar_receive(p,r,now,true) && r[1]==SOLAR_WORD+i);
    }
    stage_set_index(p,SOLAR_AUTO);
    p[12]=1;p[13]=SOLAR_INTERVAL;
    assert(solar_receive(p,r,now,false) && r[1]==SOLAR_REFUSED);
    assert(solar_receive(p,r,now+15000,true) && r[1]==SOLAR_CONFLICT);
    assert(rgb_calls==0 && writes==committed);
    assert(solar_receive(p,r,now,true) && r[1]==SOLAR_APPLIED && rgb_calls==1);
    solar_disconnect();
    assert(solar_receive(p,r,now,true) && r[1]==SOLAR_CONFLICT && rgb_calls==1);
    assert(writes==committed);
    memset(p+12,0,8);
    stage_set_index(p,SOLAR_READ);
    assert(solar_receive(p,r,now,true));
    stage_set_index(p,SOLAR_SAVE);
    memcpy(p+12,&last,8);
    assert(solar_receive(p,r,now+15000,true) && r[1]==SOLAR_CONFLICT);
    solar_disconnect();
    assert(solar_receive(p,r,now,true) && r[1]==SOLAR_CONFLICT);
    p[8]^=1;assert(!solar_receive(p,r,now,true));p[8]^=1;
    p[18]^=1;assert(!solar_receive(p,r,now,true));
    assert(writes==committed);
    job.value=last;
    trace=true;assert(!run(&job));trace=false;
    assert(steps>1);
    // Replay the flash after every physical write of this save. Never
    // present a mix of the old and new fields as a valid record.
    for (unsigned i=0;i<steps;++i) {
        memcpy(flash,saved[i],sizeof(flash));reboot();
        assert(solar_load(&tmp));
        assert(!solar_valid(&tmp) || !memcmp(&tmp,&first,8) || !memcmp(&tmp,&last,8));
    }
    readback(last);
    uint8_t prior[8];
    assert(wear_leveling_read(6,prior,8)!=WEAR_LEVELING_FAILED && !memcmp(prior,settings+6,8));
    timer_test();
    readback(last); // Timeout saves did not change the solar settings.
    unsigned before=erases;
    for (int i=0;i<300;++i) {
        job.expected=job.value;
        job.value=i%2 ? zero : first;
        assert(!run(&job));
        if (!(i%13)) reboot();
    }
    assert(erases>before);
    reboot();readback(zero);
    tmp=zero;tmp.bytes[7]^=1;
    assert(wear_leveling_write(start,&tmp,8)!=WEAR_LEVELING_FAILED);
    reboot();
    job.action=SOLAR_FETCH;
    assert(!run(&job) && job.invalid);
    job.action=SOLAR_ERASE;job.expected=job.value;
    drop_ack=true;assert(!run(&job) && !drop_ack);
    reboot();readback(blank);
    job.action=SOLAR_WRITE;job.value=first;
    assert(!run(&job));
    job.action=SOLAR_ERASE;job.expected=first;
    assert(!run(&job));
    reboot();readback(blank);
    assert(timeout_load(&tmp) && solar_value(&tmp,0)==1440 && solar_value(&tmp,1)==60);
    fail=true;job.action=SOLAR_WRITE;job.expected=blank;job.value=last;
    assert(run(&job) && !solar_load(&tmp));
    assert(run(&job)); // cache cannot manufacture a successful retry
    puts("Solar and idle timeouts: encrypted-channel protocol, record validation, QMK log replay, consolidation and failure guards PASS");
}
