// SPDX-License-Identifier: MIT OR GPL-2.0-or-later
#pragma once
#include "stage.h"
#include "../boot/layout.h"

// Reuse the paired radio's D3/D4 framing. Data cursors never intersect
// the radio test or the control space. The sender supplies no addresses.
enum {
    OTA_FIRST = 0x4000, OTA_INFO = 0xFF00, OTA_BASE, OTA_BEGIN, OTA_VERIFY,
    OTA_APPLY, OTA_RETURN, RF_BEGIN, RF_APPLY, RF_STATUS, RF_TOKEN, OTA_OFFSET = K1_ALTERNATE - K1_SECONDARY,
    OTA_DIGEST = 0xFF20, OTA_MATCH = 0x70,
    OTA_PAGES = K1_SLOT_SIZE / STAGE_PAGE,
};
#define OTA_DOMAIN "K1-UPDATE-V5"
enum ota_status {
    OTA_A = 0x50, OTA_B, OTA_TRIAL, OTA_ROLLBACK, OTA_BASE_OK, OTA_NEXT, OTA_CHECKED,
    OTA_RESTART, OTA_LEAVE_B, OTA_NO_KEY, OTA_BAD_KEY, OTA_OLD, OTA_BAD_A, OTA_BUSY, OTA_RF_START, OTA_RF_POWER, OTA_RF_REPLY = 0x80
};

// First signature covers the boot header. Second signature binds the
// complete signed ticket to page hashes. Unused hashes are zero-filled.
typedef struct {
    uint8_t ticket[STAGE_TICKET], pages[OTA_PAGES][32], proof[STAGE_TICKET];
} ota_metadata;
enum { OTA_DATA = OTA_FIRST + sizeof(ota_metadata)/STAGE_BLOCK };
static inline unsigned ota_end(unsigned bytes) { return OTA_DATA + (bytes+15)/16; }
static inline unsigned ota_page_size(unsigned length, unsigned base) {
    return length-base < STAGE_PAGE ? length-base : STAGE_PAGE;
}
static inline bool ota_index(uint16_t index) {
#ifndef K1_BUILD_SETUP
    if (index >= OTA_DIGEST && index < OTA_DIGEST+16) return true;
#endif
    return (index >= OTA_FIRST && index < OTA_DATA + K1_SLOT_SIZE/16) ||
           (index >= OTA_INFO && index <= RF_TOKEN);
}

typedef struct {
    const k1_boot_policy *policy;
    const k1_owner *key;
    const uint8_t *factory, *slot;
    uint16_t generation;
    bool alternate;
} ota_device;

bool ota_receive(const ota_device *dev, const uint8_t packet[20], uint8_t reply[8]);
void ota_disconnect(void);
bool ota_erase(void);
bool ota_retire(void);
void ota_schedule_restart(void);
ota_device ota_board(void);
bool ota_restarting(void);
void ota_restart_task(void);
