// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "app/k1_keycodes.h"
#include "app/lighting.h"
#include "boot/confirm.h"
#include "app/ota.h"
#include "keychron_log.h"
#include "keychron_task.h"
#include "factory_test.h"
#include "lkbt51.h"
#include "wireless.h"
#include "transport.h"
#include "lpm.h"
#include "app/idle.h"
#include "keychron_common.h"

uint8_t k1_boot_slot(void) {
    return SCB->VTOR == K1_FACTORY ? 'A' : SCB->VTOR == K1_ALTERNATE ? 'B' : 0;
}

static uint32_t boot_time;
static bool boot_indicating;

bool dip_switch_update_kb(uint8_t index, bool active) {
    if (!index) default_layer_set(1UL << (active ? MAC_BASE : WIN_BASE));
    return dip_switch_update_user(index, active);
}

void keyboard_post_init_kb(void) {
    palSetLineMode(P24G_MODE_SELECT_PIN, PAL_MODE_INPUT);
    palSetLineMode(BT_MODE_SELECT_PIN, PAL_MODE_INPUT);
    lkbt51_init(false);
    wireless_init();
    boot_time = timer_read32();
    boot_indicating = true;
    k1_power_activity();
    keyboard_post_init_user();
}

bool keychron_task_kb(void) {
    ota_restart_task();
    if (boot_indicating) {
        bool on = timer_elapsed32(boot_time) < 3000;
        gpio_write_pin(LED_CAPS_LOCK_PIN, on || host_keyboard_led_state().caps_lock);
        gpio_write_pin(BAT_LOW_LED_PIN, on);
        if (get_transport() != TRANSPORT_P2P4) gpio_write_pin(C9, !on);
        if (get_transport() != TRANSPORT_BLUETOOTH) gpio_write_pin(A8, !on);
        boot_indicating = on;
        if (!on) k1_confirm_startup();
    }
    k1_diagnostics_task();
    return true;
}

bool process_record_keychron_kb(uint16_t keycode, keyrecord_t *record) {
    k1_power_activity();
    if (keycode == FN_LOGGING) {
        if (record->event.pressed) keychron_log_toggle();
        return false;
    }
    if (record->event.pressed) k1_diagnostics_cancel();
    return k1_lighting_process(keycode, record) && process_record_keychron_common(keycode, record);
}

bool lpm_is_kb_idle(void) {
    return !ota_restarting() && !boot_indicating && !is_siri_active && !k1_debounce_active() &&
           !factory_reset_indicating() && k1_power_idle();
}

void lpm_enter_low_power_kb(void) {
    gpio_write_pin(LED_CAPS_LOCK_PIN, !LED_PIN_ON_STATE);
}

void lpm_post_wakeup(void) {
    led_update_ports(host_keyboard_led_state());
}
