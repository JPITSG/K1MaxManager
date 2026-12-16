// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "timeouts.h"
#include "lighting.h"
#include "k1_keycodes.h"
#include "keychron_log.h"
#include "policy.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t now, layers, held;
static bool enabled, suspended, timeout, usb, caps, indicator, queue_empty = true;
static bool empty_battery;
static uint8_t retry, host = 1, state = WT_CONNECTED, mode, last_pair, last_connect;
static transport_t transport = TRANSPORT_BLUETOOTH;
static hsv_t hsv = {85,255,120};
static unsigned writes, printed, param_writes, connects;
static uint16_t map[4][MATRIX_ROWS][MATRIX_COLS];
static rgb_t pixels[87];
static module_param_t radio;
keymap_config_t keymap_config;
led_config_t g_led_config;

static solar_record timers;
static uint32_t rgb_timeout;
bool timeout_load(solar_record *out) { *out=timers; return true; }
void rgb_matrix_disable_timeout_set(uint32_t value) { rgb_timeout=value; }

uint32_t timer_read32(void) { return now; }
uint32_t timer_elapsed32(uint32_t then) { return now - then; }
bool layer_state_is(uint8_t layer) { return layers & (1U << layer); }
uint16_t keymap_key_to_keycode(uint8_t layer,keypos_t key) { return map[layer][key.row][key.col]; }
bool rgb_matrix_is_enabled(void) { return enabled; }
uint8_t rgb_matrix_get_val(void) { return hsv.v; }
hsv_t rgb_matrix_get_hsv(void) { return hsv; }
void rgb_matrix_enable(void) { enabled=true; ++writes; }
void rgb_matrix_disable(void) { enabled=false; ++writes; }
void rgb_matrix_mode(uint8_t value) { if (enabled) { mode=value; ++writes; } }
void rgb_matrix_sethsv(uint8_t h,uint8_t s,uint8_t v) { if (enabled) { hsv=(hsv_t){h,s,v}; ++writes; } }
void rgb_matrix_set_color(uint8_t i,uint8_t r,uint8_t g,uint8_t b) { assert(i<87); pixels[i]=(rgb_t){r,g,b}; }
void rgb_matrix_set_color_all(uint8_t r,uint8_t g,uint8_t b) { for (unsigned i=0;i<87;++i) rgb_matrix_set_color(i,r,g,b); }
bool rgb_matrix_get_suspend_state(void) { return suspended; }
bool rgb_matrix_timeouted(void) { return timeout; }
rgb_t hsv_to_rgb(hsv_t value) { return (rgb_t){value.v,value.v,value.v}; }
led_t host_keyboard_led_state(void) { return (led_t){caps}; }
transport_t get_transport(void) { return transport; }
void set_transport(transport_t value) { transport=value; }
bool usb_power_connected(void) { return usb; }
uint8_t wireless_get_host_index(void) { return host; }
uint8_t wireless_get_state(void) { return state; }
bool factory_reset_indicating(void) { return false; }
bool factory_backlight_test_active(void) { return false; }
bool indicator_is_running(void) { return indicator; }
bool report_buffer_is_empty(void) { return queue_empty; }
uint8_t report_buffer_get_retry(void) { return retry; }
void lpm_timer_reset(void) {}
// Host 0 is the boot fallback's request; nonzero hosts are explicit selections.
void wireless_connect_ex(uint8_t value,uint16_t timeout_value) { assert(!timeout_value); if (value) last_connect=value; else ++connects; }
// The throttled keypress path must not serve the boot fallback: the mode
// switch's own request has just armed that throttle on real hardware.
void wireless_connect(void) { assert(!"boot fallback used the throttled keypress reconnect"); }
void wireless_pairing_ex(uint8_t value,void *param) { (void)param; last_pair=value; }
void lkbt51_set_local_name(const char *name) { assert(!strcmp(name,PRODUCT)); }
void lkbt51_set_param(module_param_t *param) { radio=*param; ++param_writes; }
uint8_t battery_get_percentage(void) { return 42; }
bool battery_is_empty(void) { return empty_battery; }
bool gpio_read_pin(uint8_t pin) { return pin == P24G_MODE_SELECT_PIN; }
void wait_ms(uint16_t delay) { now+=delay; }
uint32_t matrix_get_row(uint8_t row) { return row == 0 ? held : 0; }
void send_char(char value) { assert(value); ++printed; }

