// SPDX-License-Identifier: MIT OR GPL-2.0-or-later
#pragma once
#include "ota.h"

// Last 47 KiB of sector 5 plus 21 KiB of volatile storage. Only the
// application and the signed header of Slot B may precede the fixed tail.
enum { RF_FLASH = 47*1024, RF_TAIL = STAGE_SLOT-RF_FLASH, RF_RAM = 21*1024, RF_WINDOW = 4096 };
enum rf_result {
    RF_IDLE, RF_PENDING, RF_OK, RF_MODEL, RF_PROTOCOL, RF_TRANSFER, RF_VERIFY,
    RF_ACTIVATE, RF_VERSION, RF_POWER, RF_CORRUPT, RF_TIMEOUT, RF_RUNNING
};

bool rf_power_ok(void);
bool rf_program(unsigned offset, const uint8_t *data, unsigned length);
const uint8_t *rf_page(const ota_device *dev, unsigned offset);
bool rf_save(const ota_device *dev, unsigned offset, const uint8_t *data, unsigned n);
bool rf_verified(const ota_device *dev, unsigned length, const uint8_t packed_hash[32]);

// Exclusive radio maintenance interface. All timing uses wrapping MCU ticks.
typedef struct {
    uint32_t (*now)(void);
    void (*wait)(uint16_t ms);
    void (*begin)(void);
    void (*end)(void);
    uint8_t (*sequence)(void);
    bool (*send)(uint8_t *payload, uint8_t length, bool ack, uint8_t sequence);
    // Returns checked A3 payload (request sequence, opcode, status, data).
    unsigned (*receive)(uint8_t *out);
} rf_io;

void rf_schedule(const ota_device *dev, unsigned length, const uint8_t hash[32], const uint8_t id[4], unsigned source);
enum rf_result rf_result(void);
uint16_t rf_progress(void);
bool rf_busy(void);
bool rf_matches(const uint8_t id[4]);
void rf_task(const rf_io *io);
