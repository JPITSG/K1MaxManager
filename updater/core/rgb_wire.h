// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "k1_ble.h"
#include <string.h>

enum k1_rgb_result {
    K1_RGB_APPLIED, K1_RGB_DECLINED, K1_RGB_READ, K1_RGB_WRITE, K1_RGB_REPLY,
    K1_RGB_CONFLICT, K1_RGB_INVALID, K1_RGB_TIMEOUT
};

// An ATT write or an echo from the radio is insufficient. Only a keyboard
// result with the exact target and fresh request ID can confirm this press.
static inline enum k1_rgb_result k1_rgb_exchange(const k1_ble_io *io,bool on,const uint8_t nonce[4]) {
    uint8_t initial[K1_BLE_SIZE], value[K1_BLE_SIZE];
    uint8_t command[K1_RGB_SIZE] = {'K', '1', 'L', (uint8_t)on};
    if (io->read(io->ctx, initial) != K1_RGB_SIZE) return K1_RGB_READ;
    memcpy(command + 4, nonce, 4);
    if (!memcmp(initial + 4, command + 4, 4)) command[4] ^= 1;
    if (io->log) io->log(io->ctx, K1_LOG_INFO, on ? "BLE: requesting RGB on." : "BLE: requesting RGB off.");
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        if (!io->write(io->ctx, command, sizeof(command))) return K1_RGB_WRITE;
        // The radio defers to active keyboard traffic. Allow an MCU wake,
        // then retry the same idempotent request on an idle interval.
        for (unsigned poll = 0; poll < 4; ++poll) {
            io->sleep_ms(io->ctx, 50 + poll * 60);
            if (io->read(io->ctx, value) != K1_RGB_SIZE) return K1_RGB_REPLY;
            if (!memcmp(value, initial, K1_RGB_SIZE)) continue;
            if (memcmp(value, "K1", 2) || memcmp(value+3, command+3, 5))
                return K1_RGB_CONFLICT;
            if (value[2] == 'A') return K1_RGB_APPLIED;
            if (value[2] == 'N') return K1_RGB_DECLINED;
            if (value[2] != 'P') return K1_RGB_INVALID;
        }
    }
    return K1_RGB_TIMEOUT;
}
