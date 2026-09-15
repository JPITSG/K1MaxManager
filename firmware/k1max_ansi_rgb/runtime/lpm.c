/*/* Copyright 2022 ~ 2025 @ lokher (https://www.keychron.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/******************************************************************************
 *
 *  Filename:      lpm.c
 *
 *  Description:   Contains low power mode implementation
 *
 ******************************************************************************/

#include "quantum.h"
#if defined(PROTOCOL_CHIBIOS)
#    include <usb_main.h>
#endif
#include "debounce.h"
#include "wireless.h"
#include "indicator.h"
#include "lpm.h"
#include "transport.h"
#include "battery.h"
#include "report_buffer.h"
#include "keychron_common.h"
#include "keychron_log.h"

extern matrix_row_t matrix[MATRIX_ROWS];
extern matrix_row_t raw_matrix[MATRIX_ROWS];
extern wt_func_t    wireless_transport;
/* QMK custom-matrix lite's pin hook is not declared in quantum/matrix.h. */
extern void matrix_init_custom(void);

static uint32_t lpm_timer_buffer;
static bool     lpm_time_up = false;
#ifndef OPTICAL_SWITCH
static const matrix_row_t empty_matrix[MATRIX_ROWS] = {0};
#endif

static const pin_t pins_row[MATRIX_ROWS] = MATRIX_ROW_PINS;
static const pin_t pins_col[MATRIX_COLS] = MATRIX_COL_PINS;
static const pin_t wake_switches[] = {
    USB_POWER_SENSE_PIN, BT_MODE_SELECT_PIN, P24G_MODE_SELECT_PIN,
};
#ifdef DIP_SWITCH_PINS
static const pin_t wake_dips[] = DIP_SWITCH_PINS;
#endif
static bool switch_levels[ARRAY_SIZE(wake_switches)];
#ifdef DIP_SWITCH_PINS
static bool dip_levels[ARRAY_SIZE(wake_dips)];
#endif
static volatile bool radio_wake, input_wake;
static bool background_wake;
static bool wake_prepared;

static void radio_wake_cb(void *arg) { radio_wake = true; }
static void input_wake_cb(void *arg) { input_wake = true; }

static void enable_wake(pin_t pin, unsigned mode, palcallback_t callback) {
    /* Install the callback atomically with EXTI arming. An edge serviced
     * during STOP setup still counts after its hardware pending bit clears. */
    osalSysLock();
    palEnableLineEventI(pin, mode);
    palSetLineCallbackI(pin, callback, NULL);
    osalSysUnlock();
}

static void prepare_wake(void) {
    wake_prepared = true;
    radio_wake = input_wake = false;
    background_wake = false;
    for (unsigned i = 0; i < ARRAY_SIZE(wake_switches); ++i)
        switch_levels[i] = gpio_read_pin(wake_switches[i]);
#ifdef DIP_SWITCH_PINS
    for (unsigned i = 0; i < ARRAY_SIZE(wake_dips); ++i)
        dip_levels[i] = gpio_read_pin(wake_dips[i]);
#endif
}

static bool switches_changed(void) {
    if (!wake_prepared) return false;
    for (unsigned i = 0; i < ARRAY_SIZE(wake_switches); ++i)
        if (switch_levels[i] != gpio_read_pin(wake_switches[i])) return true;
    return false;
}

static bool dips_changed(void) {
#ifdef DIP_SWITCH_PINS
    /* The vendor parks the OS selector with a pull-down in STOP to avoid
     * pull-up current through its closed contact. It is not a STOP EXTI
     * source. Restore the normal bias before comparing its saved level. */
    for (unsigned i = 0; i < ARRAY_SIZE(wake_dips); ++i)
        gpio_set_pin_input_high(wake_dips[i]);
    wait_us(MATRIX_IO_DELAY);
    for (unsigned i = 0; i < ARRAY_SIZE(wake_dips); ++i)
        if (dip_levels[i] != gpio_read_pin(wake_dips[i])) return true;
#endif
    return false;
}

