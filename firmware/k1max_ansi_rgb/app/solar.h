// SPDX-License-Identifier: MIT OR GPL-2.0-or-later
#pragma once
#include "stage.h"
#include <string.h>

// D3/D4 envelope on the existing encrypted control characteristic. The
// record uses little-endian signed centidegrees and whole seconds.
enum {
    SOLAR_READ = 0xFD40, SOLAR_SAVE = SOLAR_READ+4, SOLAR_CLEAR, SOLAR_AUTO,
    SOLAR_WORD = 0xB0, SOLAR_EMPTY = SOLAR_WORD+4, SOLAR_INVALID,
    SOLAR_SAVED, SOLAR_CLEARED, SOLAR_CONFLICT, SOLAR_STORAGE, SOLAR_REFUSED,
    SOLAR_APPLIED, SOLAR_HELD, SOLAR_MANUAL,
    SOLAR_INTERVAL = 0xD7,
    SOLAR_FORMAT = 0xA1, SOLAR_SIZE = 8
};
typedef struct { uint8_t bytes[SOLAR_SIZE]; } solar_record;

static inline bool solar_index(uint16_t index) {
    return index >= SOLAR_READ && index <= SOLAR_AUTO;
}

static inline uint8_t solar_crc(const uint8_t *p) {
    // CRC-8/ATM over the six data bytes and the version byte.
    uint8_t v = 0;
    for (unsigned i=0; i<7; ++i) {
        v ^= p[i];
        for (unsigned bit=0; bit<8; ++bit)
            v = (uint8_t)((v<<1) ^ ((v&0x80) ? 7 : 0));
    }
    return v;
}

static inline int solar_value(const solar_record *record, unsigned i) {
    const uint8_t *p=record->bytes+2*i;
    int v=p[0] | (p[1]<<8);
    return v>=32768 ? v-65536 : v;
}

static inline bool solar_valid(const solar_record *record) {
    int lat=solar_value(record,0), lon=solar_value(record,1);
    return record->bytes[6]==SOLAR_FORMAT && record->bytes[7]==solar_crc(record->bytes) &&
           lat>=-9000 && lat<=9000 && lon>=-18000 && lon<=18000;
}

static inline bool solar_empty(const solar_record *record) {
    const solar_record zero={{0}};
    return !memcmp(record,&zero,sizeof(zero));
}

#ifdef __cplusplus
extern "C" {
#endif
bool solar_load(solar_record *out);
bool solar_store(const solar_record *value);
uint8_t solar_rgb(bool on,bool new_interval);
void solar_disconnect(void);
bool solar_receive(const uint8_t packet[20],uint8_t reply[8],uint32_t now,bool writable);
#ifdef __cplusplus
}
#endif
