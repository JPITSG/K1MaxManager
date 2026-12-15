// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise the real selector against both linked applications. No device I/O.
#include "layout.h"
#include "stage_hash.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static uint8_t wired[0x20000+16], original[0x20000], slot[0x20000];
static k1_boot_policy policy;
static k1_owner owner;
static unsigned attempts;
static bool mark(void) {
    ++attempts;
    assert(slot[K1_ATTEMPT] == 255);
    slot[K1_ATTEMPT] = 0;
    return true;
}
static bool fail_mark(void) { return false; }
static size_t read_image(const char *path, uint8_t *buffer, size_t capacity) {
    FILE *f = fopen(path,"rb");
    assert(f);
    memset(buffer,255,capacity);
    size_t n=fread(buffer,1,capacity,f);
    assert(n>1024 && fgetc(f)==EOF);
    fclose(f);
    return n;
}
static k1_choice boot(void) {
    return k1_choose(&policy, wired+0x8000, slot, mark, &owner);
}
static void restore(void) { memcpy(slot,original,sizeof(slot)); }

int main(int argc, char **argv) {
    assert(argc==3 || argc==5);
    size_t len=read_image(argv[1],wired,sizeof(wired));
    size_t second=read_image(argv[2],original,sizeof(original));
    memcpy(&policy,wired+0x3F00,sizeof(policy));
    assert(len==policy.a_size+0x8000+16 && second==policy.b_size+1024);
    uint8_t before[32], after[32];
    stage_sha256(wired,len,before);
    assert(k1_choose(&policy,wired+0x8000,NULL,mark,&owner)==BOOT_FACTORY);

    // Interrupted B installation: header and data first, commit word last.
    memset(slot,255,sizeof(slot));
    for (size_t i=0;i<second;++i) {
        if (i%1024==0 || i==second-1) assert(boot()==BOOT_FACTORY);
        if (i<K1_COMMIT || i>=K1_COMMIT+4) slot[i]=original[i];
    }
    for (unsigned i=0;i<4;i++) {
        assert(boot()==BOOT_FACTORY);
        slot[K1_COMMIT+i]=original[K1_COMMIT+i];
    }
    assert(!attempts && k1_choose(&policy,wired+0x8000,slot,fail_mark,&owner)==BOOT_FACTORY);
    assert(boot()==BOOT_TRIAL && attempts==1);
    assert(boot()==BOOT_FACTORY && attempts==1); // startup failed
    for (unsigned i=1;i<255;i++) {
        slot[K1_ATTEMPT]=(uint8_t)i; slot[K1_CONFIRM]=255;
        assert(boot()==BOOT_FACTORY);
        slot[K1_ATTEMPT]=0; slot[K1_CONFIRM]=(uint8_t)i;
        assert(boot()==BOOT_FACTORY);
    }
    assert(attempts==1);
    slot[K1_CONFIRM]=0;
    assert(boot()==BOOT_ALTERNATE && attempts==1);
    slot[K1_RETIRED]=0;
    assert(boot()==BOOT_FACTORY);
    slot[K1_RETIRED]=255;
    wired[0x8800]^=1;
    assert(boot()==BOOT_ALTERNATE);
    slot[1123]^=1;
    assert(boot()==BOOT_ROM);
    wired[0x8800]^=1;
    assert(boot()==BOOT_FACTORY);
    // Wrong VID/PID, slot address, length, generation, digest or commit.
    for (unsigned i=0;i<64;i++) {
        restore(); slot[i]^=1;
        assert(boot()==BOOT_FACTORY);
    }
    // A bad vector must fail even with a matching payload hash.
    for (unsigned i=0;i<2;++i) {
        restore(); slot[1024+4*i]^=1;
        stage_sha256(slot+1024,policy.b_size,policy.b_hash);
        memcpy(slot+32,policy.b_hash,32);
        assert(boot()==BOOT_FACTORY);
    }
    memcpy(&policy,wired+0x3F00,sizeof(policy));
    assert(attempts==1);
    stage_sha256(wired,len,after);
    assert(!memcmp(before,after,32)); // includes settings and first stage
    if (argc==5) {
        read_image(argv[3],slot,sizeof(slot));
        FILE *f=fopen(argv[4],"rb");
        assert(f && fread(&owner,1,sizeof(owner),f)==sizeof(owner));
        fclose(f);
        policy.owner=0;
        assert(boot()==BOOT_FACTORY);
        policy.owner=1;
        assert(boot()==BOOT_TRIAL);
        slot[K1_ATTEMPT]=255;
        for (unsigned i=64;i<320;i+=17) {
            slot[i]^=1; assert(boot()==BOOT_FACTORY); slot[i]^=1;
        }
        slot[1040]^=1; assert(boot()==BOOT_FACTORY); slot[1040]^=1;
        policy.owner=0;
        assert(boot()==BOOT_FACTORY);
    }
    puts("Boot: interrupted candidate and markers, trial, rollback, corruption, DFU and settings PASS");
}
