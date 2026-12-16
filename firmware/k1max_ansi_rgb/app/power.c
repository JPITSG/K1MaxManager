// SPDX-License-Identifier: GPL-2.0-or-later
#include "lighting.h"
#include "policy.h"
#include "transport.h"
#include "indicator.h"
#include "lpm.h"
#include "bat_level_animation.h"
#include "factory_test.h"
#include "report_buffer.h"
#include "battery.h"

static uint32_t last_activity;
static bool wireless_rgb_active;

// QMK's input clock also advances on releases. Only a physical press can
// start wireless lighting after boot, remote enable or an idle timeout.
void k1_rgb_keypress(void) {
    wireless_rgb_active = true;
}

void k1_rgb_wait_for_key(void) {
    wireless_rgb_active = false;
}

void k1_power_activity(void) {
    last_activity = timer_read32();
    lpm_timer_reset();
}

bool k1_overlay_active(void) {
    if (rgb_matrix_get_suspend_state()) return false;
    if (factory_reset_indicating() || factory_backlight_test_active() || indicator_is_running() || bat_level_animiation_actived()) return true;
    return !rgb_matrix_timeouted() && timer_elapsed32(last_activity) < K1_OVERLAY_IDLE_MS &&
           (k1_fn_active() || host_keyboard_led_state().caps_lock);
}

uint8_t k1_rgb_effect(uint8_t effect) {
    if (rgb_matrix_get_suspend_state()) return 0;
    if (get_transport() != TRANSPORT_USB) {
        // Remember an expired effect before a reconnect lengthens the timeout.
        // This runs before overlay selection, including during link indications.
        if (!effect) k1_rgb_wait_for_key();
        if (!wireless_rgb_active || battery_is_empty()) effect = 0;
    }
    if (!rgb_matrix_get_val()) effect = 0;
    if (!k1_overlay_active()) return effect;
    /* Whole-frame overlays (Fn hints, battery level) and any overlay while the
     * saved lighting is off draw over a black base rather than a stored effect:
     * cheaper, and nothing outside the overlay is ever lit. Caps with RGB off
     * must light only the Caps key, never every key in the saved color. */
    if (!effect || k1_fn_active() || bat_level_animiation_actived()) return K1_RGB_EFFECT_OVERLAY;
    return effect;
}

/* Base frame for overlay-only rendering: everything off in a single render
 * iteration, then the indicator hooks paint only the keys they own. */
bool k1_rgb_overlay_render(effect_params_t *params) {
    (void)params;
    rgb_matrix_set_color_all(0, 0, 0);
    return false;
}

uint8_t k1_rgb_frame_interval(void) {
    return usb_power_connected() ? K1_USB_FRAME_MS : K1_WIRELESS_FRAME_MS;
}

bool k1_power_idle(void) {
    return !k1_overlay_active() && !k1_diagnostics_busy() &&
           report_buffer_is_empty() && !report_buffer_get_retry();
}
