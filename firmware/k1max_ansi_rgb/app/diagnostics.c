// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "keychron_log.h"
#include "log_store.h"
#include "lighting.h"
#include "transport.h"
#include "wireless.h"
#include "report_buffer.h"
#include <stdio.h>

static k1_log_store_t store;
static bool enabled;
static bool dumping;
static bool waiting_for_release;
static char line[128];
static uint8_t offset;
static uint32_t sent;
static transport_t dump_transport;

bool keychron_log_is_enabled(void) { return enabled; }
bool k1_diagnostics_busy(void) { return dumping; }
void keychron_log(const char *message) {
    if (enabled) k1_log_append(&store, message, timer_read32());
}

void k1_diagnostics_cancel(void) {
    dumping = false;
    line[0] = 0;
    offset = 0;
}

void keychron_log_toggle(void) {
    if (dumping) { k1_diagnostics_cancel(); return; }
    if (!enabled) {
        k1_log_clear(&store);
        enabled = true;
        keychron_log("Logging started...");
    } else {
        enabled = false;
        dumping = true;
        dump_transport = get_transport();
        waiting_for_release = true;
        offset = 0;
        snprintf(line, sizeof(line), "%s", store.overflow ? "[LOG OVERFLOW: oldest entries replaced]\n" : "");
    }
}

void k1_diagnostics_task(void) {
    if (!dumping) return;
    if (get_transport() != dump_transport ||
        ((dump_transport & TRANSPORT_WIRELESS) && wireless_get_state() != WT_CONNECTED)) {
        k1_diagnostics_cancel();
        return;
    }
    if (waiting_for_release) {
        for (uint8_t row = 0; row < MATRIX_ROWS; ++row) if (matrix_get_row(row)) return;
        waiting_for_release = false;
    }
    if ((get_transport() & TRANSPORT_WIRELESS) &&
        (wireless_get_state() != WT_CONNECTED || !report_buffer_is_empty() || report_buffer_get_retry())) return;
    if (timer_elapsed32(sent) < 10) return;
    if (!line[offset]) {
        k1_log_entry_t entry;
        if (!k1_log_pop(&store, &entry)) { k1_diagnostics_cancel(); return; }
        if (entry.repeats > 1)
            snprintf(line, sizeof(line), "[%lu] %s * %u\n", (unsigned long)entry.timestamp, entry.message, entry.repeats);
        else
            snprintf(line, sizeof(line), "[%lu] %s\n", (unsigned long)entry.timestamp, entry.message);
        offset = 0;
    }
    // One character per task: keyboard/radio/USB tasks keep running during export.
    send_char(line[offset++]);
    sent = timer_read32();
}
