// QMK/hardware boundary for the production indicator and dispatcher tests.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "keycodes.h"
#include "config.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define PACKED __attribute__((packed))
#define SAFE_RANGE QK_USER
#define MATRIX_ROWS 6
#define MATRIX_COLS 17
#define NO_LED 255
#define RGB_MATRIX_MAXIMUM_BRIGHTNESS 255
#define RGB_MATRIX_VAL_STEP 17
#define RGB_MATRIX_SOLID_COLOR 1
#define RGB_MATRIX_EFFECT_MAX 46
#define RGB_MATRIX_TIMEOUT_INFINITE UINT32_MAX
// Only the indicator GPIOs are evaluated by this test.
enum { A8, C9, B12, A4, A5, A6, A7, A9, A10, A11, A12, B0, B1, B13, C4, H0, H1, B14 };
typedef uint8_t pin_t;
typedef struct { bool init; uint8_t iter; } effect_params_t;
typedef struct { struct { bool pressed; } event; } keyrecord_t;
typedef struct { uint8_t row, col; } keypos_t;
typedef union { uint8_t raw; struct { bool caps_lock : 1; }; } led_t;
typedef union { uint16_t raw; struct { bool nkro : 1; }; } keymap_config_t;
typedef struct { uint8_t h, s, v; } hsv_t;
typedef struct { uint8_t r, g, b; } rgb_t;
typedef struct { uint8_t matrix_co[MATRIX_ROWS][MATRIX_COLS]; } led_config_t;
extern keymap_config_t keymap_config;
extern led_config_t g_led_config;

uint32_t timer_read32(void);
uint32_t timer_elapsed32(uint32_t then);
void gpio_set_pin_output_push_pull(pin_t pin);
void gpio_write_pin(pin_t pin, bool value);
bool layer_state_is(uint8_t layer);
uint16_t keymap_key_to_keycode(uint8_t layer, keypos_t key);
bool rgb_matrix_is_enabled(void);
bool rgb_matrix_get_suspend_state(void);
bool rgb_matrix_timeouted(void);
uint8_t rgb_matrix_get_val(void);
hsv_t rgb_matrix_get_hsv(void);
void rgb_matrix_enable_noeeprom(void);
void rgb_matrix_disable_noeeprom(void);
void rgb_matrix_sethsv_noeeprom(uint16_t h, uint8_t s, uint8_t v);
void rgb_matrix_enable(void);
void rgb_matrix_disable(void);
void rgb_matrix_mode(uint8_t mode);
void rgb_matrix_sethsv(uint8_t h, uint8_t s, uint8_t v);
void rgb_matrix_set_color(uint8_t index, uint8_t r, uint8_t g, uint8_t b);
void rgb_matrix_set_color_all(uint8_t r, uint8_t g, uint8_t b);
void rgb_matrix_disable_timeout_set(uint32_t timeout);
void rgb_matrix_disable_time_reset(void);
bool rgb_matrix_driver_allow_shutdown(void);
rgb_t hsv_to_rgb(hsv_t hsv);
led_t host_keyboard_led_state(void);
bool led_update_user(led_t state);
void led_update_ports(led_t state);
bool process_record_user(uint16_t keycode, keyrecord_t *record);
bool rgb_matrix_indicators_user(void);

#ifdef K1_VENDOR_TEST
#    include "hal.h"
#    include "report.h"
#    include "host_driver.h"
#    define FALSE 0
#    define MO(layer) (0x5220 + (layer))
#    ifndef DEVICE_VER
#        define DEVICE_VER 0x0100
#    endif
typedef uint32_t matrix_row_t;
typedef uint32_t layer_state_t;
extern layer_state_t default_layer_state;
extern struct { void (*flush)(void); float (*get_load_ratio)(void); } rgb_matrix_driver;
bool rgb_matrix_is_driver_shutdown(void);
void rgb_matrix_driver_shutdown(void);
void rgb_matrix_init(void);
void clear_keyboard(void);
void eeconfig_init(void);
uint16_t eeconfig_read_keymap(void);
void default_layer_set(layer_state_t state);
void itoa(int value, char *str, int base);
bool led_update_kb(led_t state);
void wait_ms(uint16_t delay);
void wait_us(uint16_t delay);
void matrix_init(void);
void matrix_init_custom(void);
void dip_switch_init(void);
void dip_switch_read(bool forced);
void setPinInputLow(pin_t pin);
uint32_t sync_timer_elapsed32(uint32_t then);
host_driver_t *host_get_driver(void);
void host_set_driver(host_driver_t *driver);
void suspend_wakeup_init_quantum(void);
void suspend_power_down(void);
bool suspend_wakeup_condition(void);
void set_mods(uint8_t mods);
void del_mods(uint8_t mods);
void send_keyboard_report(void);
#endif