extern bool process_record_keychron_wireless(uint16_t keycode,keyrecord_t *record);
extern void keychron_wireless_common_task(void);
extern void lkbt51_param_init(void);
extern void wireless_enter_disconnected_kb(uint8_t host,uint8_t reason);
extern void wireless_enter_reset_kb(uint8_t reason);

static void disconnect_test(const char *scenario) {
    transport = !strcmp(scenario,"boot-usb") ? TRANSPORT_USB :
                !strcmp(scenario,"boot-p24") ? TRANSPORT_P2P4 : TRANSPORT_BLUETOOTH;
    now = !strcmp(scenario,"late") ? 60000 : !strcmp(scenario,"boundary") ? 1000 : 999;
    bool at_boot = now < 1000;
    wireless_enter_disconnected_kb(1,0);
    assert(param_writes == (unsigned)at_boot);
    assert(connects == (unsigned)(at_boot && transport == TRANSPORT_BLUETOOTH));
    unsigned before = param_writes, requests = connects;
    now = 0; // The boot fallback stays consumed, even after timer wrap.
    wireless_enter_disconnected_kb(1,0);
    assert(param_writes == before && connects == requests);
    now = 120000;
    wireless_enter_reset_kb(0); // A real module reset always restores parameters.
    assert(param_writes == before + 1 && connects == requests);
}

static void lighting_test(void) {
    keyrecord_t press = {.event.pressed=true}, release = {.event.pressed=false};
    const uint16_t toggles[] = {UG_TOGG, QK_RGB_MATRIX_TOGGLE};
    const uint16_t brightness[] = {UG_VALU, UG_VALD};
    const uint8_t levels[] = {0, 120, 255};
    // RGB off -> repeated Fn+F6/F5 -> one Fn+bulb must turn it on.
    // Brightness presses must not change the saved color/mode or enable bit.
    for (unsigned t=0; t<ARRAY_SIZE(toggles); ++t) {
        for (unsigned v=0; v<ARRAY_SIZE(levels); ++v) {
            enabled=false; hsv=(hsv_t){85,255,levels[v]}; mode=5;
            hsv_t saved=hsv;
            unsigned before=writes;
            for (unsigned key=0; key<ARRAY_SIZE(brightness); ++key) {
                for (unsigned i=0; i<30; ++i) {
                    assert(!k1_lighting_process(brightness[key],&press));
                    assert(!enabled && !memcmp(&hsv,&saved,sizeof(hsv)) && mode==5 && writes==before);
                    assert(!k1_lighting_process(brightness[key],&release));
                    assert(!enabled && writes==before);
                }
            }
            assert(!k1_lighting_process(toggles[t],&press));
            assert(enabled && hsv.v==255 && hsv.s==0 && mode==RGB_MATRIX_SOLID_COLOR);
            before=writes;
            assert(!k1_lighting_process(toggles[t],&release));
            assert(enabled && writes==before);
            assert(!k1_lighting_process(toggles[t],&press));
            assert(!enabled);
        }
    }
    assert(!k1_lighting_process(UG_TOGG,&press)); assert(enabled && hsv.v==255);
    assert(!k1_lighting_process(UG_TOGG,&press)); assert(!enabled);
    unsigned before=writes;
    k1_lighting_process(UG_VALD,&release); assert(writes==before);
    for (unsigned i=0;i<30;++i) k1_lighting_process(UG_VALD,&press);
    assert(!enabled && hsv.v==255 && writes==before);
    k1_lighting_process(UG_TOGG,&press);
    for (unsigned i=0;i<30;++i) k1_lighting_process(UG_VALD,&press);
    assert(enabled && hsv.v==0); // Dimmed to zero can still be brightened.
    for (unsigned i=0;i<30;++i) k1_lighting_process(UG_VALU,&press);
    assert(enabled && hsv.v==255 && mode==RGB_MATRIX_SOLID_COLOR);
    k1_lighting_process(UG_TOGG,&press);
    k1_lighting_process(RGB_CYCLE,&press); assert(hsv.s==0);
    k1_lighting_process(RGB_CYCLE,&press); assert(hsv.h==0 && hsv.s==255);
}

