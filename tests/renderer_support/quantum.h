// Host boundaries for the complete production RGB renderer and power policy.
#pragma once
#include "rgb_matrix.h"
#include "keycodes.h"
#define SAFE_RANGE 0x7E40
typedef struct { struct { bool pressed; } event; } keyrecord_t;
typedef struct { bool caps_lock; } led_t;
typedef uint8_t transport_t;
enum { TRANSPORT_NONE=0, TRANSPORT_USB=1, TRANSPORT_BLUETOOTH=2, TRANSPORT_P2P4=4, TRANSPORT_WIRELESS=6 };
uint32_t timer_read32(void);
uint32_t timer_elapsed32(uint32_t then);
transport_t get_transport(void);
bool usb_power_connected(void);
bool indicator_is_running(void);
bool bat_level_animiation_actived(void);
bool factory_reset_indicating(void);
bool report_buffer_is_empty(void);
uint8_t report_buffer_get_retry(void);
led_t host_keyboard_led_state(void);
void lpm_timer_reset(void);
bool test_render_chunk(effect_params_t *params, uint8_t effect);
