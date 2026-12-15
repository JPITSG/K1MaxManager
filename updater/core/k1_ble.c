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
           revision_size == 5 && (!memcmp(revision, "0.3.2", 5) || !memcmp(revision, "0.3.1", 5) || !memcmp(revision, "0.3.0", 5) || !memcmp(revision, "0.2.9", 5) || !memcmp(revision, "0.2.8", 5) ||
                                  !memcmp(revision, "0.2.7", 5) ||
                                  !memcmp(revision, "0.2.2", 5));
}

static void seal(uint8_t frame[K1_BLE_SIZE]) {
    uint32_t crc = ~k1_crc32_update(UINT32_MAX, frame, 16);
    for (unsigned i = 0; i < 4; ++i) frame[16+i] = (uint8_t)(crc >> (8*i));
}

// On cold boot the radio places its flash model and unique ID in this
// characteristic. Only the model word can be temporarily replaced. The
// supported values are the nine little-endian entries at 0x8490D4.
static bool flash_identity(const uint8_t *value) {
    static const uint32_t models[] = {
        0x0013325E, 0x0014325E, 0x001060C8, 0x001360C8, 0x001460C8,
        0x011460C8, 0x00134051, 0x00136085, 0x001360EB,
    };
    uint32_t id = value[0] | value[1] << 8 | value[2] << 16 | (uint32_t)value[3] << 24;
    for (size_t i = 0; i < sizeof(models)/sizeof(models[0]); ++i)
        if (id == models[i]) return true;
    return false;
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
    if (n != K1_BLE_SIZE) {
        result.error = n < 0 ? "Cannot read the Bluetooth test value" : "Unexpected Bluetooth value size. No write sent.";
        return result;
    }
    unsigned length = K1_BLE_SIZE;
    if (flash_identity(original)) {
        uint8_t again[K1_BLE_SIZE];
        io->sleep_ms(io->ctx, 100);
        if (io->read(io->ctx, again) != K1_BLE_SIZE || memcmp(original, again, sizeof(again))) {
            result.error = "Radio identity changed or could not be rechecked. No write sent.";
            return result;
        }
        length = K1_BLE_PREFIX;
        memcpy(frame, original, sizeof(frame));
        io->log(io->ctx, K1_LOG_INFO, "BLE: recognized radio ID. Testing only the first 4 bytes of its RAM copy.");
    } else if (available(original)) {
        memcpy(frame+6, nonce, K1_BLE_NONCE);
        if (!memcmp(frame+6, original+6, K1_BLE_NONCE)) frame[6] ^= 1;
    } else {
        // Report only a possible model code, never the trailing unique ID.
        if (original[3] <= 1) {
            char line[96];
            snprintf(line, sizeof(line), "BLE: unknown model prefix %02X %02X %02X %02X. Remaining bytes private.",
                     original[0], original[1], original[2], original[3]);
            io->log(io->ctx, K1_LOG_INFO, line);
        }
        result.error = "Unrecognized Bluetooth value. No write sent.";
        return result;
    }
    io->log(io->ctx, K1_LOG_INFO, "BLE: read 20 bytes from the radio. Starting two round trips.");
    memcpy(previous, original, sizeof(previous));
    for (unsigned i = 1; i <= K1_BLE_ROUNDS; ++i) {
        if (i > 1) {
            uint8_t latest[K1_BLE_SIZE];
            if (io->read(io->ctx, latest) != K1_BLE_SIZE || memcmp(latest, previous, sizeof(latest))) {
                result.error = "Bluetooth value changed between rounds";
                break;
            }
        }
        if (length == K1_BLE_PREFIX) {
            // Reserve the high two bits for disjoint rounds. Neither pattern
            // can be an original model word, even if the RNG repeats.
            memcpy(frame, nonce + (i-1)*K1_BLE_PREFIX, K1_BLE_PREFIX);
            frame[3] = (frame[3] & 0x3F) | (i == 1 ? 0x80 : 0xC0);
        } else {
            frame[4] = (uint8_t)i;
            seal(frame);
        }
        result.write_attempted = true;
        if (!io->write(io->ctx, frame, length)) {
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
            result.restored = io->write(io->ctx, original, length) && matches(io, original, current);
    }
    io->log(io->ctx, K1_LOG_INFO, result.restored ? "BLE: original radio value verified."
                                                  : "BLE: restoration unconfirmed. Power-cycle the keyboard before retrying.");
    if (!result.restored && !result.error) result.error = "Could not verify restoration of the radio value";
    return result;
}

// An ATT write or an echo from the radio is insufficient. Only a keyboard
// result with the exact target and fresh request ID can confirm this press.
const char *k1_ble_set_rgb(const k1_ble_io *io, const char *version, bool on, const uint8_t nonce[4]) {
    if (strcmp(version, "0.2.9") && strcmp(version, "0.3.0") && strcmp(version, "0.3.1") && strcmp(version, "0.3.2")) return "Update both chips over USB for Bluetooth RGB.";
    uint8_t initial[K1_BLE_SIZE], value[K1_BLE_SIZE];
    uint8_t command[K1_RGB_SIZE] = {'K', '1', 'L', (uint8_t)on};
    if (io->read(io->ctx, initial) != K1_RGB_SIZE) return "Cannot read the RGB channel. Reconnect and retry.";
    memcpy(command + 4, nonce, 4);
    if (!memcmp(initial + 4, command + 4, 4)) command[4] ^= 1;
    io->log(io->ctx, K1_LOG_INFO, on ? "BLE: requesting RGB on." : "BLE: requesting RGB off.");
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        if (!io->write(io->ctx, command, sizeof(command))) return "Bluetooth RGB write failed.";
        // The radio defers to active keyboard traffic. Allow an MCU wake,
        // then retry the same idempotent request on an idle interval.
        for (unsigned poll = 0; poll < 4; ++poll) {
            io->sleep_ms(io->ctx, 50 + poll * 60);
            if (io->read(io->ctx, value) != K1_RGB_SIZE) return "RGB reply unavailable. Check the Bluetooth connection.";
            if (!memcmp(value, initial, K1_RGB_SIZE)) continue;
            if (memcmp(value, "K1", 2) || memcmp(value+3, command+3, 5))
                return "Another RGB request was received. Try again.";
            if (value[2] == 'A') return NULL;
            if (value[2] == 'N') return "Keyboard declined RGB. Check battery and sleep state.";
            if (value[2] != 'P') return "Invalid RGB reply. Check both firmware versions.";
        }
    }
    return "No keyboard reply. Wake the keyboard and retry.";
}
