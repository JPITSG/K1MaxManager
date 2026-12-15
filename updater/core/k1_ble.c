// SPDX-License-Identifier: GPL-2.0-or-later
#include "k1_ble.h"
#include <stdio.h>
#include <string.h>

bool k1_ble_identity(const uint8_t *pnp, size_t pnp_size, const uint8_t *model, size_t model_size,
                     const uint8_t *revision, size_t revision_size) {
    // Device Information 2A50 (USB-IF, VID, PID, product version) and 2A24.
    static const uint8_t expected_id[] = {2, 0x34, 0x34, 0x10, 0x0A};
    static const char expected_model[] = "Keychron K1 Max";
    while (model_size && model[model_size-1] == 0) --model_size;
    return pnp_size == 7 && !memcmp(pnp, expected_id, sizeof(expected_id)) &&
           model_size == sizeof(expected_model)-1 && !memcmp(model, expected_model, model_size) &&
           revision_size == 5 && (!memcmp(revision, "0.2.8", 5) || !memcmp(revision, "0.2.7", 5) ||
                                  !memcmp(revision, "0.2.2", 5));
}

static void seal(uint8_t frame[K1_BLE_SIZE]) {
    uint32_t crc = ~k1_crc32_update(UINT32_MAX, frame, 16);
    for (unsigned i = 0; i < 4; ++i) frame[16+i] = (uint8_t)(crc >> (8*i));
}

static bool available(const uint8_t value[K1_BLE_SIZE]) {
    // A previous run may have been interrupted between writing and restoring.
    uint8_t check[K1_BLE_SIZE] = {0};
    if (!memcmp(value, check, sizeof(check))) return true;
    if (memcmp(value, "K1\x01\x01", 4) || !value[4] || value[4] > K1_BLE_ROUNDS || value[5]) return false;
    memcpy(check, value, 16);
    seal(check);
    return !memcmp(check, value, sizeof(check));
}

static bool matches(const k1_ble_io *io, const uint8_t *want, const uint8_t *previous) {
    // Write Without Response can complete before the remote value changes.
    // Retry an old value only, never write over an unexpected third value.
    for (int i = 0; i < 5; ++i) {
        uint8_t got[K1_BLE_SIZE];
        io->sleep_ms(io->ctx, 50);
        if (io->read(io->ctx, got) != K1_BLE_SIZE) return false;
        if (!memcmp(got, want, sizeof(got))) return true;
        if (memcmp(got, previous, sizeof(got))) return false;
    }
    return false;
}

k1_ble_result k1_ble_test(const k1_ble_io *io, const uint8_t nonce[K1_BLE_NONCE]) {
    k1_ble_result result = {0};
    uint8_t original[K1_BLE_SIZE], frame[K1_BLE_SIZE] = {'K', '1', 1, 1}, previous[K1_BLE_SIZE];
    int n = io->read(io->ctx, original);
    if (n != K1_BLE_SIZE || !available(original)) {
        result.error = n < 0 ? "Cannot read the Bluetooth test value" :
                       n != K1_BLE_SIZE ? "Unexpected Bluetooth value size. No write sent." :
                       "Bluetooth value already in use. No write sent.";
        return result;
    }
    io->log(io->ctx, K1_LOG_INFO, "BLE: read 20 bytes from the radio. Starting two round trips.");
    memcpy(previous, original, sizeof(previous));
    memcpy(frame+6, nonce, K1_BLE_NONCE);
    if (!memcmp(frame+6, original+6, K1_BLE_NONCE)) frame[6] ^= 1;
    for (unsigned i = 1; i <= K1_BLE_ROUNDS; ++i) {
        if (i > 1) {
            uint8_t latest[K1_BLE_SIZE];
            if (io->read(io->ctx, latest) != K1_BLE_SIZE || memcmp(latest, previous, sizeof(latest))) {
                result.error = "Bluetooth value changed between rounds";
                break;
            }
        }
        frame[4] = (uint8_t)i;
        seal(frame);
        result.write_attempted = true;
        if (!io->write(io->ctx, frame)) {
            result.error = "Bluetooth test write failed";
            break;
        }
        if (!matches(io, frame, previous)) {
            result.error = "Bluetooth readback did not confirm the new value";
            break;
        }
        ++result.rounds;
        char line[100];
        snprintf(line, sizeof(line), "BLE: round %u/%d matched all 20 bytes on an uncached read.", i, K1_BLE_ROUNDS);
        io->log(io->ctx, K1_LOG_INFO, line);
        if (io->observe) {
            bool observed = io->observe(io->ctx, frame);
            if (observed) ++result.observations;
            io->log(io->ctx, K1_LOG_INFO, observed ? "USB bridge: keyboard returned the same 20 bytes via SPI."
                                                   : "USB bridge: no matching sample from the keyboard.");
        }
        memcpy(previous, frame, sizeof(previous));
    }
    // A failed API call can still have transmitted. Check ownership on every
    // exit after the first write, including disconnects and partial failures.
    uint8_t current[K1_BLE_SIZE];
    if (io->read(io->ctx, current) == K1_BLE_SIZE) {
        if (!memcmp(current, original, sizeof(current))) result.restored = true;
        else if (!memcmp(current, frame, sizeof(current)) || !memcmp(current, previous, sizeof(current)))
            result.restored = io->write(io->ctx, original) && matches(io, original, current);
    }
    io->log(io->ctx, K1_LOG_INFO, result.restored ? "BLE: original radio value verified."
                                                  : "BLE: could not verify restoration. Reconnect and retry.");
    if (!result.restored && !result.error) result.error = "Could not verify restoration of the radio value";
    return result;
}
