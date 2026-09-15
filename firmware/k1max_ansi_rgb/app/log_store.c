// SPDX-License-Identifier: GPL-2.0-or-later
#include "log_store.h"
#include <string.h>

void k1_log_clear(k1_log_store_t *store) {
    store->head = 0;
    store->count = 0;
    store->overflow = false;
}

void k1_log_append(k1_log_store_t *store, const char *message, uint32_t now) {
    if (!message || !*message) return;
    uint16_t tail = (store->head + store->count) % K1_LOG_CAPACITY;
    if (store->count) {
        k1_log_entry_t *last = &store->entries[(tail + K1_LOG_CAPACITY - 1) % K1_LOG_CAPACITY];
        if (!strcmp(last->message, message) && last->repeats < UINT16_MAX) {
            ++last->repeats;
            last->timestamp = now;
            return;
        }
    }
    store->entries[tail] = (k1_log_entry_t){message, now, 1};
    if (store->count == K1_LOG_CAPACITY) {
        store->head = (store->head + 1) % K1_LOG_CAPACITY;
        store->overflow = true;
    } else ++store->count;
}

bool k1_log_pop(k1_log_store_t *store, k1_log_entry_t *entry) {
    if (!store->count) return false;
    *entry = store->entries[store->head];
    store->head = (store->head + 1) % K1_LOG_CAPACITY;
    --store->count;
    return true;
}
