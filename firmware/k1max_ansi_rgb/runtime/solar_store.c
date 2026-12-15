// SPDX-License-Identifier: GPL-2.0-or-later
#include "solar.h"
#include "eeconfig.h"
#include "wear_leveling.h"

// Use QMK's two existing words. Allocating a new datablock would relocate
// VIA's keymap and macros. Factory reset already zeroes both these words.
enum { BASE = offsetof(eeprom_core_t,keyboard) };
_Static_assert(!EECONFIG_KB_DATA_SIZE && !EECONFIG_USER_DATA_SIZE, "Configuration words in use");
_Static_assert(offsetof(eeprom_core_t,user)==BASE+4 &&
               offsetof(eeprom_core_t,rgb_matrix)==BASE+SOLAR_SIZE,"QMK settings layout changed");

// QMK caches bytes before it commits to the backing store. If an operation
// fails, never report that cached copy as saved, even on a retry.
static bool failed;

bool solar_load(solar_record *out) {
    return !failed && wear_leveling_read(BASE,out,sizeof(*out))!=WEAR_LEVELING_FAILED;
}

bool solar_store(const solar_record *value) {
    if (failed) return false;
    const uint8_t invalid=0;
    // Invalidate first, publish the format marker after the CRC and fields.
    failed = wear_leveling_write(BASE+6,&invalid,1)==WEAR_LEVELING_FAILED ||
             wear_leveling_write(BASE,value->bytes,6)==WEAR_LEVELING_FAILED ||
             wear_leveling_write(BASE+7,value->bytes+7,1)==WEAR_LEVELING_FAILED ||
             wear_leveling_write(BASE+6,value->bytes+6,1)==WEAR_LEVELING_FAILED;
    return !failed;
}
