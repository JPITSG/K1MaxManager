// Device-less radio suites model a board with no accessible staging sector.
#include "stage.h"
#include <assert.h>
#include <stddef.h>

uint8_t k1_boot_slot(void) { return 'A'; }
const uint8_t *stage_storage(void) { return NULL; }
bool stage_power_ok(void) { return true; }
bool stage_program(uint32_t offset, const uint8_t *data, uint32_t length) {
    assert(!"staging write without storage");
    return false;
}
