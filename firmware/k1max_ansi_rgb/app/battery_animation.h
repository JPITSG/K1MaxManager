// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>

static inline uint8_t k1_battery_led_count(uint8_t percentage) {
    if (percentage > 100) percentage = 100;
    return (percentage + 9) / 10;
}

static inline void k1_battery_color(uint8_t step, uint8_t value, uint8_t *red, uint8_t *green) {
    if (step <= 30) { *red = value; *green = 0; }
    else if (step <= 60) { *red = value; *green = (uint16_t)value * (step - 30) / 30; }
    else { *red = (uint16_t)value * (100 - step) / 40; *green = value; }
}
