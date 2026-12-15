// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "k1_ble.h"
#include "../../firmware/k1max_ansi_rgb/app/solar.h"

// Manager and the independent service use the same transaction, part codes,
// retries and integrity checks. Only the editor can change stored settings.
static inline int k1_solar_request(const k1_ble_io *io,uint32_t nonce,unsigned op,
                                   const uint8_t body[SOLAR_SIZE],uint8_t word[2]) {
    uint8_t packet[20]={STAGE_PACKET,(uint8_t)nonce};
    stage_set_index(packet,op);
    memcpy(packet+4,&nonce,4);
    memcpy(packet+8,"K1S1",4);
    if (body) memcpy(packet+12,body,SOLAR_SIZE);
    for (unsigned i=0;i<5;++i) {
        if (!io->write(io->ctx,packet,sizeof(packet))) return -1;
        io->sleep_ms(io->ctx,i ? 180 : 75);
        uint8_t reply[K1_BLE_SIZE];
        int n=io->read(io->ctx,reply);
        if (n<0) return -1;
        if (n!=8 || reply[0]!=STAGE_ACK || memcmp(reply+4,&nonce,4)) continue;
        int code=reply[1];
        if (code==SOLAR_CONFLICT || code==SOLAR_STORAGE || code==SOLAR_REFUSED) return code;
        if (op==SOLAR_AUTO && body && reply[2]==body[0] && reply[3]==SOLAR_INTERVAL &&
            (code==SOLAR_APPLIED || code==SOLAR_HELD || code==SOLAR_MANUAL)) return code;
        if (op==SOLAR_READ && (code==SOLAR_EMPTY || code==SOLAR_INVALID)) return code;
        if (word && op>=SOLAR_READ && op<SOLAR_SAVE && (unsigned)code==SOLAR_WORD+op-SOLAR_READ) {
            memcpy(word,reply+2,2);
            return code;
        }
        if ((op==SOLAR_SAVE && code==SOLAR_SAVED) || (op==SOLAR_CLEAR && code==SOLAR_CLEARED)) return code;
    }
    return -1;
}

enum { K1_SOLAR_CORRUPT = -2, K1_SOLAR_OK = 0 };

static inline int k1_solar_fetch(const k1_ble_io *io,uint32_t nonce,solar_record *out) {
    solar_record next={{0}};
    for (unsigned i=0;i<4;++i) {
        int status=k1_solar_request(io,nonce,SOLAR_READ+i,NULL,next.bytes+2*i);
        if (status!=(int)(SOLAR_WORD+i)) return status;
    }
    if (!solar_valid(&next)) return K1_SOLAR_CORRUPT;
    *out=next;
    return K1_SOLAR_OK;
}
