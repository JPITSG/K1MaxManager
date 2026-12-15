// SPDX-License-Identifier: GPL-2.0-or-later
// Bluetooth link test and keyboard-confirmed RGB control.
#pragma once
#include "k1core.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { K1_RGB_SIZE = 8, K1_BLE_SIZE = 20, K1_BLE_PREFIX = 4, K1_BLE_NONCE = 10, K1_BLE_ROUNDS = 2 };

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

typedef struct {
    const uint8_t *image;
    size_t size;
    void *ctx;
    bool (*pause)(void *ctx);
    void (*progress)(void *ctx, uint32_t done, uint32_t total);
} k1_stage_job;

const char *k1_ble_stage(const k1_ble_io *io, const char *version, const uint8_t nonce[4], const k1_stage_job *job);
bool k1_ble_identity(const uint8_t *pnp, size_t pnp_size, const uint8_t *model, size_t model_size,
                     const uint8_t *revision, size_t revision_size);
// Returns NULL only for a matching STM32 acknowledgement.
const char *k1_ble_set_rgb(const k1_ble_io *io, const char *version, bool on, const uint8_t nonce[4]);
k1_ble_result k1_ble_test(const k1_ble_io *io, const uint8_t nonce[K1_BLE_NONCE]);

#ifdef __cplusplus
}
#endif
