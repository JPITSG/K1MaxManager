// SPDX-License-Identifier: MIT
#pragma once
#include "k1_ble.h"

#ifdef __cplusplus
extern "C" {
#endif

// The key provider signs a 64-byte boot or page header. Nothing here
// handles private key bytes. Enroll only on the explicit wired path.
typedef bool (*k1_sign_header)(void *ctx, const uint8_t header[64], uint8_t signature[256]);
bool k1_enroll(uint8_t *factory, size_t size, const uint8_t modulus_be[256], k1_sign_header sign, void *ctx);

enum { K1_HEADER_BYTES = 3712 };

typedef enum {
    K1_FIND, K1_SERVICES, K1_IDENTITY, K1_WAKE, K1_READY, K1_DIGEST, K1_SIGN,
    K1_POWER, K1_HEADER, K1_ACCEPTED
} k1_update_step;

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
    void (*step)(void *session, k1_update_step step, unsigned done, unsigned total);
} k1_ota_job;

// Read only OTA_INFO on a supported radio. Returns 'A' or 'B' for a stable
// running slot, or zero with an empty version if it could not be confirmed.
char k1_ble_version(const k1_ble_io *io, const uint8_t nonce[4], char version[12]);

// Supply the compressed resource in job->transfer. newest() reflects the
// uncached GATT revision read on the latest connection.
const char *k1_ble_radio(const k1_ble_io *io, const char *radio, const uint8_t nonce[4], const k1_ota_job *job,
                         const uint8_t alternate_hash[32], bool dry_run, bool (*newest)(void *ctx));
const char *k1_ble_install(const k1_ble_io *io, const char *radio, const uint8_t nonce[4], const k1_ota_job *job);

#ifdef __cplusplus
}
#endif
