// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "timeouts.h"
static unsigned seconds=RGB_SECONDS_DEFAULT;
bool timeout_load(solar_record *out) { *out=timeout_record(30,seconds); return true; }
#include "indicator.h"
#include "transport.h"
#include "lighting.h"
#include "k1_keycodes.h"
#include "bat_level_animation.h"
#include <assert.h>
#include <stdio.h>

static uint32_t now, timeout, timeout_resets;
static bool enabled = true, critical, empty, fn, caps, factory, user_allowed = true;
static unsigned saved_writes, user_calls;
static hsv_t hsv = {0,255,120};
static transport_t transport = TRANSPORT_BLUETOOTH;
static uint8_t host = 1;
static bool pins[3];
static rgb_t pixels[RGB_MATRIX_LED_COUNT];
keymap_config_t keymap_config;
led_config_t g_led_config;
extern bool rgb_matrix_indicators_kb(void);

uint32_t timer_read32(void) { return now; }
uint32_t timer_elapsed32(uint32_t then) { return now - then; }
uint32_t rtc_timer_read_ms(void) { return now % 86400000UL; }
void gpio_set_pin_output_push_pull(pin_t pin) { assert(pin < ARRAY_SIZE(pins)); }
void gpio_write_pin(pin_t pin, bool value) { assert(pin < ARRAY_SIZE(pins)); pins[pin] = value; }
transport_t get_transport(void) { return transport; }
uint8_t wireless_get_host_index(void) { return host; }
wt_state_t wireless_get_state(void) { return WT_CONNECTED; }
bool battery_is_critical_low(void) { return critical; }
bool battery_is_empty(void) { return empty; }
void lpm_timer_reset(void) {}
void k1_power_activity(void) {}
bool layer_state_is(uint8_t layer) { return fn && layer == WIN_FN; }
uint16_t keymap_key_to_keycode(uint8_t layer, keypos_t key) {
    if (key.row == 1 && key.col == 1) return BAT_LVL;
    if (key.row == 1 && key.col == 2) return BT_HST1;
    return KC_NO;
}
bool rgb_matrix_is_enabled(void) { return enabled; }
uint8_t rgb_matrix_get_val(void) { return hsv.v; }
hsv_t rgb_matrix_get_hsv(void) { return hsv; }
void rgb_matrix_enable(void) { enabled = true; ++saved_writes; }
void rgb_matrix_disable(void) { enabled = false; ++saved_writes; }
void rgb_matrix_mode(uint8_t mode) { if (enabled) ++saved_writes; }
void rgb_matrix_sethsv(uint8_t h, uint8_t s, uint8_t v) {
    if (enabled) { hsv = (hsv_t){h,s,v}; ++saved_writes; }
}
void rgb_matrix_set_color(uint8_t i, uint8_t r, uint8_t g, uint8_t b) {
    assert(i < ARRAY_SIZE(pixels)); pixels[i] = (rgb_t){r,g,b};
}
void rgb_matrix_set_color_all(uint8_t r, uint8_t g, uint8_t b) {
    for (unsigned i = 0; i < ARRAY_SIZE(pixels); ++i) rgb_matrix_set_color(i,r,g,b);
}
void rgb_matrix_disable_timeout_set(uint32_t value) { timeout = value; }
void rgb_matrix_disable_time_reset(void) { ++timeout_resets; }
rgb_t hsv_to_rgb(hsv_t value) { return (rgb_t){value.v,0,0}; }
led_t host_keyboard_led_state(void) { return (led_t){caps}; }
bool led_update_user(led_t value) { return true; }
void led_update_ports(led_t value) {}
bool keychron_log_is_enabled(void) { return false; }
bool factory_reset_indicating(void) { return factory; }
bool factory_test_indicator(void) {
    if (factory) rgb_matrix_set_color_all(255,0,0);
    return !factory;
}
bool process_record_user(uint16_t keycode, keyrecord_t *record) { return true; }
bool process_record_wireless(uint16_t keycode, keyrecord_t *record) { return true; }
bool process_record_factory_test(uint16_t keycode, keyrecord_t *record) { return true; }
void factory_test_task(void) {}
void wireless_tasks(void) {}
void keychron_common_task(void) {}
bool rgb_matrix_indicators_user(void) { ++user_calls; return user_allowed; }

static void expect_pixel(uint8_t index, uint8_t r, uint8_t g, uint8_t b) {
    rgb_t expected = {r,g,b};
    assert(!memcmp(&pixels[index], &expected, sizeof(expected)));
}

static void expect_all(uint8_t r, uint8_t g, uint8_t b) {
    for (uint8_t i = 0; i < ARRAY_SIZE(pixels); ++i) expect_pixel(i,r,g,b);
}

static void render(void) {
    unsigned before = user_calls;
    assert(rgb_matrix_indicators_kb());
    assert(user_calls == before + 1);
    assert(saved_writes == 0);
}

