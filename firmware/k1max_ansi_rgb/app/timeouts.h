// SPDX-License-Identifier: MIT OR GPL-2.0-or-later
#pragma once
#include "solar.h"

// Same four-word settings envelope as solar, with its own indices and format.
// Minutes fit in the radio's 16-bit count of two-second units. Keep the
// backlight interval finite even when the keyboard is running on battery.
enum {
    TIMEOUT_READ = 0xFD50, TIMEOUT_SAVE = TIMEOUT_READ+4, TIMEOUT_FORMAT = 0xA2,
    BT_MINUTES_MAX = 2184, RGB_SECONDS_MAX = 3600,
    BT_MINUTES_DEFAULT = 1440, RGB_SECONDS_DEFAULT = 60
};

static inline bool timeout_index(unsigned index) {
    return index>=TIMEOUT_READ && index<=TIMEOUT_SAVE;
}

static inline bool timeout_range(unsigned minutes,unsigned seconds) {
    return minutes && minutes<=BT_MINUTES_MAX && seconds && seconds<=RGB_SECONDS_MAX;
}

static inline solar_record timeout_record(uint16_t minutes,uint16_t seconds) {
    solar_record r={{(uint8_t)minutes,(uint8_t)(minutes>>8),(uint8_t)seconds,(uint8_t)(seconds>>8),
                     0,0,TIMEOUT_FORMAT,0}};
    r.bytes[7]=solar_crc(r.bytes);
    return r;
}

static inline int timeout_minutes(const solar_record *r) { return solar_value(r,0); }
static inline int timeout_seconds(const solar_record *r) { return solar_value(r,1); }

static inline bool timeout_valid(const solar_record *r) {
    return r->bytes[6]==TIMEOUT_FORMAT && !r->bytes[4] && !r->bytes[5] &&
           r->bytes[7]==solar_crc(r->bytes) && timeout_range(timeout_minutes(r),timeout_seconds(r));
}

// Even on a storage error, supply safe defaults for boot and reconnect.
// The Bluetooth receiver must still report the failed read to Manager.
bool timeout_load(solar_record *value);
bool timeout_store(const solar_record *value);
void k1_apply_timeouts(const solar_record *before,const solar_record *after);
