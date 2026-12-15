// SPDX-License-Identifier: GPL-2.0-or-later
// Phase 1 only. Values are in the vendor characteristic's volatile storage.
#pragma once
#include "k1core.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { K1_BLE_SIZE = 20, K1_BLE_PREFIX = 4, K1_BLE_NONCE = 10, K1_BLE_ROUNDS = 2 };

typedef struct {
    void *ctx;
    /* Each read must come from the peripheral. Returns the byte count, or -1. */
    int (*read)(void *ctx, uint8_t value[K1_BLE_SIZE]);
    bool (*write)(void *ctx, const uint8_t *value, unsigned length);
    void (*sleep_ms)(void *ctx, unsigned ms);
    void (*log)(void *ctx, int level, const char *message);
    /* Optional independent observation over USB, never used for BLE readback. */
    bool (*observe)(void *ctx, const uint8_t expected[K1_BLE_SIZE]);
} k1_ble_io;

typedef struct {
    unsigned rounds, observations;
    bool write_attempted, restored;
    const char *error;
} k1_ble_result;

bool k1_ble_identity(const uint8_t *pnp, size_t pnp_size, const uint8_t *model, size_t model_size,
                     const uint8_t *revision, size_t revision_size);
k1_ble_result k1_ble_test(const k1_ble_io *io, const uint8_t nonce[K1_BLE_NONCE]);

#ifdef __cplusplus
}
#endif
