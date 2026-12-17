// SPDX-License-Identifier: MIT
#pragma once
#include "k1core.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { K1_TICKET_SIZE = 320, K1_MANAGER_LIMIT = 100 * 1024 * 1024 };
typedef struct {
    uint16_t major, minor, patch;
    uint32_t size;
    uint8_t digest[32];
} k1_release;

bool k1_read_release(const uint8_t *ticket, size_t length, k1_release *out);
bool k1_check_manager(const k1_release *release, const uint8_t *data, size_t size);

#ifdef __cplusplus
}
#endif
