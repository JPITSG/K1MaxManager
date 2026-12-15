// SPDX-License-Identifier: GPL-2.0-or-later
#include "k1_solar.h"

static bool number(const char *text,int limit,bool coordinate,int *value) {
    if (!text) return false;
    while (*text==' ') ++text;
    bool negative=*text=='-';
    if (negative || *text=='+') ++text;
    if (*text<'0' || *text>'9') return false;
    int n=0;
    while (*text>='0' && *text<='9') {
        n=n*10+(*text++-'0');
        if (n>32768) return false;
    }
    if (coordinate) {
        n*=100;
        if (*text=='.' || *text==',') {
            ++text;
            if (*text<'0' || *text>'9') return false;
            n+=10*(*text++-'0');
            if (*text>='0' && *text<='9') n+=*text++-'0';
        }
    }
    while (*text==' ') ++text;
    if (*text || n>limit+(!coordinate && negative)) return false;
    *value=negative ? -n : n;
    return true;
}

bool k1_solar_parse(const char *latitude,const char *longitude,const char *seconds,solar_record *record) {
    int fields[3];
    if (!number(latitude,9000,true,&fields[0]) || !number(longitude,18000,true,&fields[1]) ||
        !number(seconds,32767,false,&fields[2])) return false;
    for (unsigned i=0;i<3;++i) {
        record->bytes[2*i]=(uint8_t)fields[i];
        record->bytes[2*i+1]=(uint8_t)((uint16_t)fields[i]>>8);
    }
    record->bytes[6]=SOLAR_FORMAT;
    record->bytes[7]=solar_crc(record->bytes);
    return true;
}

static const char read_error[]="No fresh reply. Check Bluetooth and install keyboard 0.0.9 or later.";
static const char changed[]="Settings changed or the request expired. Read from the keyboard again.";
static const char uncertain[]="Save or clear unconfirmed. Read from the keyboard before trying again.";
static const char invalid[]="The stored record is invalid. Clear it before saving new settings.";

static int request(const k1_ble_io *io,uint32_t nonce,unsigned op,const solar_record *record,uint8_t word[2]) {
    uint8_t packet[20]={STAGE_PACKET,(uint8_t)nonce};
    stage_set_index(packet,op);
    memcpy(packet+4,&nonce,4);
    memcpy(packet+8,"K1S1",4);
    if (op==SOLAR_SAVE) memcpy(packet+12,record,SOLAR_SIZE);
    if (op==SOLAR_CLEAR) memcpy(packet+12,"CLEAR-K1",8);
    for (unsigned i=0;i<5;++i) {
        if (!io->write(io->ctx,packet,sizeof(packet))) return -1;
        io->sleep_ms(io->ctx,i ? 180 : 75);
        uint8_t reply[K1_BLE_SIZE];
        int n=io->read(io->ctx,reply);
        if (n<0) return -1;
        if (n!=8 || reply[0]!=STAGE_ACK || memcmp(reply+4,&nonce,4)) continue;
        int code=reply[1];
        if (code==SOLAR_CONFLICT || code==SOLAR_STORAGE || code==SOLAR_REFUSED) return code;
        if (op==SOLAR_READ && (code==SOLAR_EMPTY || code==SOLAR_INVALID)) return code;
        if (op<SOLAR_SAVE && (unsigned)code==SOLAR_WORD+op-SOLAR_READ) {
            memcpy(word,reply+2,2);
            return code;
        }
        if ((op==SOLAR_SAVE && code==SOLAR_SAVED) || (op==SOLAR_CLEAR && code==SOLAR_CLEARED)) return code;
    }
    return -1;
}

static const char *failure(int status,bool writing) {
    if (status==SOLAR_STORAGE) return "Storage error. Power-cycle the keyboard and read again.";
    if (status==SOLAR_CONFLICT) return changed;
    if (status==SOLAR_REFUSED) return "Write refused. Check battery and wait for startup to finish.";
    return writing ? uncertain : read_error;
}

static const char *fetch(const k1_ble_io *io,uint32_t nonce,solar_record *out,bool *bad) {
    *bad=false;
    memset(out,0,sizeof(*out));
    for (unsigned i=0;i<4;++i) {
        int status=request(io,nonce,SOLAR_READ+i,NULL,out->bytes+2*i);
        if (status==SOLAR_EMPTY) return NULL;
        if (status==SOLAR_INVALID) { *bad=true; return NULL; }
        if (status!=(int)(SOLAR_WORD+i)) return failure(status,false);
    }
    return solar_valid(out) ? NULL : "Readback checksum mismatch. Read from the keyboard again.";
}

const char *k1_solar_exchange(const k1_ble_io *io,uint32_t nonce,k1_solar_job *job) {
    if (job->action!=SOLAR_FETCH && job->action!=SOLAR_WRITE && job->action!=SOLAR_ERASE)
        return "Invalid settings operation.";
    if (job->action==SOLAR_WRITE && !solar_valid(&job->value)) return "Invalid settings.";
    uint8_t before[K1_BLE_SIZE];
    if (io->read(io->ctx,before)!=8) return read_error;
    if (!memcmp(before+4,&nonce,4)) ++nonce;
    solar_record current;
    bool bad;
    const char *err=fetch(io,nonce,&current,&bad);
    if (err) return err;
    if (job->action==SOLAR_FETCH) {
        job->value=current;
        job->invalid=bad;
        return NULL;
    }
    if (bad!=job->invalid || memcmp(&current,&job->expected,sizeof(current))) return changed;
    if (bad && job->action!=SOLAR_ERASE) return invalid;
    bool clear=job->action==SOLAR_ERASE;
    if (clear) memset(&job->value,0,sizeof(job->value));
    int status=request(io,nonce,clear ? SOLAR_CLEAR : SOLAR_SAVE,&job->value,NULL);
    if (status!=(clear ? SOLAR_CLEARED : SOLAR_SAVED)) return failure(status,true);
    // Verify the exact persisted values through a separate fresh transaction.
    if (fetch(io,nonce+1,&current,&bad) || bad || memcmp(&current,&job->value,sizeof(current))) return uncertain;
    job->invalid=false;
    return NULL;
}
