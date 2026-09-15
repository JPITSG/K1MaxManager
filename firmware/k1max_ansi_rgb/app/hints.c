// SPDX-License-Identifier: GPL-2.0-or-later
#include "lighting.h"
#include "k1_keycodes.h"
#include "transport.h"
#include "wireless.h"
#include "bat_level_animation.h"
#include "keychron_log.h"

bool k1_fn_active(void) {
    return layer_state_is(MAC_FN) || layer_state_is(WIN_FN);
}

static rgb_t status_color(bool enabled) {
    return !enabled ? (rgb_t){255, 0, 0} : k1_green_active() ? (rgb_t){0, 0, 255} : (rgb_t){0, 255, 0};
}

static rgb_t hint_color(uint16_t keycode, bool blink) {
    const rgb_t orange = {255, 128, 0};
    switch (keycode) {
        case BT_HST1 ... BT_HST3:
            if (get_transport() != TRANSPORT_BLUETOOTH) break;
            if (wireless_get_host_index() == keycode - BT_HST1 + 1 && !blink) break;
            return (rgb_t){0, 0, 255};
        case P2P4G:
            if (get_transport() != TRANSPORT_P2P4) break;
            if (wireless_get_state() == WT_CONNECTED && !blink) break;
            return (rgb_t){0, 255, 0};
        case NK_TOGG: return status_color(keymap_config.nkro);
        case FN_LOGGING: return status_color(keychron_log_is_enabled());
        case UG_TOGG:
        case QK_RGB_MATRIX_TOGGLE:
            return status_color(rgb_matrix_is_enabled() && rgb_matrix_get_val());
        case BAT_LVL:
        case RGB_CYCLE:
        case UG_SPDU:
        case UG_SPDD:
        case QK_RGB_MATRIX_MODE_PREVIOUS:
        case QK_RGB_MATRIX_MODE_NEXT:
            return orange;
        case UG_NEXT:
        case UG_PREV:
        case UG_HUEU:
        case UG_HUED:
        case UG_SATU:
        case UG_SATD:
        case UG_VALU:
        case UG_VALD:
            /* These controls are inactive while disabled. Speed still works,
             * and the application handles controls that turn lighting on. */
            if (rgb_matrix_is_enabled()) return orange;
            break;
        default: break;
    }
    return (rgb_t){0, 0, 0};
}

/* Resolve the active map each frame. This handles VIA edits and transport/OS
 * changes without a stale, transport-dependent cache. Only 102 positions at
 * 30 Hz while Fn is held; no work at all during normal typing. */
void k1_hints_render(void) {
    if (k1_fn_active() && !bat_level_animiation_actived()) {
        uint8_t layer = layer_state_is(WIN_FN) ? WIN_FN : MAC_FN;
        bool blink = (timer_read32() / 500) % 2 == 0;
        for (uint8_t row = 0; row < MATRIX_ROWS; ++row) {
            for (uint8_t col = 0; col < MATRIX_COLS; ++col) {
                uint8_t led = g_led_config.matrix_co[row][col];
                if (led == NO_LED) continue;
                rgb_t color = hint_color(keymap_key_to_keycode(layer, (keypos_t){.row = row, .col = col}), blink);
                rgb_matrix_set_color(led, color.r, color.g, color.b);
            }
        }
    }

    if (!bat_level_animiation_actived()) {
        // The physical Caps key is fixed on this sole supported PCB.
        rgb_t color = {0, 0, 0};
        if (host_keyboard_led_state().caps_lock) {
            color = k1_fn_active() && rgb_matrix_is_enabled() && rgb_matrix_get_val()
                        ? hsv_to_rgb(rgb_matrix_get_hsv()) : status_color(true);
        }
        rgb_matrix_set_color(g_led_config.matrix_co[3][0], color.r, color.g, color.b);
    }
}
