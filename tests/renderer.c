// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "lighting.h"
#include "solar.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t now, activity;
static unsigned selections, renders, flushes, writes, inits;
static bool empty, overlay, driver_off, fn_held;
static rgb_t buffer[RGB_MATRIX_LED_COUNT], displayed[RGB_MATRIX_LED_COUNT];
led_config_t g_led_config;
uint32_t timer_read32(void) { return now; }
uint32_t timer_elapsed32(uint32_t then) { return now-then; }
uint32_t sync_timer_read32(void) { return now; }
uint32_t sync_timer_elapsed32(uint32_t then) { return now-then; }
uint32_t last_input_activity_elapsed(void) { return now-activity; }
void last_matrix_activity_trigger(void) { activity=now; }
bool is_keyboard_master(void) { return true; }
transport_t get_transport(void) { return TRANSPORT_BLUETOOTH; }
bool usb_power_connected(void) { return false; }
bool battery_is_critical_low(void) { return false; }
bool battery_is_empty(void) { ++selections; return empty; }
bool indicator_is_running(void) { return overlay; }
bool factory_reset_indicating(void) { return false; }
bool factory_backlight_test_active(void) { return false; }
bool bat_level_animiation_actived(void) { return false; }
bool k1_fn_active(void) { return fn_held; }
bool k1_diagnostics_busy(void) { return false; }
bool report_buffer_is_empty(void) { return true; }
uint8_t report_buffer_get_retry(void) { return 0; }
led_t host_keyboard_led_state(void) { return (led_t){0}; }
void lpm_timer_reset(void) {}
rgb_t hsv_to_rgb(hsv_t hsv) { return (rgb_t){hsv.v,hsv.v,hsv.v}; }
void eeconfig_init_rgb_matrix(void) {}
void eeconfig_flag_rgb_matrix(bool write) { if(write) ++writes; }
void eeconfig_flush_rgb_matrix(bool force) { if(force) ++writes; }

static void init(void) { ++inits; driver_off=false; }
static void set_color(int i,uint8_t r,uint8_t g,uint8_t b) {
    assert(i>=0 && i<RGB_MATRIX_LED_COUNT); buffer[i]=(rgb_t){r,g,b};
}
static void set_all(uint8_t r,uint8_t g,uint8_t b) {
    for(unsigned i=0;i<RGB_MATRIX_LED_COUNT;i++) set_color(i,r,g,b);
}
static void flush(void) { memcpy(displayed,buffer,sizeof(buffer)); ++flushes; }
static void shutdown(void) { driver_off=true; }
static void wake(void) { driver_off=false; }
const rgb_matrix_driver_t rgb_matrix_driver={.init=init,.set_color=set_color,.set_color_all=set_all,
    .flush=flush,.shutdown=shutdown,.exit_shutdown=wake};
bool test_render_chunk(effect_params_t *params, uint8_t effect) {
    ++renders;
    struct rgb_matrix_limits_t limits=rgb_matrix_get_limits(params->iter);
    for(unsigned i=limits.led_min_index;i<limits.led_max_index;i++) set_color(i,effect,0,0);
    return limits.led_max_index<RGB_MATRIX_LED_COUNT;
}
bool rgb_matrix_indicators_kb(void) {
    if(overlay) rgb_matrix_set_color(RGB_MATRIX_LED_COUNT-1,0,1,0);
    return true;
}
static void expect_all(uint8_t r) {
    for(unsigned i=0;i<RGB_MATRIX_LED_COUNT;i++) {
        rgb_t color={r,0,0}; assert(!memcmp(&displayed[i],&color,sizeof(color)));
    }
}
static void start_frame(void) {
    now+=40;
    assert(k1_rgb_work_pending()); // Frame deadline has arrived.
    rgb_matrix_task(); // SYNCING -> STARTING
    assert(k1_rgb_work_pending());
    rgb_matrix_task(); // Latch selection and reset render iteration.
    assert(k1_rgb_work_pending());
}
static void finish_frame(void) {
    for(unsigned i=0;i<5;i++) rgb_matrix_task(); // Up to 3 render chunks, flush, sync.
    assert(!k1_rgb_work_pending());
}
static void disabled_settings_test(void) {
    // Check the application doubles' contract against QMK's actual setters.
    rgb_matrix_disable_noeeprom();
    uint64_t saved=rgb_matrix_config.raw;
    unsigned before=writes;
    rgb_matrix_mode(RGB_MATRIX_TEST_B);
    rgb_matrix_step(); rgb_matrix_step_reverse();
    rgb_matrix_sethsv(42,123,50);
    rgb_matrix_increase_hue(); rgb_matrix_decrease_hue();
    rgb_matrix_increase_sat(); rgb_matrix_decrease_sat();
    assert(rgb_matrix_config.raw==saved && writes==before);
    rgb_matrix_set_speed(42);
    assert(!rgb_matrix_is_enabled() && rgb_matrix_get_speed()==42 && writes==before+1);
    rgb_matrix_enable_noeeprom();
    rgb_matrix_mode(RGB_MATRIX_TEST_B); rgb_matrix_sethsv(42,123,50);
    assert(rgb_matrix_get_mode()==RGB_MATRIX_TEST_B && writes==before+3);
    hsv_t color=rgb_matrix_get_hsv();
    assert(color.h==42 && color.s==123 && color.v==50);
}

