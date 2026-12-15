// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <string.h>
#include <stdint.h>

static inline bool k1_matches_device(const uint8_t *pnp, size_t pnp_size, const uint8_t *model, size_t model_size,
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