static void overlay_test(void) {
    memset(&g_led_config, NO_LED, sizeof(g_led_config));
    g_led_config.matrix_co[1][1] = 30; // Battery hint outside the radio LEDs.
    g_led_config.matrix_co[1][2] = 17;
    g_led_config.matrix_co[3][0] = 50;
    indicator_init();
    indicator_set(WT_CONNECTED,1);
    for (unsigned setting = 0; setting < 2; ++setting) {
        enabled = setting;
        fn = true;
        render();
        expect_pixel(30,255,128,0);
        expect_pixel(17,0,0,255);
    }
    fn = false;
    render();
    expect_pixel(30,0,0,0);
    expect_pixel(17,0,0,255); // Radio highlight still works without Fn.
    caps = true;
    render();
    expect_pixel(50,0,255,0);
    caps = false;
    fn = true;
    indicator_set(WT_PARING,1);
    now += 1000;
    indicator_task();
    render();
    expect_pixel(30,255,128,0);
    empty = true;
    render();
    expect_pixel(30,255,128,0);
    critical = true;
    render();
    expect_all(0,0,0);
    factory = true;
    render();
    expect_all(255,0,0); // Factory indication retains final priority.
    factory = false;
    transport = TRANSPORT_USB;
    render();
    expect_pixel(30,255,128,0); // Critical-low masking is wireless-only.
    transport = TRANSPORT_BLUETOOTH;
    critical = empty = false;
    indicator_stop();
    bat_level_animiation_start(50);
    now += 300;
    bat_level_animiation_indicate();
    rgb_t expected[RGB_MATRIX_LED_COUNT];
    memcpy(expected,pixels,sizeof(expected));
    render();
    assert(!memcmp(expected,pixels,sizeof(expected))); // Hints preserve the animation.
    bat_level_animiation_stop();
    user_allowed = false;
    unsigned before = user_calls;
    assert(!rgb_matrix_indicators_kb() && user_calls == before + 1);
    assert(!memcmp(expected,pixels,sizeof(expected)));
    user_allowed = true;
    fn = false;
}

static void sleep_test(void) {
    const uint8_t hosts[] = {1,2,3,24};
    for (unsigned i = 0; i < ARRAY_SIZE(hosts); ++i) {
        seconds = (unsigned[]){60,1,3600,17}[i];
        host = hosts[i];
        transport = host == 24 ? TRANSPORT_P2P4 : TRANSPORT_BLUETOOTH;
        indicator_set(WT_RECONNECTING,host);
        indicator_set(WT_CONNECTED,host);
        assert(timeout == seconds * 1000UL);
        assert(!timeout_resets); // Link events must never count as keyboard input.
        indicator_init(); // Returning from USB to the same host must restore the timeout.
        timeout = RGB_MATRIX_TIMEOUT_INFINITE;
        indicator_set(WT_CONNECTED,host);
        assert(timeout == seconds * 1000UL && !timeout_resets);
        indicator_stop(); // Simulate an expired connection indication.
        assert(!indicator_is_running());
        unsigned before = timeout_resets;
        indicator_set(WT_SUSPEND,0); // Exact host value sent by the radio sleep handler.
        assert(timeout == 1000 && timeout_resets == before);
        assert(!indicator_is_running());
        assert(pins[A8] && pins[C9]);
        indicator_set(WT_DISCONNECTED,0); // Module-reset disconnect after sleep is ignored.
        assert(timeout == 1000 && timeout_resets == before);
        indicator_set(WT_CONNECTED,host);
        assert(indicator_is_running()); // Same host must show a fresh connection indication.
        assert(timeout == seconds * 1000UL);
        indicator_set(WT_DISCONNECTED,0); // Hostless disconnect from connected is also safe.
        assert(timeout == 1000 && !indicator_is_running());
        assert(pins[A8] && pins[C9]);
        indicator_set(WT_PARING,host);
        factory = true;
        indicator_set(WT_SUSPEND,0);
        assert(timeout == 3000); // Factory reset retains the longer grace period.
        factory = false;
    }
    const uint8_t invalid[] = {0,4,23,25,255};
    unsigned before = timeout_resets;
    for (unsigned i = 0; i < ARRAY_SIZE(invalid); ++i) {
        indicator_set(WT_CONNECTED,invalid[i]);
        indicator_set(WT_PARING,invalid[i]);
    }
    assert(timeout_resets == before && !indicator_is_running());
    transport = TRANSPORT_USB;
    indicator_set(WT_CONNECTED,1);
    indicator_set(WT_SUSPEND,0);
    assert(timeout_resets == before);
}

static void low_battery_clock_test(void) {
    transport = TRANSPORT_BLUETOOTH;
    indicator_stop();
    const uint32_t starts[] = {0, 86400000UL - 1000};
    for (unsigned i = 0; i < ARRAY_SIZE(starts); i++) {
        indicator_battery_low_enable(false);
        now = starts[i];
        indicator_battery_low_enable(true);
        assert(indicator_is_running());
        for (unsigned blink = 0; blink < 14; blink++) {
            now += 1001;
            indicator_task();
            indicator_battery_low_enable(true);
        }
        assert(!indicator_is_running() && !pins[B12]);
        now = starts[i] + LOW_BAT_LED_TRIG_INTERVAL - 1;
        indicator_battery_low_enable(true);
        assert(!indicator_is_running());
        now++;
        indicator_battery_low_enable(true);
        assert(indicator_is_running());
    }
    indicator_battery_low_enable(false);
}

int main(void) {
    _Static_assert(FN_LOGGING == 0x7e40 && RGB_CYCLE == 0x7e41, "Documented VIA keycodes");
    overlay_test();
    sleep_test();
    low_battery_clock_test();
    puts("hint priority, battery/factory overlays, hostless sleep/disconnect and reconnect: PASS");
}
