/* Copyright 2023 ~ 2025 @ lokher (https://www.keychron.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "quantum.h"
#include "report_buffer.h"
#include "wireless.h"
#include "lpm.h"

/* The report buffer is mainly used to fix key press lost issue of macro
 * when wireless module fifo isn't large enough. The maximun macro
 * string length is determined by this queue size, and should be
 * REPORT_BUFFER_QUEUE_SIZE devided by 2 since each character is implemented
 * by sending a key pressing then a key releasing report.
 * Please note that it cosume sizeof(report_buffer_t)  * REPORT_BUFFER_QUEUE_SIZE
 * bytes RAM, with default setting, used RAM size is
 *        sizeof(report_buffer_t) * 256 = 34* 256  =  8704 bytes
 */
#ifndef REPORT_BUFFER_QUEUE_SIZE
#    define REPORT_BUFFER_QUEUE_SIZE 256
#endif
_Static_assert(REPORT_BUFFER_QUEUE_SIZE > REPORT_TYPE_COUNT + 1, "Queue must fit release recovery and one report");

extern wt_func_t wireless_transport;

/* report_interval value should be less than bluetooth connection interval because
 * it takes some time for communicating between mcu and bluetooth module. Carefully
 * set this value to feed the bt module so that we don't lost the key report nor lost
 * the anchor point of bluetooth interval. The bluetooth connection interval varies
 * if BLE is used, invoke report_buffer_set_inverval() to update the value
 */
uint8_t report_interval = DEFAULT_2P4G_REPORT_INVERVAL_MS;

static uint32_t report_timer_buffer = 0;
uint32_t        retry_time_buffer   = 0;
report_buffer_t report_buffer_queue[REPORT_BUFFER_QUEUE_SIZE];
uint16_t        report_buffer_queue_head;
uint16_t        report_buffer_queue_tail;
report_buffer_t kb_rpt;
uint8_t         retry = 0;
static bool     sending_retry;

void report_buffer_task(void);

void report_buffer_init(void) {
    // Initialise the report queue
    /* Reset indices only; stale slots are unreachable until overwritten. */
    report_buffer_queue_head = 0;
    report_buffer_queue_tail = 0;
    retry                    = 0;
    sending_retry            = false;
    kb_rpt                   = (report_buffer_t){0};
    retry_time_buffer        = 0;
    report_timer_buffer      = timer_read32();
}

void report_buffer_release_all(void) {
    /* Keep the in-flight report ordered before the releases. Unsent presses
     * are discarded, so none can re-press a key after the release sequence. */
    report_buffer_queue_head = report_buffer_queue_tail = 0;
    for (uint8_t type = REPORT_TYPE_KB; type < REPORT_TYPE_COUNT; type++) {
        report_buffer_queue[report_buffer_queue_head++] = (report_buffer_t){.type = type};
    }
}

bool report_buffer_enqueue(report_buffer_t *report) {
    if (!report || report->type <= REPORT_TYPE_NONE || report->type >= REPORT_TYPE_COUNT) return false;
    uint16_t next = (report_buffer_queue_head + 1) % REPORT_BUFFER_QUEUE_SIZE;
    if (next == report_buffer_queue_tail) {
        /* Finite RAM cannot retain an unlimited macro. Resynchronize every
         * held state before accepting the newest report, including releases. */
        report_buffer_release_all();
        next = report_buffer_queue_head + 1;
    }

    report_buffer_queue[report_buffer_queue_head] = *report;
    report_buffer_queue_head                      = next;
    return true;
}

inline bool report_buffer_dequeue(report_buffer_t *report) {
    if (report_buffer_queue_head == report_buffer_queue_tail) {
        return false;
    }

    *report                  = report_buffer_queue[report_buffer_queue_tail];
    report_buffer_queue_tail = (report_buffer_queue_tail + 1) % REPORT_BUFFER_QUEUE_SIZE;
    return true;
}

bool report_buffer_is_empty() {
    return report_buffer_queue_head == report_buffer_queue_tail;
}

void report_buffer_update_timer(void) {
    report_timer_buffer = timer_read32();
}

bool report_buffer_next_inverval(void) {
    return timer_elapsed32(report_timer_buffer) > report_interval;
}

void report_buffer_set_inverval(uint8_t interval) {
    // OG_TRACE("report_buffer_set_inverval: %d\n\r", interval);
    report_interval = interval;
}

uint8_t report_buffer_get_retry(void) {
    return retry;
}

void report_buffer_set_retry(uint8_t times) {
    retry = times;
    if (!times) kb_rpt.type = REPORT_TYPE_NONE;
}

uint8_t report_buffer_pending_type(void) { return retry ? kb_rpt.type : REPORT_TYPE_NONE; }
bool report_buffer_is_retry(void) { return sending_retry; }

void report_buffer_task(void) {
    if ((wireless_get_state() != WT_CONNECTED && !wireless_is_pincode_entry()) || !report_buffer_next_inverval()) return;
    sending_retry = retry != 0;
    if (sending_retry) {
        if (timer_elapsed32(retry_time_buffer) <= 2) return;
        /* Never discard a report/release just because the module stays full.
         * After the initial burst, back off while retaining the pending data. */
        if (retry > 1) --retry;
        else if (report_interval < 20) report_interval = 20;
    } else {
        if (timer_read32() <= 2 || !report_buffer_dequeue(&kb_rpt)) return;
        retry = RETPORT_RETRY_COUNT;
    }
    retry_time_buffer = report_timer_buffer = timer_read32();
    lpm_timer_reset();
    switch (kb_rpt.type) {
#if defined(NKRO_ENABLE) && defined(WIRELESS_NKRO_ENABLE)
        case REPORT_TYPE_NKRO:
            if (wireless_transport.send_nkro) {
                wireless_transport.send_nkro(&kb_rpt.nkro.mods);
                return;
            }
            break;
#endif
        case REPORT_TYPE_KB:
            if (wireless_transport.send_keyboard) { wireless_transport.send_keyboard(&kb_rpt.keyboard.mods); return; }
            break;
        case REPORT_TYPE_CONSUMER:
            if (wireless_transport.send_consumer) { wireless_transport.send_consumer(kb_rpt.consumer); return; }
            break;
        case REPORT_TYPE_SYSTEM:
            if (wireless_transport.send_system) { wireless_transport.send_system(kb_rpt.system); return; }
            break;
        case REPORT_TYPE_MOUSE:
            if (wireless_transport.send_mouse) { wireless_transport.send_mouse((uint8_t *)&kb_rpt.mouse); return; }
            break;
        default: break;
    }
    report_buffer_set_retry(0); // Unsupported report type has no host state to release.
}
