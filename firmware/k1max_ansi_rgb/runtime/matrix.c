// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "atomic_util.h"
#include "scan_wait.h"

/* QMK custom-matrix lite retains its raw/cooked state, debounce and hooks.
 * This file changes only physical sampling on the K1 Max ANSI RGB board. */
_Static_assert(MATRIX_ROWS == 6 && MATRIX_COLS == 17 && DIODE_DIRECTION == ROW2COL,
               "K1 scanner requires the 6x17 ROW2COL matrix");
#ifdef MATRIX_UNSELECT_DRIVE_HIGH
#    error "K1 scanner preserves input/pull-up unselected columns"
#endif

static const pin_t row_pins[] = MATRIX_ROW_PINS;
static const pin_t col_pins[] = MATRIX_COL_PINS;
typedef struct {
    stm32_gpio_t *port;
    uint32_t mode_mask, output_mode, low_latch;
} scan_column_t;
static scan_column_t columns[MATRIX_COLS];

void matrix_init_custom(void) {
    for (unsigned i = 0; i < MATRIX_COLS; ++i) {
        pin_t pin = col_pins[i];
        unsigned pad = PAL_PAD(pin);
        columns[i] = (scan_column_t){PAL_PORT(pin), 3UL << (2 * pad), 1UL << (2 * pad), 1UL << (16 + pad)};
        /* Establish the same pull-up, push-pull type and speed as QMK's
         * normal scanner; each scan changes only direction and pull-up. */
        gpio_set_pin_input_high(pin);
    }
    for (unsigned i = 0; i < MATRIX_ROWS; ++i) gpio_set_pin_input_high(row_pins[i]);
}

static void select_column(const scan_column_t *col) {
    ATOMIC_BLOCK_RESTORESTATE {
        col->port->BSRR.W = col->low_latch;
        col->port->PUPDR &= ~col->mode_mask;
        col->port->MODER = (col->port->MODER & ~col->mode_mask) | col->output_mode;
    }
}

static void release_column(const scan_column_t *col) {
    ATOMIC_BLOCK_RESTORESTATE {
        col->port->MODER &= ~col->mode_mask;
        col->port->PUPDR = (col->port->PUPDR & ~col->mode_mask) | col->output_mode;
    }
}

bool matrix_scan_custom(matrix_row_t current_matrix[]) {
    matrix_row_t sampled[MATRIX_ROWS] = {0};
    bool timed = k1_scan_wait_begin();
    matrix_row_t bit = MATRIX_ROW_SHIFTER;
    for (unsigned col = 0; col < MATRIX_COLS; ++col, bit <<= 1) {
        select_column(&columns[col]);
        matrix_output_select_delay();
        /* Three port snapshots replace six individual GPIO accesses. Row
         * order is C12, D2, B3, B4, B5, B6, verified against keyboard.json. */
        uint32_t b = ~GPIOB->IDR, c = ~GPIOC->IDR, d = ~GPIOD->IDR;
        uint8_t pressed = ((c >> 12) & 1) | (((d >> 2) & 1) << 1) | (((b >> 3) & 15) << 2);
        release_column(&columns[col]);
        if (timed) k1_scan_wait_arm();
        /* Use part of the required row recovery interval for bookkeeping. */
        for (unsigned row = 0; row < MATRIX_ROWS; ++row) {
            if (pressed & (1U << row)) sampled[row] |= bit;
        }
        if (timed) k1_scan_wait_finish();
        else matrix_output_unselect_delay(col, pressed != 0);
    }
    if (timed) k1_scan_wait_end();
    bool changed = memcmp(current_matrix, sampled, sizeof(sampled)) != 0;
    if (changed) memcpy(current_matrix, sampled, sizeof(sampled));
    return changed;
}
