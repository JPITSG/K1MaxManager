// SPDX-License-Identifier: GPL-2.0-or-later
#include "pairing_state.h"
#include "battery_animation.h"
#include "log_store.h"
#include "packet.h"
#include "time_math.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static void pairing_test(void) {
    k1_pairing_t state = {0};
    assert(K1_CONNECTION_SECONDS == 86400);
    for (uint8_t host = 1; host <= 3; ++host) {
        k1_pairing_press(&state, 0, host + 10, host, 1);
        assert(!k1_pairing_poll(&state, 1999, 1));
        assert(k1_pairing_poll(&state, 2000, 1) == host);
        assert(!k1_pairing_poll(&state, 5000, 1));
    }
    k1_pairing_press(&state, UINT32_MAX - 999, 20, 24, 2);
    assert(k1_pairing_poll(&state, 1000, 2) == 24);
    k1_pairing_press(&state, 100, 20, 2, 1);
    k1_pairing_release(&state, 21); // Releasing another host must not cancel.
    assert(k1_pairing_poll(&state, 2100, 1) == 2);
    k1_pairing_press(&state, 100, 20, 2, 1);
    k1_pairing_release(&state, 20);
    assert(!k1_pairing_poll(&state, 2100, 1));
    k1_pairing_press(&state, 100, 20, 2, 1);
    assert(!k1_pairing_poll(&state, 2100, 2)); // Cancel on transport change.
}

static void battery_test(void) {
    assert(k1_battery_led_count(0) == 0);
    assert(k1_battery_led_count(1) == 1);
    assert(k1_battery_led_count(19) == 2);
    assert(k1_battery_led_count(100) == 10);
    for (unsigned i = 0; i <= UINT8_MAX; ++i) assert(k1_battery_led_count(i) <= 10);
    uint8_t red, green;
    k1_battery_color(30, 255, &red, &green); assert(red == 255 && green == 0);
    k1_battery_color(60, 255, &red, &green); assert(red == 255 && green == 255);
    k1_battery_color(100, 255, &red, &green); assert(red == 0 && green == 255);
}

static void log_test(void) {
    k1_log_store_t store = {0};
    k1_log_entry_t entry;
    k1_log_append(&store, NULL, 0);
    k1_log_append(&store, "", 0);
    assert(!k1_log_pop(&store, &entry));
    for (unsigned i = 0; i < UINT16_MAX + 1U; ++i) k1_log_append(&store, "repeat", i);
    assert(k1_log_pop(&store, &entry) && entry.repeats == UINT16_MAX);
    assert(k1_log_pop(&store, &entry) && entry.repeats == 1);
    for (unsigned i = 0; i < K1_LOG_CAPACITY + 10; ++i) k1_log_append(&store, i % 2 ? "odd" : "even", i);
    assert(store.count == K1_LOG_CAPACITY && store.overflow);
    assert(k1_log_pop(&store, &entry) && entry.timestamp == 10);
    k1_log_clear(&store);
    assert(!store.count && !store.overflow);
}

static void packet_test(void) {
    uint8_t packet[] = {0xAA, 0x57, 4, 0xFB, 1, 0xA1, 2, 0xA3, 0};
    assert(k1_packet_valid(packet, sizeof(packet), 0x57));
    for (unsigned i = 0; i < sizeof(packet); ++i) assert(!k1_packet_valid(packet, i, 0x57));
    packet[8] = 1;
    assert(!k1_packet_valid(packet, sizeof(packet), 0x57));
    packet[2] = 0; packet[3] = 255;
    assert(!k1_packet_valid(packet, sizeof(packet), 0x57));
    assert(!k1_packet_valid(NULL, 100, 0x57));
    // ASan checks the exact allocations, including headers near the end.
    uint32_t random = 42;
    for (size_t size = 1; size <= 68; ++size) {
        uint8_t *bytes = malloc(size);
        assert(bytes);
        for (unsigned iteration = 0; iteration < 200; ++iteration) {
            for (size_t i = 0; i < size; ++i) {
                random = random * 1664525U + 1013904223U;
                bytes[i] = random >> 24;
            }
            if (size >= 4) { bytes[0] = 0xAA; bytes[1] = 0x57; bytes[3] = ~bytes[2]; }
            (void)k1_packet_valid(bytes, size, 0x57);
        }
        free(bytes);
    }
}

int main(void) {
    assert(k1_rtc_elapsed(0, 86399999) == 1);
    assert(k1_rtc_elapsed(1500, 86399000) == 2500);
    assert(k1_rtc_elapsed(4000, 1000) == 3000);
    pairing_test(); battery_test(); log_test(); packet_test();
    puts("pairing, battery bounds, log overflow/repeats, packet bounds: PASS");
}
