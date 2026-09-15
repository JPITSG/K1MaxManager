// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>

/* ChibiOS RTCDateTime.millisecond wraps at midnight, not UINT32_MAX. */
static inline uint32_t k1_rtc_elapsed(uint32_t now, uint32_t then) {
    const uint32_t day_ms = 24UL * 60UL * 60UL * 1000UL;
    return now >= then ? now - then : day_ms - then + now;
}
