// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "battery_animation.h"
#include "bat_level_animation.h"
#include "lighting.h"

enum { GROW_MS = 150, PULSE_MS = 480, HOLD_MS = 3000, LOW_HOLD_MS = 500 };
static bool active;
static uint8_t target;
static uint8_t percentage;
static uint32_t started;
static const uint8_t leds[] = BAT_LEVEL_LED_LIST;

void bat_level_animiation_start(uint8_t value) {
    percentage = value > 100 ? 100 : value;
    target = k1_battery_led_count(percentage);
    started = timer_read32();
    active = true;
    k1_power_activity();
}

void bat_level_animiation_stop(void) { active = false; }
bool bat_level_animiation_actived(void) { return active; }

void bat_level_animiation_task(void) {
    if (active && timer_elapsed32(started) >= (uint32_t)target * GROW_MS + 2UL * PULSE_MS + (percentage <= 20 ? LOW_HOLD_MS : HOLD_MS)) {
        active = false;
        k1_power_activity();
    }
}

void bat_level_animiation_indicate(void) {
    if (!active) return;
    uint32_t elapsed = timer_elapsed32(started);
    uint32_t grow_end = target * GROW_MS;
    uint8_t count = elapsed < grow_end ? elapsed / GROW_MS : target;
    uint8_t value = 255;
    if (elapsed >= grow_end && elapsed < grow_end + PULSE_MS)
        value = 255 - (elapsed - grow_end) * 255 / PULSE_MS;
    else if (elapsed >= grow_end + PULSE_MS && elapsed < grow_end + 2 * PULSE_MS)
        value = (elapsed - grow_end - PULSE_MS) * 255 / PULSE_MS;
    rgb_matrix_set_color_all(0, 0, 0);
    for (uint8_t i = 0; i < count; ++i) {
        uint8_t red, green;
        k1_battery_color((i + 1) * 10, value, &red, &green);
        rgb_matrix_set_color(leds[i], red, green, 0);
    }
}
