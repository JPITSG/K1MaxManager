// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "ch.h"
#include "idle.h"
#include "lighting.h"
#include "wireless.h"
#include "lkbt51.h"
#include "report_buffer.h"
#include "transport.h"
#include "lpm.h"

/* This path deliberately uses shallow, tickless thread sleep. Peripheral
 * clocks and QMK time keep running; the existing one-second STOP gate is
 * independent. A key/INT edge makes the main thread runnable immediately. */
#if CH_CFG_ST_RESOLUTION != 32 || CH_CFG_ST_FREQUENCY % 1000 != 0
#    error "K1 idle requires the board's 32-bit timer with integral ticks per ms"
#endif

static const pin_t rows[] = MATRIX_ROW_PINS;
static const pin_t cols[] = MATRIX_COL_PINS;
static const pin_t switches[] = {
    USB_POWER_SENSE_PIN, BT_MODE_SELECT_PIN, P24G_MODE_SELECT_PIN,
};
static const pin_t dips[] = DIP_SWITCH_PINS;
enum { SWITCH_COUNT = ARRAY_SIZE(switches) + ARRAY_SIZE(dips),
       WAKE_COUNT = ARRAY_SIZE(rows) + 1 + SWITCH_COUNT };

static pin_t switch_pin(unsigned i) {
    return i < ARRAY_SIZE(switches) ? switches[i] : dips[i - ARRAY_SIZE(switches)];
}

static pin_t wake_pin(unsigned i) {
    if (i < ARRAY_SIZE(rows)) return rows[i];
    if (i == ARRAY_SIZE(rows)) return LKBT51_INT_INPUT_PIN;
    return switch_pin(i - ARRAY_SIZE(rows) - 1);
}

static thread_reference_t idle_thread;
static bool wake_pending; /* Access only with the system locked. */
static uint32_t tick_deadline;

static void wake_cb(void *arg) {
    (void)arg;
    chSysLockFromISR();
    wake_pending = true;
    chThdResumeI(&idle_thread, MSG_OK);
    chSysUnlockFromISR();
}

void k1_idle_begin(void) {
    /* Anchor before tasks: never insert a fresh 1 ms delay after their work. */
    tick_deadline = k1_idle_next_tick();
}

static bool work_pending(void) {
    extern matrix_row_t raw_matrix[MATRIX_ROWS];
    if (get_transport() != TRANSPORT_BLUETOOTH || usb_power_connected() ||
        wireless_get_state() != WT_CONNECTED || k1_debounce_active() ||
        !report_buffer_is_empty() || report_buffer_get_retry() ||
        lkbt51_connect_pending() || lkbt51_io_pending() ||
        k1_diagnostics_busy() || k1_rgb_work_pending()) return true;

    /* An already-low row cannot reveal a second key on that row. Keep the
     * original unrestricted scanner for held keys, chords and debounce. */
    for (uint8_t i = 0; i < MATRIX_ROWS; ++i) {
        if (raw_matrix[i] || matrix_get_row(i)) return true;
    }
    return !gpio_read_pin(LKBT51_INT_INPUT_PIN);
}

static sysinterval_t time_left(void) {
    sysinterval_t left = tick_deadline - chVTGetSystemTimeX();
    /* Modular subtraction handles wrap. Past deadlines (including a timer
     * reset in STOP) are rejected, as are subminimum ChibiOS intervals. */
    if (left > CH_CFG_ST_FREQUENCY / 1000 || left <= CH_CFG_ST_TIMEDELTA) return TIME_IMMEDIATE;
    return left;
}

void k1_idle_task(void) {
    if (work_pending() || time_left() == TIME_IMMEDIATE) return;

    bool switch_levels[SWITCH_COUNT];
    for (unsigned i = 0; i < SWITCH_COUNT; ++i) switch_levels[i] = gpio_read_pin(switch_pin(i));

    chSysLock();
    /* Never take over another owner's EXTI configuration. STOP enables and
     * disables its own events before this main-loop hook can run. */
    for (unsigned i = 0; i < WAKE_COUNT; ++i) {
        if (palIsLineEventEnabledX(wake_pin(i))) {
            chSysUnlock();
            return;
        }
    }
    wake_pending = false;
    for (unsigned i = 0; i < WAKE_COUNT; ++i) {
        palEnableLineEventI(wake_pin(i), PAL_EVENT_MODE_BOTH_EDGES);
        palSetLineCallbackI(wake_pin(i), wake_cb, NULL);
    }
    /* The scanner leaves unselected columns as inputs with pull-ups. Preload
     * the low latch, then drive all columns for interrupt-based detection. */
    for (unsigned i = 0; i < ARRAY_SIZE(cols); ++i) {
        gpio_write_pin_low(cols[i]);
        gpio_set_pin_output_push_pull(cols[i]);
    }
    chSysUnlock();
    matrix_output_select_delay();

    chSysLock();
    /* An IRQ can have consumed its edge during setup. Remember the callback
     * and also re-read levels, including switches that changed before arming. */
    bool pending = wake_pending || !gpio_read_pin(LKBT51_INT_INPUT_PIN) || usb_power_connected();
    for (unsigned i = 0; i < ARRAY_SIZE(rows); ++i) pending |= !gpio_read_pin(rows[i]);
    for (unsigned i = 0; i < SWITCH_COUNT; ++i) pending |= switch_levels[i] != gpio_read_pin(switch_pin(i));
    sysinterval_t left = time_left();
    if (!pending && left != TIME_IMMEDIATE) {
        /* Atomically publish the thread reference and block. An edge after
         * the final read remains pending until ChibiOS unlocks in idle. */
        chThdSuspendTimeoutS(&idle_thread, left);
    }
    for (unsigned i = 0; i < WAKE_COUNT; ++i) palDisableLineEventI(wake_pin(i));
    for (unsigned i = 0; i < ARRAY_SIZE(cols); ++i) gpio_set_pin_input_high(cols[i]);
    chSysUnlock();
    /* Let rows recover before a different column is sampled. This uses the
     * same 10 us settling policy as the existing scanner, once per wake. */
    matrix_output_unselect_delay(0, false);
}
