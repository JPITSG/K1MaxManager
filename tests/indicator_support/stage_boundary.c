// Device-less radio suites model a board with no accessible staging sector.
#include "ota.h"
#include <assert.h>
#include <stddef.h>

uint8_t k1_boot_slot(void) { return 'A'; }
const uint8_t *stage_storage(void) { return NULL; }
bool stage_power_ok(void) { return true; }
bool stage_program(uint32_t offset, const uint8_t *data, uint32_t length) {
    assert(!"staging write without storage");
    return false;
}

ota_device ota_board(void) { return (ota_device){0}; }
bool ota_erase(void) { assert(false); return false; }
bool ota_retire(void) { assert(false); return false; }
bool ota_restarting(void) { return false; }
void ota_schedule_restart(void) { assert(false); }

bool rf_power_ok(void) { return stage_power_ok(); }
bool rf_program(unsigned offset,const uint8_t *data,unsigned length) {
    (void)offset; (void)data; (void)length;
    assert(false);
    return false;
}

// Standalone SPI tests omit pairing.c. Boot tests link its real callback.
__attribute__((weak)) void k1_radio_update_ended(void) {}

#include "timeouts.h"
bool solar_load(solar_record *out) { *out=(solar_record){{0}};return true; }
bool solar_store(const solar_record *value) { (void)value;assert(false);return false; }
__attribute__((weak)) uint8_t solar_rgb(bool on,bool fresh) {
    (void)on;(void)fresh;assert(false);return SOLAR_REFUSED;
}

bool timeout_load(solar_record *value) {
    *value=timeout_record(BT_MINUTES_DEFAULT,RGB_SECONDS_DEFAULT);
    return true;
}
bool timeout_store(const solar_record *value) { (void)value;assert(false);return false; }
__attribute__((weak)) void k1_apply_timeouts(const solar_record *before,const solar_record *after) {
    (void)before;(void)after;assert(false);
}
__attribute__((weak)) void rgb_matrix_disable_timeout_set(uint32_t value) { (void)value;assert(false); }
