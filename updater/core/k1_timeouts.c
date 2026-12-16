// SPDX-License-Identifier: MIT
#include "k1_timeouts.h"

static bool whole(const char *s,unsigned max,unsigned *out) {
    if (!s || !*s) return false;
    unsigned n=0;
    for (;*s;++s) {
        if (*s<'0' || *s>'9') return false;
        n=n*10+(*s-'0');
        if (n>max) return false;
    }
    *out=n;
    return true;
}

bool k1_timeout_parse(const char *hours,const char *minutes,const char *seconds,solar_record *out) {
    unsigned h,m,s;
    if (!whole(hours,BT_MINUTES_MAX/60,&h) || !whole(minutes,59,&m) ||
        !whole(seconds,RGB_SECONDS_MAX,&s) || !timeout_range(h*60+m,s)) return false;
    *out=timeout_record(h*60+m,s);
    return true;
}

static const char read_error[]="No fresh reply. Check Bluetooth and update the keyboard to 0.1.2 or later.";
static const char conflict[]="Timeouts changed or the request expired. Read from the keyboard again.";
static const char uncertain[]="Save unconfirmed. Read from the keyboard before trying again.";

// A D4 mailbox can still contain the previous word. Accept only the
// status for this part of this transaction. Retrying a save is idempotent.
static const char *request(const k1_ble_io *io,uint32_t nonce,unsigned index,solar_record *value) {
    bool save=index==TIMEOUT_SAVE;
    uint8_t packet[20]={STAGE_PACKET,(uint8_t)nonce};
    stage_set_index(packet,index);
    memcpy(packet+4,&nonce,4);
    memcpy(packet+8,"K1S1",4);
    if (save) memcpy(packet+12,value->bytes,8);
    for (unsigned i=0;i<5;++i) {
        if (!io->write(io->ctx,packet,sizeof(packet))) break;
        io->sleep_ms(io->ctx,i ? 180 : 75);
        uint8_t reply[K1_BLE_SIZE];
        int n=io->read(io->ctx,reply);
        if (n<0) break;
        if (n!=8 || reply[0]!=STAGE_ACK || memcmp(reply+4,&nonce,4)) continue;
        if (reply[1]==SOLAR_CONFLICT) return conflict;
        if (reply[1]==SOLAR_STORAGE) return "Storage error. Power-cycle the keyboard and read again.";
        if (reply[1]==SOLAR_REFUSED) return "Write refused. Check battery and wait for startup to finish.";
        if (save && reply[1]==SOLAR_SAVED) return NULL;
        if (!save && reply[1]==SOLAR_WORD+index-TIMEOUT_READ) {
            memcpy(value->bytes+2*(index-TIMEOUT_READ),reply+2,2);
            return NULL;
        }
    }
    return save ? uncertain : read_error;
}

static const char *fetch(const k1_ble_io *io,uint32_t nonce,solar_record *value) {
    for (unsigned index=TIMEOUT_READ;index<TIMEOUT_SAVE;++index) {
        const char *err=request(io,nonce,index,value);
        if (err) return err;
    }
    return timeout_valid(value) ? NULL : "Invalid timeout data. Read from the keyboard again.";
}

const char *k1_timeout_exchange(const k1_ble_io *io,uint32_t nonce,k1_settings_job *job) {
    if (job->action!=TIMEOUT_FETCH && (job->action!=TIMEOUT_WRITE || !timeout_valid(&job->value)))
        return "Invalid timeout request.";
    uint8_t before[K1_BLE_SIZE];
    if (io->read(io->ctx,before)!=8) return read_error;
    if (!memcmp(before+4,&nonce,4)) ++nonce;
    solar_record current;
    const char *err=fetch(io,nonce,&current);
    if (err) return err;
    if (job->action==TIMEOUT_FETCH) {
        job->value=current;
        return NULL;
    }
    if (memcmp(&job->expected,&current,sizeof(current))) return conflict;
    err=request(io,nonce,TIMEOUT_SAVE,&job->value);
    if (err) return err;
    if (fetch(io,nonce+1,&current) || memcmp(&job->value,&current,sizeof(current))) return uncertain;
    return NULL;
}
