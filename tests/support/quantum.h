// Host doubles for the QMK boundary. Production application code is compiled unchanged.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#define QMK_KEYBOARD_H "quantum.h"
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define MATRIX_ROWS 6
#define MATRIX_COLS 17
#define NO_LED 255
#define RGB_MATRIX_MAXIMUM_BRIGHTNESS 255
#define RGB_MATRIX_VAL_STEP 17
#define RGB_MATRIX_SOLID_COLOR 1
#define RGB_MATRIX_EFFECT_MAX 46
typedef struct { bool init; uint8_t iter; } effect_params_t;
#define SAFE_RANGE 0x7e40
#define P24G_INDEX 24
#define BT_MODE_SELECT_PIN 1
#define P24G_MODE_SELECT_PIN 2
#define PRODUCT "Keychron K1 Max"
#define PRODUCT_ID 0x0A10
#define BAT_LEVEL_LED_LIST {17,18,19,20,21,22,23,24,25,26}
enum { BT_HST1 = 100, BT_HST2, BT_HST3, P2P4G, BAT_LVL, NK_TOGG,
    UG_TOGG, UG_VALU, UG_VALD, UG_NEXT, UG_PREV, UG_HUEU, UG_HUED,
    UG_SATU, UG_SATD, UG_SPDU, UG_SPDD, QK_RGB_MATRIX_TOGGLE,
    QK_RGB_MATRIX_MODE_PREVIOUS, QK_RGB_MATRIX_MODE_NEXT };
typedef uint8_t transport_t;
enum { TRANSPORT_NONE=0, TRANSPORT_USB=1, TRANSPORT_BLUETOOTH=2, TRANSPORT_P2P4=4, TRANSPORT_WIRELESS=6 };
enum { WT_CONNECTED=1, WT_DISCONNECTED=2 };
typedef struct { uint8_t h,s,v; } hsv_t;
typedef struct { uint8_t r,g,b; } rgb_t;
typedef struct { struct { bool pressed; } event; } keyrecord_t;
typedef struct { uint8_t row,col; } keypos_t;
typedef struct { bool caps_lock; } led_t;
typedef struct { bool nkro; } keymap_config_t;
typedef struct { uint8_t matrix_co[MATRIX_ROWS][MATRIX_COLS]; } led_config_t;
extern keymap_config_t keymap_config;
extern led_config_t g_led_config;
typedef struct {
    uint8_t event_mode;
    uint16_t connected_idle_timeout;
    uint16_t pairing_timeout;
    uint8_t pairing_mode;
    uint16_t reconnect_timeout;
    uint8_t report_rate, rsvd1, rsvd2, vendor_id_source;
    uint16_t verndor_id, product_id;
} module_param_t;
uint32_t timer_read32(void);
uint32_t timer_elapsed32(uint32_t then);
bool layer_state_is(uint8_t layer);
uint16_t keymap_key_to_keycode(uint8_t layer, keypos_t key);
bool rgb_matrix_is_enabled(void);
uint8_t rgb_matrix_get_val(void);
hsv_t rgb_matrix_get_hsv(void);
void rgb_matrix_enable(void);
void rgb_matrix_disable(void);
void rgb_matrix_mode(uint8_t mode);
void rgb_matrix_sethsv(uint8_t h,uint8_t s,uint8_t v);
void rgb_matrix_set_color(uint8_t i,uint8_t r,uint8_t g,uint8_t b);
void rgb_matrix_set_color_all(uint8_t r,uint8_t g,uint8_t b);
bool rgb_matrix_get_suspend_state(void);
bool rgb_matrix_timeouted(void);
void rgb_matrix_disable_timeout_set(uint32_t value);
rgb_t hsv_to_rgb(hsv_t hsv);
led_t host_keyboard_led_state(void);
transport_t get_transport(void);
void set_transport(transport_t transport);
bool usb_power_connected(void);
uint8_t wireless_get_host_index(void);
uint8_t wireless_get_state(void);
bool factory_reset_indicating(void);
bool indicator_is_running(void);
bool report_buffer_is_empty(void);
uint8_t report_buffer_get_retry(void);
void lpm_timer_reset(void);
void bat_level_animiation_start(uint8_t value);
void bat_level_animiation_stop(void);
bool bat_level_animiation_actived(void);
void bat_level_animiation_indicate(void);
void bat_level_animiation_task(void);
void wireless_connect_ex(uint8_t host,uint16_t timeout);
void wireless_connect(void);
void wireless_pairing_ex(uint8_t host,void *param);
void lkbt51_set_local_name(const char *name);
void lkbt51_set_param(module_param_t *param);
uint8_t battery_get_percentage(void);
bool gpio_read_pin(uint8_t pin);
void wait_ms(uint16_t delay);
uint32_t matrix_get_row(uint8_t row);
void send_char(char value);