__attribute__((weak)) void select_all_cols(void) {
    for (uint8_t i = 0; i < MATRIX_COLS; i++) {
        if (pins_col[i] == NO_PIN) continue;

        gpio_set_pin_output_push_pull(pins_col[i]);
        gpio_write_pin_low(pins_col[i]);
    }
}

void lpm_init(void) {
#ifdef USB_POWER_SENSE_PIN
#    if (USB_POWER_CONNECTED_LEVEL == 0)
    gpio_set_pin_input_high(USB_POWER_SENSE_PIN);
#    else
    setPinInputLow(USB_POWER_SENSE_PIN);
#    endif
#endif
    lpm_timer_reset();
}

inline void lpm_timer_reset(void) {
    lpm_time_up      = false;
    lpm_timer_buffer = timer_read32();
}

void lpm_timer_stop(void) {
    lpm_time_up      = false;
    lpm_timer_buffer = 0;
}

static inline bool lpm_any_matrix_action(void) {
    return memcmp(matrix, empty_matrix, sizeof(empty_matrix)) ||
           memcmp(raw_matrix, empty_matrix, sizeof(empty_matrix));
}

/* Called with interrupts masked after all columns have been driven low.
 * An EXTI handler may already have consumed a key/radio edge during setup. */
bool lpm_wakeup_pending(void) {
    if (radio_wake || input_wake || lpm_any_matrix_action() || !gpio_read_pin(LKBT51_INT_INPUT_PIN)) return true;
    for (uint8_t row = 0; row < MATRIX_ROWS; row++) {
        if (pins_row[row] != NO_PIN && !gpio_read_pin(pins_row[row])) return true;
    }
    return switches_changed();
}

static bool radio_only_wake(void) {
    /* Unknown/spurious wakes, simultaneous key edges, and selector/USB
     * changes retain the full wake path and ordinary activity grace period. */
    if (!(radio_wake || !gpio_read_pin(LKBT51_INT_INPUT_PIN)) || input_wake ||
        lpm_any_matrix_action() || switches_changed()) return false;
    for (unsigned row = 0; row < MATRIX_ROWS; ++row)
        if (pins_row[row] != NO_PIN && !gpio_read_pin(pins_row[row])) return false;
    return true;
}

__attribute__((weak)) void matrix_enter_low_power(void) {
    /* Enable key matrix wake up */
    for (uint8_t x = 0; x < MATRIX_ROWS; x++) {
        if (pins_row[x] != NO_PIN) {
            enable_wake(pins_row[x], PAL_EVENT_MODE_BOTH_EDGES, input_wake_cb);
        }
    }

    select_all_cols();
}

__attribute__((weak)) void matrix_exit_low_power(void) {
    /* Disable all wake up pins */
    for (uint8_t x = 0; x < MATRIX_ROWS; x++) {
        if (pins_row[x] != NO_PIN) {
            palDisableLineEvent(pins_row[x]);
        }
    }
}

static void lpm_turn_off_backlight_and_led(void) {
    #ifdef RGB_MATRIX_ENABLE
    rgb_matrix_set_color_all(0, 0, 0);
    rgb_matrix_driver.flush();
    rgb_matrix_driver_shutdown();
#endif
#ifdef LED_MATRIX_ENABLE
    led_matrix_set_value_all(0);
    led_matrix_driver.flush();
    led_matrix_driver_shutdown();
#endif
#ifdef LED_NUM_LOCK_PIN
    gpio_write_pin(LED_NUM_LOCK_PIN, !LED_PIN_ON_STATE);
#endif
#ifdef LED_CAPS_LOCK_PIN
    gpio_write_pin(LED_CAPS_LOCK_PIN, !LED_PIN_ON_STATE);
#endif
#ifdef BAT_LOW_LED_PIN
    gpio_write_pin(BAT_LOW_LED_PIN, !BAT_LOW_LED_PIN_ON_STATE);
#endif
#ifdef BT_INDICATION_LED_PIN_LIST
    pin_t bt_led_pins[] = BT_INDICATION_LED_PIN_LIST;
    for (uint8_t i = 0; i < sizeof(bt_led_pins) / sizeof(pin_t); i++)
        gpio_write_pin(bt_led_pins[i], !BT_INDICATION_LED_ON_STATE);
#endif
}

