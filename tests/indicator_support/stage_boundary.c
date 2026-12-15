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
