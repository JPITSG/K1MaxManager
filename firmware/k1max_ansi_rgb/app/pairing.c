// SPDX-License-Identifier: GPL-2.0-or-later
// LKBT51 parameter/wire protocol derived from Keychron's wireless common code.
#include "quantum.h"
#include "keychron_common.h"
#include "keychron_wireless_common.h"
#include "pairing_state.h"
#include "timeouts.h"
#include "lighting.h"
#include "lkbt51.h"
#include "wireless.h"
#include "transport.h"
#include "battery.h"
#include "bat_level_animation.h"
#include "lpm.h"
#include "keychron_log.h"

static k1_pairing_t pairing;
static bool first_disconnect = true;
static bool resume_radio, resume_configured;
static uint32_t resume_time;

// Local maintenance ends with a radio-only reset. Reconnect once after
// configuration even when the ordinary first-disconnect window has passed.
void k1_radio_update_ended(void) {
    resume_radio = true;
    resume_configured = false;
    resume_time = timer_read32();
}

void wireless_enter_connected_kb(uint8_t host) {
    (void)host;
    resume_radio = false;
}

enum { UNITS_PER_MINUTE = 60 / K1_RADIO_IDLE_UNIT_SECONDS };
_Static_assert(BT_MINUTES_MAX * UNITS_PER_MINUTE <= UINT16_MAX, "Radio timeout overflow");
_Static_assert(BT_MINUTES_DEFAULT * 60 == K1_CONNECTION_SECONDS &&
               RGB_SECONDS_DEFAULT * 1000 == K1_CONNECTED_RGB_IDLE_MS, "Timeout defaults differ");
_Static_assert(K1_CONNECTION_SECONDS % K1_RADIO_IDLE_UNIT_SECONDS == 0, "Radio timeout must use whole units");

bool process_record_keychron_wireless(uint16_t keycode, keyrecord_t *record) {
    uint8_t host = 0;
    transport_t transport = get_transport();
    if (keycode >= BT_HST1 && keycode <= BT_HST3 && transport == TRANSPORT_BLUETOOTH) host = keycode - BT_HST1 + 1;
    if (keycode == P2P4G && transport == TRANSPORT_P2P4) host = P24G_INDEX;
    if (!record->event.pressed) k1_pairing_release(&pairing, keycode);
    if (host && record->event.pressed) {
        k1_pairing_press(&pairing, timer_read32(), keycode, host, transport);
        if (transport == TRANSPORT_BLUETOOTH) wireless_connect_ex(host, 0);
    }
    if (keycode == BAT_LVL && record->event.pressed && (transport & TRANSPORT_WIRELESS) && !usb_power_connected())
        bat_level_animiation_start(battery_get_percentage());
    return true;
}

static void configure_radio(unsigned minutes) {
    module_param_t param = {
        .event_mode = 0x02,
        .connected_idle_timeout = minutes * UNITS_PER_MINUTE,
        .rsvd1 = K1_RADIO_IDLE_MARKER_1,
        .rsvd2 = K1_RADIO_IDLE_MARKER_2,
        .pairing_timeout = K1_PAIRING_SECONDS,
        .pairing_mode = 0,
        .reconnect_timeout = K1_RECONNECT_SECONDS,
        .report_rate = 90,
        .vendor_id_source = 1,
        .verndor_id = 0x3434,
        .product_id = PRODUCT_ID,
    };
    lkbt51_set_param(&param);
}

void lkbt51_param_init(void) {
    lkbt51_set_local_name(PRODUCT);
    wait_ms(3);
    solar_record timers;
    timeout_load(&timers);
    configure_radio(timeout_minutes(&timers));
}

// Called only on a connected Bluetooth save. Do not reconnect, reissue the
// name, restart the RGB input clock or wake a dark backlight.
void k1_apply_timeouts(const solar_record *before,const solar_record *after) {
    if (timeout_minutes(before)!=timeout_minutes(after)) configure_radio(timeout_minutes(after));
    if (timeout_seconds(before)!=timeout_seconds(after))
        rgb_matrix_disable_timeout_set(timeout_seconds(after)*1000UL);
}

static void resume_after_update(void) {
    resume_radio = false;
    if (get_transport() != TRANSPORT_BLUETOOTH) return;
    if (!resume_configured) lkbt51_param_init();
    wireless_connect_ex(0, 0);
}

void wireless_enter_reset_kb(uint8_t reason) {
    if (resume_radio) resume_configured = true;
    (void)reason;
    lkbt51_param_init();
}

void wireless_enter_disconnected_kb(uint8_t host, uint8_t reason) {
    (void)host;
    (void)reason;
    if (resume_radio) { resume_after_update(); return; }
    if (first_disconnect) {
        first_disconnect = false;
        /* Some modules announce disconnect instead of reset at boot. A later
         * link drop must not reconfigure the radio or force a reconnect. */
        if (timer_read32() < 1000) {
            lkbt51_param_init();
            /* The mode switch's own request always precedes this event and
             * has just armed the keypress retry throttle, which would drop a
             * throttled request here. Connect once the module is configured,
             * unconditionally, as the vendor firmware does. */
            if (get_transport() == TRANSPORT_BLUETOOTH) wireless_connect_ex(0, 0);
        }
    }
}

void keychron_wireless_common_task(void) {
    if (resume_radio && timer_elapsed32(resume_time) >= 800) resume_after_update();
    uint8_t host = k1_pairing_poll(&pairing, timer_read32(), get_transport());
    if (host) {
        keychron_log("wireless:pairing");
        wireless_pairing_ex(host, NULL);
    }
}

void wireless_pre_task(void) {
    static bool initialized;
    static uint8_t candidate;
    static uint8_t applied;
    static uint32_t changed;
    uint8_t pins = (gpio_read_pin(BT_MODE_SELECT_PIN) << 1) | gpio_read_pin(P24G_MODE_SELECT_PIN);
    if (!initialized || candidate != pins) {
        candidate = pins;
        changed = timer_read32();
    }
    if (!initialized || (applied != candidate && timer_elapsed32(changed) >= 100)) {
        initialized = true;
        applied = candidate;
        pairing.held = false;
        set_transport(applied == 1 ? TRANSPORT_BLUETOOTH : applied == 2 ? TRANSPORT_P2P4 : TRANSPORT_USB);
        k1_power_activity();
    }
}