/* Implement of entering low power mode and wakeup varies per mcu or platform */

__attribute__((weak)) void lpm_pre_enter_low_power(void) {}

__attribute__((weak)) void lpm_enter_low_power_kb(void) {}

__attribute__((weak)) void lpm_enter_low_power(void) {
    if (get_transport() == TRANSPORT_USB && !usb_power_connected()) {
        lpm_turn_off_backlight_and_led();
    }

    /* Usb unit is actived and running, stop and disconnect first */
    usbStop(&USBD1);
    usbDisconnectBus(&USBD1);

    /* Isolate USB to save power.*/
    // PWR->CR2 &= ~PWR_CR2_USV; /*PWR_CR2_USV is available on STM32L4x2xx and STM32L4x3xx devices only. */

#if (HAL_USE_SPI == TRUE)
    spiStop(&SPI_DRIVER);
    palSetLineMode(SPI_SCK_PIN, PAL_MODE_INPUT_PULLDOWN);
#ifdef SPI_MOSI_PIN
    palSetLineMode(SPI_MOSI_PIN, PAL_MODE_INPUT_PULLDOWN);
#endif
#ifdef SPI_MISO_PIN
    palSetLineMode(SPI_MISO_PIN, PAL_MODE_INPUT_PULLDOWN);
#endif
#endif

    enable_wake(LKBT51_INT_INPUT_PIN, PAL_EVENT_MODE_FALLING_EDGE, radio_wake_cb);
    for (unsigned i = 0; i < ARRAY_SIZE(wake_switches); ++i)
        enable_wake(wake_switches[i], PAL_EVENT_MODE_BOTH_EDGES, input_wake_cb);
    matrix_enter_low_power();

#if defined(DIP_SWITCH_PINS)
#    define NUMBER_OF_DIP_SWITCHES (sizeof(dip_switch_pad) / sizeof(pin_t))
    static pin_t dip_switch_pad[] = DIP_SWITCH_PINS;

    for (uint8_t i = 0; i < NUMBER_OF_DIP_SWITCHES; i++) {
        setPinInputLow(dip_switch_pad[i]);
    }
#endif
    battery_stop();
    lpm_enter_low_power_kb();
}

__attribute__((weak)) void lpm_post_enter_low_power(void) {}

__attribute__((weak)) void lpm_standby(pm_t mode) {}

__attribute__((weak)) void lpm_early_wakeup(void) {
    gpio_write_pin_low(LKBT51_INT_OUTPUT_PIN);
}

__attribute__((weak)) void lpm_wakeup_init(void) {}

__attribute__((weak)) void lpm_pre_wakeup(void) {
    gpio_write_pin_high(LKBT51_INT_OUTPUT_PIN);
}

