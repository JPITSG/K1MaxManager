#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "idle_board.h"
#include "config.h"
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define PAL_EVENT_MODE_BOTH_EDGES 3
typedef uint8_t pin_t;
typedef uint32_t matrix_row_t;
typedef struct { struct { bool pressed; } event; } keyrecord_t;
typedef struct { bool init; uint8_t iter; } effect_params_t;
typedef void (*palcallback_t)(void *);
bool gpio_read_pin(pin_t pin);
void gpio_write_pin_low(pin_t pin);
void gpio_set_pin_output_push_pull(pin_t pin);
void gpio_set_pin_input_high(pin_t pin);
bool palIsLineEventEnabledX(pin_t pin);
void palEnableLineEventI(pin_t pin, unsigned mode);
void palDisableLineEventI(pin_t pin);
void palSetLineCallbackI(pin_t pin, palcallback_t cb, void *arg);
matrix_row_t matrix_get_row(uint8_t row);
void matrix_output_select_delay(void);
void matrix_output_unselect_delay(uint8_t line, bool key_pressed);
