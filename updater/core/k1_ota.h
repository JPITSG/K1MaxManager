// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "k1_ble.h"

#ifdef __cplusplus
extern "C" {
#endif

// The key provider signs a 64-byte boot or page header. Nothing here
// handles private key bytes. Enroll only on the explicit wired path.
typedef bool (*k1_sign_header)(void *ctx, const uint8_t header[64], uint8_t signature[256]);
bool k1_enroll(uint8_t *factory, size_t size, const uint8_t modulus_be[256], k1_sign_header sign, void *ctx);

typedef struct {
    k1_stage_job transfer;
    uint16_t generation;
    void *session;
    k1_sign_header sign;
    // Atomic handoff from pausable upload to non-cancellable activation.
    bool (*activate)(void *ctx);
    // Drop old GATT objects, rediscover the same paired device.
    bool (*reconnect)(void *ctx);
    const uint8_t *factory_hash;
    char *confirmed_slot;
} k1_ota_job;

const char *k1_ble_install(const k1_ble_io *io, const char *radio, const uint8_t nonce[4], const k1_ota_job *job);

#ifdef __cplusplus
}
#endif