static void brightness_toggle_test(void) {
    keyrecord_t press={.event.pressed=true}, release={.event.pressed=false};
    empty=overlay=false;
    for (unsigned i=0; i<RGB_MATRIX_LED_COUNT; ++i) g_led_config.flags[i]=LED_FLAG_ALL;
    // Execute real QMK setters, solid-color effect and frame transitions,
    // including releasing Fn and rendering frames between the two chords.
    for (unsigned release_fn=0; release_fn<2; ++release_fn) {
        rgb_matrix_disable(); fn_held=false;
        rgb_matrix_task(); finish_frame(); expect_all(0);
        uint64_t saved=rgb_matrix_config.raw;
        unsigned before=writes;
        fn_held=true;
        for (unsigned n=0; n<(release_fn ? 1U : 5U); ++n) {
            assert(!k1_lighting_process(UG_VALU,&press));
            assert(!k1_lighting_process(UG_VALU,&release));
            assert(rgb_matrix_config.raw==saved && writes==before);
            start_frame(); finish_frame(); expect_all(0);
        }
        if (release_fn) {
            fn_held=false; start_frame(); finish_frame(); expect_all(0);
        }
        fn_held=true;
        assert(!k1_lighting_process(UG_TOGG,&press));
        assert(!k1_lighting_process(UG_TOGG,&release));
        fn_held=false;
        rgb_matrix_task(); finish_frame();
        assert(rgb_matrix_is_enabled() && !driver_off);
        for (unsigned i=0; i<RGB_MATRIX_LED_COUNT; ++i)
            assert(displayed[i].r==255 && displayed[i].g==255 && displayed[i].b==255);
        for (unsigned n=0; n<30; ++n) k1_lighting_process(UG_VALD,&press);
        rgb_matrix_task(); finish_frame(); expect_all(0);
        assert(rgb_matrix_is_enabled() && rgb_matrix_get_val()==0);
        k1_lighting_process(UG_VALU,&press);
        rgb_matrix_task(); finish_frame();
        assert(rgb_matrix_is_enabled() && rgb_matrix_get_val()==RGB_MATRIX_VAL_STEP);
        assert(displayed[0].r==RGB_MATRIX_VAL_STEP && !driver_off);
    }
}
static void expect_dim(void) {
    for(unsigned i=0;i<RGB_MATRIX_LED_COUNT;i++)
        assert(displayed[i].r==17 && displayed[i].g==17 && displayed[i].b==17);
}
static void remote_test(void) {
    rgb_matrix_mode_noeeprom(RGB_MATRIX_SOLID_COLOR);
    rgb_matrix_sethsv_noeeprom(81,172,17);
    unsigned saved=writes;
    assert(k1_remote_rgb(false) && !rgb_matrix_is_enabled());
    rgb_matrix_task(); finish_frame(); expect_all(0);
    now+=62000;
    assert(rgb_matrix_timeouted());
    assert(k1_remote_rgb(true) && !rgb_matrix_timeouted());
    rgb_matrix_task(); finish_frame(); expect_dim();
    hsv_t hsv=rgb_matrix_get_hsv();
    assert(hsv.h==81 && hsv.s==172 && hsv.v==17);
    assert(rgb_matrix_get_mode()==RGB_MATRIX_SOLID_COLOR);
    now+=62000; start_frame(); finish_frame(); expect_all(0);
    assert(solar_rgb(true,false)==SOLAR_HELD && rgb_matrix_timeouted());
    assert(solar_rgb(true,true)==SOLAR_HELD && rgb_matrix_timeouted());
    assert(solar_rgb(false,false)==SOLAR_MANUAL && rgb_matrix_is_enabled());
    assert(writes==saved);
    assert(k1_remote_rgb(true)); // already enabled but timed out
    start_frame(); finish_frame(); expect_dim();
    rgb_matrix_sethsv_noeeprom(81,172,0);
    assert(k1_remote_rgb(true) && rgb_matrix_get_val()==RGB_MATRIX_MAXIMUM_BRIGHTNESS);
    assert(k1_remote_rgb(false));
    empty=true;
    assert(!k1_remote_rgb(true) && !rgb_matrix_is_enabled());
    empty=false;
    rgb_matrix_set_suspend_state(true);
    assert(!k1_remote_rgb(true));
    rgb_matrix_set_suspend_state(false);
    assert(writes==saved);
}

