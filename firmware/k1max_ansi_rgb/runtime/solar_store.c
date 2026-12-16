// SPDX-License-Identifier: GPL-2.0-or-later
#include "timeouts.h"
#include "eeconfig.h"
#include "wear_leveling.h"

// Use QMK's two existing words. Allocating a new datablock would relocate
// VIA's keymap and macros. Factory reset already zeroes both these words.
enum { BASE = offsetof(eeprom_core_t,keyboard) };
_Static_assert(!EECONFIG_KB_DATA_SIZE && !EECONFIG_USER_DATA_SIZE, "Configuration words in use");
_Static_assert(offsetof(eeprom_core_t,user)==BASE+4 &&
               offsetof(eeprom_core_t,rgb_matrix)==BASE+SOLAR_SIZE,"QMK settings layout changed");

// RGB Matrix is independent of these unused features. QMK already zeroes
// bytes 6–13 at reset. Leave handedness, keyboard/user, RGB and VIA in place.
#if defined(BACKLIGHT_ENABLE) || defined(AUDIO_ENABLE) || defined(RGBLIGHT_ENABLE) || defined(UNICODE_COMMON_ENABLE) || defined(STENO_ENABLE)
#    error "A QMK feature needs the timeout record's EEPROM bytes"
#endif
enum { TIMERS = offsetof(eeprom_core_t,backlight) };
_Static_assert(TIMERS==6 && offsetof(eeprom_core_t,handedness)==TIMERS+SOLAR_SIZE,"QMK timeout layout changed");

// QMK caches bytes before it commits to the backing store. If an operation
// fails, never report that cached copy as saved, even on a retry.
static bool failed;

bool solar_load(solar_record *out) {
    return !failed && wear_leveling_read(BASE,out,sizeof(*out))!=WEAR_LEVELING_FAILED;
}

static bool store(unsigned base,const solar_record *value) {
    if (failed) return false;
    const uint8_t invalid=0;
    // Invalidate first, publish the format marker after the CRC and fields.
    failed = wear_leveling_write(base+6,&invalid,1)==WEAR_LEVELING_FAILED ||
             wear_leveling_write(base,value->bytes,6)==WEAR_LEVELING_FAILED ||
             wear_leveling_write(base+7,value->bytes+7,1)==WEAR_LEVELING_FAILED ||
             wear_leveling_write(base+6,value->bytes+6,1)==WEAR_LEVELING_FAILED;
    return !failed;
}

bool solar_store(const solar_record *value) { return store(BASE,value); }

bool timeout_load(solar_record *value) {
    bool ok=!failed && wear_leveling_read(TIMERS,value,sizeof(*value))!=WEAR_LEVELING_FAILED;
    if (!ok || !timeout_valid(value)) *value=timeout_record(BT_MINUTES_DEFAULT,RGB_SECONDS_DEFAULT);
    return ok;
}

bool timeout_store(const solar_record *value) { return store(TIMERS,value); }