__attribute__((weak)) void lpm_wakeup(void) {
    matrix_exit_low_power();
    palDisableLineEvent(LKBT51_INT_INPUT_PIN);
    for (unsigned i = 0; i < ARRAY_SIZE(wake_switches); ++i)
        palDisableLineEvent(wake_switches[i]);

    /* STOP retains SRAM/peripheral configuration. A radio-only resume needs
     * clocks and the isolated SPI/matrix pins restored, not a HAL reset that
     * restarts TIM2 and rebuilds debounce/USB state. */
    if (!background_wake) halInit();

#ifdef ENCODER_ENABLE
    encoder_cb_init();
#endif

    if (wireless_transport.init) wireless_transport.init(true);
    battery_resume();
#ifdef USB_POWER_SENSE_PIN

#    if defined(KEEP_USB_CONNECTION_IN_WIRELESS_MODE)
    if (usb_power_connected()
#        ifndef BT_MODE_SELECT_PIN
        && (get_transport() == TRANSPORT_USB)
#        endif
    ) {
        usb_event_queue_init();
        init_usb_driver(&USB_DRIVER);
    }
#    endif

#endif

#if defined(DIP_SWITCH_PINS)
    dip_switch_init();
    dip_switch_read(true);
#endif

    /* Call debounce_free() to avoiding memory leak of debounce_counters as debounce_init()
    invoked in matrix_init() alloc new memory to debounce_counters */
    if (background_wake) {
        matrix_init_custom();
    } else {
        debounce_free();
        matrix_init();
    }
}

__attribute__((weak)) void lpm_post_wakeup(void) {}

__attribute__((weak)) bool usb_power_connected(void) {
#ifdef USB_POWER_SENSE_PIN
    return gpio_read_pin(USB_POWER_SENSE_PIN) == USB_POWER_CONNECTED_LEVEL;
#else
    return true;
#endif
}

__attribute__((weak)) bool lpm_is_kb_idle(void) {
    return true;
}

__attribute__((weak)) bool lpm_set(pm_t mode) {
    return false;
}

bool allow_low_power_mode(pm_t mode) {
    /* Don't enter low power mode if attached to the host */
    if (mode > PM_SLEEP && usb_power_connected()) return false;

    if (!lpm_set(mode)) return false;

    return true;
}

void lpm_task(void) {

    if (!lpm_time_up && sync_timer_elapsed32(lpm_timer_buffer) > RUN_MODE_PROCESS_TIME) {
        lpm_time_up      = true;
        lpm_timer_buffer = 0;
    }

    if (usb_power_connected() && USBD1.state == USB_STOP) {
        usb_event_queue_init();
        init_usb_driver(&USB_DRIVER);
    }

    if ((get_transport() & TRANSPORT_WIRELESS) && lpm_time_up && !indicator_is_running() && lpm_is_kb_idle()) {
        if (
#ifdef LED_MATRIX_ENABLE
            (!led_matrix_is_enabled() ||
            (led_matrix_is_enabled() && led_matrix_is_driver_shutdown()))
#elif defined(RGB_MATRIX_ENABLE)
            rgb_matrix_is_driver_shutdown()
#else
            !bat_level_animiation_actived()
#endif
            && !lpm_any_matrix_action() && report_buffer_is_empty() && !report_buffer_get_retry() &&
            gpio_read_pin(LKBT51_INT_INPUT_PIN) && battery_can_sleep()) {

            if (allow_low_power_mode(LOW_POWER_MODE)) {
                keychron_log("lpm:enter low power");
                bool connected_bt = get_transport() == TRANSPORT_BLUETOOTH && wireless_get_state() == WT_CONNECTED;
                prepare_wake();
                lpm_pre_enter_low_power();
                lpm_enter_low_power();
                lpm_post_enter_low_power();

                lpm_standby(LOW_POWER_MODE);
                background_wake = connected_bt && radio_only_wake();
                lpm_early_wakeup();
                lpm_wakeup_init();
                lpm_pre_wakeup();
                if (dips_changed() || input_wake || switches_changed()) background_wake = false;
                lpm_wakeup();
                lpm_post_wakeup();
                wake_prepared = false;

                /* A confirmed radio-only wake preserves the expired user
                 * timer. The next complete main-loop pass scans keys and
                 * services radio/events/reports/RGB before checking STOP.
                 * Any real activity/state transition can reset it normally. */
                if (!background_wake) lpm_timer_reset();
                report_buffer_init();
                lpm_set(PM_RUN);
                keychron_log("lpm:exit low power");
            }
        }
    }
}
