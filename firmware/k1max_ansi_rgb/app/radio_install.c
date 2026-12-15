// SPDX-License-Identifier: GPL-2.0-or-later
// Phase 6. Only the reviewed radio can be activated. The storage reader and
// SPI client run on the foreground thread, with no PC traffic during DFU.
#include "radio_install.h"
#include "stage_hash.h"
#include "stage_release.h"

static uint8_t memory[RF_RAM], window[RF_WINDOW];
static struct {
    enum rf_result result;
    ota_device device;
    uint8_t hash[32], id[4];
    uint32_t length, source;
    uint16_t blocks;
} install;

const uint8_t *rf_page(const ota_device *dev, unsigned offset) {
    return offset < RF_FLASH ? dev->slot + RF_TAIL + offset : memory + (offset - RF_FLASH);
}

bool rf_save(const ota_device *dev, unsigned offset, const uint8_t *data, unsigned n) {
    if (!dev->slot || offset%STAGE_PAGE || offset>=RF_FLASH+RF_RAM || n>STAGE_PAGE || !rf_power_ok()) return false;
    if (offset >= RF_FLASH) memcpy(memory+(offset-RF_FLASH), data, n);
    else if (!rf_program(offset,data,n)) return false;
    return !memcmp(rf_page(dev,offset),data,n);
}

// RFC 1951, section 3.2.6. The packer emits one fixed-code stream per
// record or stores raw bytes. No dictionaries, dynamic tables or allocation.
typedef struct {
    const ota_device *dev;
    unsigned pos, end, bits, count;
    bool bad;
} stream;

static unsigned take(stream *s, unsigned n) {
    while (s->count < n) {
        if (s->pos >= s->end) { s->bad = true; return 0; }
        s->bits |= (unsigned)*rf_page(s->dev,s->pos++) << s->count;
        s->count += 8;
    }
    unsigned v = s->bits & ((1u << n)-1);
    s->bits >>= n;
    s->count -= n;
    return v;
}

static unsigned code(stream *s, unsigned n) {
    unsigned v=0;
    while (n--) v = (v << 1) | take(s,1);
    return v;
}