int main(void) {
    rgb_matrix_config=(rgb_config_t){.enable=1,.mode=RGB_MATRIX_TEST_A,.hsv={0,255,120},.flags=LED_FLAG_ALL};
    uint64_t saved=rgb_matrix_config.raw;
    rgb_matrix_init(); assert(inits==1);
    start_frame(); assert(selections==1);
    rgb_matrix_task(); assert(renders==1);
    assert(k1_rgb_work_pending()); // Never idle in a partially rendered frame.
    empty=true; // Battery state changes during a partially rendered frame.
    finish_frame();
    assert(selections==1 && renders==3 && flushes==1); expect_all(1);
    start_frame(); finish_frame(); expect_all(0);
    assert(selections==2 && renders==3 && driver_off && rgb_matrix_is_driver_shutdown());
    unsigned selected=selections, sent=flushes;
    for(unsigned i=0;i<1000;i++) rgb_matrix_task();
    assert(selections==selected && flushes==sent); // No policy/effect work between frames.
    start_frame(); finish_frame(); assert(flushes==sent && driver_off);
    overlay=true; start_frame(); finish_frame();
    assert(!driver_off && !rgb_matrix_is_driver_shutdown() && renders==3);
    for(unsigned i=0;i<RGB_MATRIX_LED_COUNT;i++) assert(displayed[i].r==0 && displayed[i].g==(i==RGB_MATRIX_LED_COUNT-1));
    overlay=false; start_frame(); finish_frame(); expect_all(0); assert(driver_off);

    // Suspend immediately clears any partially rendered frame, including one
    // whose last committed effect was NONE. Exercise start/render/flush phases.
    for(unsigned phase=0;phase<4;phase++) {
        empty=false; start_frame();
        for(unsigned i=0;i<phase;i++) rgb_matrix_task();
        selected=selections; sent=flushes;
        rgb_matrix_set_suspend_state(true);
        assert(flushes==sent+1 && driver_off); expect_all(0);
        for(unsigned i=0;i<10;i++) rgb_matrix_task();
        assert(selections==selected && flushes==sent+1); expect_all(0);
        rgb_matrix_set_suspend_state(false);
        empty=true; start_frame(); finish_frame(); expect_all(0);
    }
    empty=false; start_frame(); rgb_matrix_task();
    rgb_matrix_mode_noeeprom(RGB_MATRIX_TEST_B); // Explicit setting restarts a partial frame.
    rgb_matrix_task(); finish_frame(); expect_all(2);
    rgb_matrix_mode_noeeprom(RGB_MATRIX_TEST_A); rgb_matrix_task(); finish_frame();
    expect_all(1);
    // Immediate suspend must also work while waiting for the next frame.
    rgb_matrix_set_suspend_state(true); expect_all(0); assert(driver_off);
    rgb_matrix_set_suspend_state(false); start_frame(); finish_frame(); expect_all(1);
    k1_rgb_reinitialize_driver(); assert(inits==2 && !rgb_matrix_is_driver_shutdown());
    rgb_matrix_task(); finish_frame(); expect_all(1);
    assert(rgb_matrix_config.raw==saved && !writes);
    disabled_settings_test();
    brightness_toggle_test();
    remote_test();
    puts("complete renderer: frame effect latch, empty-battery shutdown/overlays, immediate suspend, reinit, disabled settings and Fn-release RGB toggle: PASS");
}
