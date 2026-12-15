// SPDX-License-Identifier: GPL-2.0-or-later
#include "k1_solar.h"
#include "solar_wire.h"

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

static const char *failure(int status,bool writing) {
    if (status==SOLAR_STORAGE) return "Storage error. Power-cycle the keyboard and read again.";
    if (status==SOLAR_CONFLICT) return changed;
    if (status==SOLAR_REFUSED) return "Write refused. Check battery and wait for startup to finish.";
    return writing ? uncertain : read_error;
}

static const char *fetch(const k1_ble_io *io,uint32_t nonce,solar_record *out,bool *bad) {
    memset(out,0,sizeof(*out));
    int status=k1_solar_fetch(io,nonce,out);
    *bad=status==SOLAR_INVALID;
    if (*bad || status==SOLAR_EMPTY || status==K1_SOLAR_OK) return NULL;
    if (status==K1_SOLAR_CORRUPT) return "Readback checksum mismatch. Read from the keyboard again.";
    return failure(status,false);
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
    const uint8_t *body=clear ? (const uint8_t *)"CLEAR-K1" : job->value.bytes;
    int status=k1_solar_request(io,nonce,clear ? SOLAR_CLEAR : SOLAR_SAVE,body,NULL);
    if (status!=(clear ? SOLAR_CLEARED : SOLAR_SAVED)) return failure(status,true);
    // Verify the exact persisted values through a separate fresh transaction.
    if (fetch(io,nonce+1,&current,&bad) || bad || memcmp(&current,&job->value,sizeof(current))) return uncertain;
    job->invalid=false;
    return NULL;
}
