// SPDX-License-Identifier: MIT OR GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>

// The transport addresses 16-byte blocks in a single fixed test object.
// There are no operations for target addresses, erase, install or reboot.
enum {
    STAGE_START = 0xFFFF, STAGE_FINISH = 0xFFFE,
    STAGE_BLOCK = 16, STAGE_TICKET = 320, STAGE_PAGE = 1024, STAGE_SLOT = 128 * 1024,
    STAGE_FIRST = STAGE_TICKET / STAGE_BLOCK,
    STAGE_PACKET = 0xD3, STAGE_ACK = 0xD4,
};

enum stage_status {
    STAGE_OK, STAGE_VERIFIED, STAGE_CAPACITY, STAGE_POWER, STAGE_TARGET, STAGE_SIGNATURE,
    STAGE_OCCUPIED, STAGE_FLASH, STAGE_HASH, STAGE_SESSION, STAGE_ORDER
};

static inline uint16_t stage_index(const uint8_t *p) { return p[2] | ((uint16_t)p[3] << 8); }
static inline void stage_set_index(uint8_t *p, uint16_t index) { p[2] = index; p[3] = index >> 8; }

// Only the board backend maps physical flash. NULL means unavailable.
const uint8_t *stage_storage(void);
bool stage_power_ok(void);
bool stage_program(uint32_t offset, const uint8_t *data, uint32_t length);
void stage_disconnect(void);
bool stage_receive(const uint8_t packet[20], uint8_t reply[8]);