static void overlay_test(void) {
    memset(&g_led_config,NO_LED,sizeof(g_led_config));
    g_led_config.matrix_co[3][0]=50;
    g_led_config.matrix_co[1][1]=17;
    g_led_config.matrix_co[1][4]=20;
    map[MAC_FN][1][1]=BT_HST1;
    map[MAC_FN][1][4]=P2P4G;
    map[WIN_FN][1][1]=BAT_LVL;
    enabled=false; now=0; layers=1U<<MAC_FN;
    k1_power_activity();
    unsigned before=writes;
    k1_hints_render(); assert(pixels[17].b==255 && pixels[20].g==0);
    transport=TRANSPORT_P2P4;
    k1_hints_render(); assert(pixels[17].b==0 && pixels[20].g==255);
    layers=1U<<WIN_FN;
    k1_hints_render(); assert(pixels[17].r==255 && pixels[17].g==128);
    map[WIN_FN][1][1]=NK_TOGG; // Live VIA edit, same layer and transport.
    keymap_config.nkro=false;
    k1_hints_render(); assert(pixels[17].r==255 && pixels[17].g==0);
    keymap_config.nkro=true;
    k1_hints_render(); assert(pixels[17].r==0 && pixels[17].g==255);
    assert(k1_rgb_effect(0)==K1_RGB_EFFECT_OVERLAY && !k1_power_idle());
    assert(!enabled && writes==before); // No saved RGB changes for hints.
    enabled=true;
    assert(k1_rgb_effect(5)==K1_RGB_EFFECT_OVERLAY); // Hints replace a running effect's frame.
    enabled=false;
    // Reported bug: Caps with RGB off lit every key in the saved (non-zero) color.
    layers=0; caps=true;
    assert(!enabled && hsv.v==255 && k1_rgb_effect(0)==K1_RGB_EFFECT_OVERLAY);
    memset(pixels,255,sizeof(pixels));
    effect_params_t params={0};
    assert(!k1_rgb_overlay_render(&params)); k1_hints_render();
    for (unsigned i=0;i<87;++i) {
        rgb_t expect = i==50 ? (rgb_t){0,255,0} : (rgb_t){0,0,0};
        assert(!memcmp(&pixels[i],&expect,sizeof(expect)));
    }
    k1_rgb_keypress();
    enabled=true; assert(k1_rgb_effect(5)==5); enabled=false; // Caps over a running effect keeps it.
    now=K1_OVERLAY_IDLE_MS;
    assert(!k1_overlay_active() && k1_rgb_effect(0)==0 && k1_power_idle());
    hsv.v=0; enabled=true; assert(k1_rgb_effect(5)==0); hsv.v=255; enabled=false; // Zero brightness is off.
    queue_empty=false; assert(!k1_power_idle()); queue_empty=true;
    retry=1; assert(!k1_power_idle()); retry=0;
    indicator=true; assert(k1_rgb_effect(0)==K1_RGB_EFFECT_OVERLAY && !k1_power_idle());
    k1_rgb_keypress();
    enabled=true; assert(k1_rgb_effect(5)==5); enabled=false; // Radio indication over a running effect.
    suspended=true; assert(k1_rgb_effect(0)==0); suspended=false; indicator=false;
    assert(k1_rgb_frame_interval()==33); usb=true; assert(k1_rgb_frame_interval()==16); usb=false;
    caps=false;
    enabled=true; empty_battery=true; transport=TRANSPORT_BLUETOOTH;
    unsigned unchanged=writes;
    assert(k1_rgb_effect(5)==0 && k1_power_idle());
    indicator=true; assert(k1_rgb_effect(5)==K1_RGB_EFFECT_OVERLAY && !k1_power_idle());
    indicator=false; transport=TRANSPORT_P2P4; assert(k1_rgb_effect(5)==0);
    transport=TRANSPORT_USB; assert(k1_rgb_effect(5)==5);
    assert(enabled && writes==unchanged);
    empty_battery=false; transport=TRANSPORT_BLUETOOTH;
}

