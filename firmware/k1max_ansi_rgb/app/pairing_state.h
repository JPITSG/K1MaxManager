// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "policy.h"

typedef struct {
    uint32_t started;
    uint16_t keycode;
    uint8_t host;
    uint8_t transport;
    bool held;
} k1_pairing_t;

static inline void k1_pairing_press(k1_pairing_t *state, uint32_t now, uint16_t keycode, uint8_t host, uint8_t transport) {
    *state = (k1_pairing_t){now, keycode, host, transport, true};
}

static inline void k1_pairing_release(k1_pairing_t *state, uint16_t keycode) {
    if (state->keycode == keycode) state->held = false;
}

static inline uint8_t k1_pairing_poll(k1_pairing_t *state, uint32_t now, uint8_t transport) {
    if (transport != state->transport) state->held = false;
    if (!state->held || (uint32_t)(now - state->started) < K1_PAIR_HOLD_MS) return 0;
    state->held = false;
    return state->host;
}