static bool unpack(stream *s, unsigned want) {
    unsigned outer = s->end, record = take(s,16), n = record&0x7FFF;
    if (s->bad || !n || n > outer-s->pos || want > RF_WINDOW) return false;
    s->end = s->pos+n;
    if (record&0x8000) {
        if (n != want) return false;
        for (unsigned i=0;i<n;++i) window[i]=(uint8_t)take(s,8);
    } else {
        if (take(s,3)!=3) return false;
        unsigned written=0;
        for (;;) {
            unsigned c = code(s,7);
            if (c < 24) c += 256;
            else {
                c = c*2+take(s,1);
                if (c<192) c -= 48;
                else if (c<200) c += 88;
                else c = c*2+take(s,1)-256;
            }
            if (s->bad) return false;
            if (c==256) break;
            if (c<256) {
                if (written>=want) return false;
                window[written++]=(uint8_t)c;
                continue;
            }
            if (c>285) return false;
            static const uint16_t lengths[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
            unsigned len = lengths[c-257]+take(s,c<265 || c==285 ? 0 : (c-261)/4);
            unsigned d = code(s,5);
            if (d>=30) return false;
            unsigned extra = d<4 ? 0 : d/2-1;
            unsigned distance = d<4 ? d+1 : 1+((2+(d&1))<<extra)+take(s,extra);
            if (s->bad || distance>written || len>want-written) return false;
            while (len--) {
                window[written]=window[written-distance];
                ++written;
            }
        }
        if (written!=want) return false;
    }
    if (s->bad || s->pos!=s->end || s->bits) return false;
    s->count=0;
    s->end=outer;
    return true;
}

static uint32_t crc32(uint32_t crc,const uint8_t *p,unsigned n) {
    while(n--) {
        crc ^= *p++;
        for (unsigned i=0;i<8;++i) crc=(crc>>1) ^ (crc&1 ? 0xEDB88320u : 0);
    }
    return crc;
}

bool rf_verified(const ota_device *dev,unsigned length,const uint8_t hash[32]) {
    if (!dev->slot || length<=RF_FLASH || length>RF_FLASH+RF_RAM) return false;
    uint32_t h[8];
    uint8_t digest[32];
    sha_init(h);
    for (unsigned i=0;i+64<=length;i+=64) sha_block(h,rf_page(dev,i));
    sha_finish(h,rf_page(dev,length&~63u),length,digest);
    if (memcmp(hash,digest,32)) return false;
    stream s={.dev=dev,.end=length};
    sha_init(h);
    uint32_t crc=UINT32_MAX;
    for (unsigned off=0;off<K1_STAGE_BYTES;off+=RF_WINDOW) {
        unsigned n=K1_STAGE_BYTES-off;
        if (n>RF_WINDOW) n=RF_WINDOW;
        if (!unpack(&s,n)) return false;
        crc=crc32(crc,window,n);
        for (unsigned i=0;i+64<=n;i+=64) sha_block(h,window+i);
        if (off+n==K1_STAGE_BYTES) sha_finish(h,window+(n&~63u),K1_STAGE_BYTES,digest);
    }
    // Only the pinned raw digest is shared with the staging test. Its test
    // signature conveys no authorization to write the radio.
    return s.pos==length && !crc && !memcmp(stage_manifest+32,digest,32);
}

enum rf_result rf_result(void) { return install.result; }
uint16_t rf_progress(void) { return install.blocks; }
bool rf_matches(const uint8_t id[4]) { return install.result!=RF_IDLE && !memcmp(install.id,id,4); }
bool rf_busy(void) { return install.result==RF_PENDING || install.result==RF_RUNNING; }

void rf_schedule(const ota_device *dev,unsigned length,const uint8_t hash[32],const uint8_t id[4],unsigned source) {
    install.source=source;
    install.device=*dev;
    install.length=length;
    install.blocks=0;
    memcpy(install.hash,hash,32);
    memcpy(install.id,id,4);
    install.result=RF_PENDING;
}

static uint32_t started;
static bool expired(const rf_io *io) { return io->now()-started>=180000; }

// Requests and replies are the same SPI payloads used by k1_bridge.c after
// stripping USB encapsulation. Preserve the request sequence on block retry.
static bool exchange(const rf_io *io,uint8_t *p,unsigned n,unsigned tries,uint8_t *reply,
                     unsigned min_len,uint32_t previous,uint32_t expected) {
    uint8_t seq=0;
    bool data=p[0]==0x64;
    unsigned timeout=p[0]==0x61 ? 750 : p[0]>=0x65 ? 3000 : 1800;
    for (unsigned attempt=0;attempt<tries && !expired(io);++attempt) {
        if (!attempt || !data) seq=io->sequence();
        if (data) p[1]=attempt!=0;
        if (!io->send(p,n,data || p[0]==0x63,seq)) return false;
        uint32_t since=io->now();
        while (io->now()-since<timeout && !expired(io)) {
            io->wait(1);
            unsigned len=io->receive(reply);
            if (len<3 || reply[1]!=p[0]) continue;
            if (data && install.blocks && len>=8 && reply[3]==(uint8_t)(p[2]-1)) {
                uint32_t crc;
                memcpy(&crc,reply+4,4);
                if (!reply[2] && crc==previous) continue;
                return false;
            }
            if (reply[0]!=seq) continue;
            if (reply[2] || len<min_len) return false;
            if (data) {
                uint32_t crc;
                memcpy(&crc,reply+4,4);
                if (reply[3]!=p[2] || crc!=expected) return false;
            }
            return true;
        }
        if (!data) io->wait(50);
    }
    return false;
}

static bool version(const rf_io *io,const char *ver) {
    uint8_t cmd[]={0x60},r[64];
    return exchange(io,cmd,1,3,r,20,0,0) && !memcmp(r+3,"KCH_KB1",7) && !memcmp(r+15,ver,5);
}

static enum rf_result transfer(const rf_io *io) {
    uint8_t r[64], protocol[]={0x61}, plain[]={0x62,0}, start[]={0x63,1};
    if ((install.source!=30 && install.source!=31) || !version(io,install.source==31 ? "0.3.1" : "0.3.0")) return RF_MODEL;
    if (!exchange(io,protocol,1,12,r,6,0,0) || memcmp(r+3,"\1\1\1",3)) return RF_PROTOCOL;
    if (!exchange(io,plain,2,3,r,3,0,0) || !exchange(io,start,2,3,r,3,0,0)) return RF_PROTOCOL;
    stream s={.dev=&install.device,.end=install.length};
    uint32_t crc=UINT32_MAX;
    for (unsigned base=0;base<K1_STAGE_BYTES;base+=RF_WINDOW) {
        unsigned bytes=K1_STAGE_BYTES-base;
        if (bytes>RF_WINDOW) bytes=RF_WINDOW;
        if (!unpack(&s,bytes)) return RF_CORRUPT;
        for (unsigned i=0;i<bytes;i+=16) {
            unsigned n=bytes-i<16 ? bytes-i : 16;
            uint8_t cmd[19]={0x64,0,(uint8_t)(install.blocks+1)};
            memcpy(cmd+3,window+i,n);
            uint32_t expected=crc32(crc,window+i,n);
            if (!exchange(io,cmd,n+3,8,r,8,crc,expected)) return RF_TRANSFER;
            crc=expected;
            ++install.blocks;
            io->wait(3);
        }
    }
    uint8_t verify[9]={0x65},activate[]={0x66};
    if (crc || s.pos!=s.end || !exchange(io,verify,9,1,r,4,0,0) || r[3]) return RF_VERIFY;
    // Activation is never retried. Give the radio time to copy and reboot
    // even if its final response was lost. Never reset during the copy.
    bool acknowledged=exchange(io,activate,1,1,r,3,0,0);
    io->wait(8000);
    for (unsigned i=0;i<3;++i) {
        if (version(io,K1_STAGE_VERSION)) return acknowledged ? RF_OK : RF_ACTIVATE;
        io->wait(3200);
    }
    return acknowledged ? RF_VERSION : RF_ACTIVATE;
}

void rf_task(const rf_io *io) {
    if (install.result!=RF_PENDING) return;
    install.result=RF_RUNNING;
    // Retire the last BLE response before radio reset. The update runs
    // locally from this point, even when the PC disappears.
    io->wait(800);
    if (!rf_power_ok()) { install.result=RF_POWER; return; }
    if (!rf_verified(&install.device,install.length,install.hash)) { install.result=RF_CORRUPT; return; }
    started=io->now();
    io->begin();
    io->wait(1000);
    enum rf_result result=transfer(io);
    io->end();
    install.result=expired(io) && result!=RF_OK ? RF_TIMEOUT : result;
}