static void disabled_hints_test(void) {
    const uint16_t inactive[] = {UG_NEXT, UG_PREV, UG_HUEU, UG_HUED, UG_SATU, UG_SATD, UG_VALU, UG_VALD};
    const uint16_t active[] = {UG_SPDU, UG_SPDD, RGB_CYCLE,
                              QK_RGB_MATRIX_MODE_PREVIOUS, QK_RGB_MATRIX_MODE_NEXT};
    const rgb_t black = {0,0,0}, orange = {255,128,0};
    layers = 1U << WIN_FN;
    unsigned before = writes;
    for (unsigned setting = 0; setting < 3; ++setting) {
        enabled = setting != 0;
        hsv.v = setting == 2 ? 0 : 255;
        for (unsigned i = 0; i < ARRAY_SIZE(inactive); ++i) {
            map[WIN_FN][1][1] = inactive[i];
            k1_hints_render();
            assert(!memcmp(&pixels[17],enabled ? &orange : &black,sizeof(rgb_t)));
        }
        for (unsigned i = 0; i < ARRAY_SIZE(active); ++i) {
            map[WIN_FN][1][1] = active[i];
            k1_hints_render();
            assert(!memcmp(&pixels[17],&orange,sizeof(rgb_t)));
        }
    }
    assert(writes == before);
    keyrecord_t press = {.event.pressed=true};
    for (unsigned i = 0; i < 2; ++i) {
        enabled = false;
        assert(!k1_lighting_process(i ? QK_RGB_MATRIX_MODE_NEXT : QK_RGB_MATRIX_MODE_PREVIOUS,&press));
        assert(enabled && hsv.v == 255 && mode == RGB_MATRIX_SOLID_COLOR);
    }
    layers = 0;
}

static void pairing_test(void) {
    timers=timeout_record(BT_MINUTES_DEFAULT,RGB_SECONDS_DEFAULT);
    lkbt51_param_init();
    assert(radio.connected_idle_timeout==43200 && radio.product_id==0x0A10 && radio.report_rate==90);
    assert(radio.rsvd1==0x24 && radio.rsvd2==0x48);
    assert((uint32_t)radio.connected_idle_timeout*2==K1_CONNECTION_SECONDS && K1_CONNECTION_SECONDS==86400);
    timers=timeout_record(7,15);
    lkbt51_param_init();
    assert(radio.connected_idle_timeout==210 && radio.rsvd1==0x24 && radio.rsvd2==0x48);
    unsigned before=param_writes;
    solar_record next=timeout_record(7,1);
    k1_apply_timeouts(&timers,&next);
    assert(param_writes==before && rgb_timeout==1000);
    timers=timeout_record(BT_MINUTES_MAX,1);
    k1_apply_timeouts(&next,&timers);
    assert(param_writes==before+1 && radio.connected_idle_timeout==65520);
    assert(radio.pairing_timeout==180 && radio.reconnect_timeout==5);
    transport=TRANSPORT_BLUETOOTH; now=0;
    keyrecord_t record={.event.pressed=true};
    process_record_keychron_wireless(BT_HST3,&record);
    assert(last_connect==3);
    now=2000; keychron_wireless_common_task(); assert(last_pair==3);
    record.event.pressed=false; process_record_keychron_wireless(BT_HST3,&record);
    record.event.pressed=true; process_record_keychron_wireless(BAT_LVL,&record);
    assert(bat_level_animiation_actived());
    now+=1600; bat_level_animiation_task(); bat_level_animiation_indicate();
    // Release must not restart the battery animation.
    record.event.pressed=false; process_record_keychron_wireless(BAT_LVL,&record);
    now+=10000; bat_level_animiation_task(); assert(!bat_level_animiation_actived());
    bat_level_animiation_start(255); now+=1600; bat_level_animiation_indicate();
    bat_level_animiation_stop();
}

static void diagnostics_test(void) {
    keychron_log_toggle(); assert(keychron_log_is_enabled());
    keychron_log("test:event");
    keychron_log_toggle(); assert(!keychron_log_is_enabled() && k1_diagnostics_busy());
    held=1; now+=20; k1_diagnostics_task(); assert(printed==0);
    held=0; k1_diagnostics_task(); assert(printed==1);
    k1_diagnostics_task(); assert(printed==1); // Rate-limited, never dumps a whole buffer.
    transport=TRANSPORT_USB; k1_diagnostics_task(); assert(!k1_diagnostics_busy());
}

int main(int argc, char **argv) {
    if (argc > 1) {
        disconnect_test(argv[1]);
        puts("boot-only disconnect initialization and reset recovery: PASS");
        return 0;
    }
    lighting_test(); overlay_test(); disabled_hints_test(); pairing_test(); diagnostics_test();
    puts("RGB persistence, live hints, sleep/report guards, radio parameters, diagnostics: PASS");
}
