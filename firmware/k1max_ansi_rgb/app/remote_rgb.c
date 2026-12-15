// SPDX-License-Identifier: GPL-2.0-or-later
#include "lighting.h"
#include "battery.h"
#include "solar.h"

// Explicit commands change the base effect only. Fn/Caps and safety overlays
// retain their usual priority, and retries do not write user settings.
bool k1_remote_rgb(bool on) {
    if (!on) {
        rgb_matrix_disable_noeeprom();
        return !rgb_matrix_is_enabled();
    }
    if (battery_is_empty() || battery_is_critical_low() || rgb_matrix_get_suspend_state()) return false;
    hsv_t saved = rgb_matrix_get_hsv();
    rgb_matrix_enable_noeeprom();
    // QMK raises dim values on enable. Preserve a nonzero user value exactly,
    // but give "On" a visible brightness when the previous setting was zero.
    uint8_t level = saved.v ? saved.v : RGB_MATRIX_MAXIMUM_BRIGHTNESS;
    if (rgb_matrix_get_val() != level) rgb_matrix_sethsv_noeeprom(saved.h, saved.s, level);
    rgb_matrix_disable_time_reset();
    k1_power_activity();
    return rgb_matrix_is_enabled() && rgb_matrix_get_val() && !rgb_matrix_timeouted();
}

// The base enable and brightness survive an idle timeout. Avoid renewing
// that timeout or overriding a manual change on a routine connection check.
uint8_t solar_rgb(bool on,bool new_interval) {
    bool enabled=rgb_matrix_is_enabled() && rgb_matrix_get_val()!=0;
    if (enabled==on) return SOLAR_HELD;
    if (!new_interval) return SOLAR_MANUAL;
    return k1_remote_rgb(on) ? SOLAR_APPLIED : SOLAR_REFUSED;
}
