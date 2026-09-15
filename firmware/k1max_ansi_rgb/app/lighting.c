// SPDX-License-Identifier: GPL-2.0-or-later
#include "lighting.h"
#include "k1_keycodes.h"

static const hsv_t colors[] = {
    {0, 0, 255}, {0, 255, 255}, {85, 255, 255}, {170, 255, 255},
    {43, 255, 255}, {21, 255, 255}, {191, 255, 255},
};
static uint8_t color_index;

static bool is_off(void) {
    return !rgb_matrix_is_enabled() || rgb_matrix_get_val() == 0;
}

bool k1_green_active(void) {
    hsv_t hsv = rgb_matrix_get_hsv();
    return !is_off() && hsv.s && hsv.h >= 80 && hsv.h <= 90;
}

static void set_white(uint8_t value) {
    rgb_matrix_enable();
    rgb_matrix_sethsv(0, 0, value);
    rgb_matrix_mode(RGB_MATRIX_SOLID_COLOR);
}

bool k1_lighting_process(uint16_t keycode, keyrecord_t *record) {
    switch (keycode) {
        case RGB_CYCLE:
            if (record->event.pressed) {
                color_index = is_off() ? 0 : (color_index + 1) % ARRAY_SIZE(colors);
                rgb_matrix_enable();
                rgb_matrix_sethsv(colors[color_index].h, colors[color_index].s, colors[color_index].v);
                rgb_matrix_mode(RGB_MATRIX_SOLID_COLOR);
            }
            return false;
        case UG_TOGG:
        case QK_RGB_MATRIX_TOGGLE:
            if (record->event.pressed) {
                if (is_off()) set_white(RGB_MATRIX_MAXIMUM_BRIGHTNESS);
                else rgb_matrix_disable();
            }
            return false;
        case UG_VALU:
        case UG_VALD:
            /* Brightness must not silently enable RGB beneath the Fn hints:
             * otherwise the next explicit toggle turns it off instead of on. */
            if (record->event.pressed && rgb_matrix_is_enabled()) {
                int value = is_off() ? 0 : rgb_matrix_get_val();
                value += keycode == UG_VALU ? RGB_MATRIX_VAL_STEP : -RGB_MATRIX_VAL_STEP;
                if (value < 0) value = 0;
                if (value > RGB_MATRIX_MAXIMUM_BRIGHTNESS) value = RGB_MATRIX_MAXIMUM_BRIGHTNESS;
                set_white(value);
                /* Zero brightness stays enabled so brightness-up can recover.
                 * Only an explicit off command disables brightness controls. */
            }
            return false;
        case QK_RGB_MATRIX_MODE_PREVIOUS:
        case QK_RGB_MATRIX_MODE_NEXT:
            if (record->event.pressed && is_off()) {
                set_white(RGB_MATRIX_MAXIMUM_BRIGHTNESS);
                return false;
            }
            return true;
        default:
            return true;
    }
}
