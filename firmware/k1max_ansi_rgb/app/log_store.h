// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "policy.h"

typedef struct {
    const char *message;
    uint32_t timestamp;
    uint16_t repeats;
} k1_log_entry_t;
typedef struct {
    k1_log_entry_t entries[K1_LOG_CAPACITY];
    uint16_t head;
    uint16_t count;
    bool overflow;
} k1_log_store_t;

void k1_log_clear(k1_log_store_t *store);
/* Messages must have static lifetime (all firmware callers use literals). */
void k1_log_append(k1_log_store_t *store, const char *message, uint32_t now);
bool k1_log_pop(k1_log_store_t *store, k1_log_entry_t *entry);
