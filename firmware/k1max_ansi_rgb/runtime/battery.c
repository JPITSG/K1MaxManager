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

#include "quantum.h"
#include "wireless.h"
#include "battery.h"
#include "transport.h"
#include "lkbt51.h"
#include "lpm.h"
#include "indicator.h"
#include "analog.h"

#define BATTERY_EMPTY_COUNT 10
#define CRITICAL_LOW_COUNT 20
#define BATTERY_RECOVERY_MARGIN_MV 50

/* Battery voltage resistive voltage divider setting of MCU */
#ifndef RVD_R1
#    define RVD_R1 10 // Upper side resitor value (uint: KΩ)
#endif
#ifndef RVD_R2
#    define RVD_R2 10 // Lower side resitor value (uint: KΩ)
#endif

/* Battery voltage resistive voltage divider setting of Bluetooth */
#ifndef LKBT51_RVD_R1
#    define LKBT51_RVD_R1 560
#endif
#ifndef LKBT51_RVD_R2
#    define LKBT51_RVD_R2 499
#endif

#ifndef VOLTAGE_TRIM_LED_MATRIX
#    define VOLTAGE_TRIM_LED_MATRIX 30
#endif

#ifndef VOLTAGE_TRIM_RGB_MATRIX
#    define VOLTAGE_TRIM_RGB_MATRIX 60
#endif

static uint32_t bat_monitor_timer_buffer = 0;
static uint16_t voltage                  = FULL_VOLTAGE_VALUE;
static uint8_t  bat_empty                = 0;
static uint8_t  critical_low             = 0;
static uint8_t  bat_state;
static uint8_t  power_on_sample = 0;
static bool     voltage_sample_pending;
static uint32_t sample_timer;
static uint32_t voltage_time;
static bool voltage_known;
static uint32_t stopped_query_age, stopped_sample_age;
#if HAL_USE_RTC
static RTCDateTime stopped_at;
#endif

static void battery_init_pins(void) {
#if defined(BAT_CHARGING_PIN)
#    if (BAT_CHARGING_LEVEL == 0)
    palSetLineMode(BAT_CHARGING_PIN, PAL_MODE_INPUT_PULLUP);
#    else
    palSetLineMode(BAT_CHARGING_PIN, PAL_MODE_INPUT_PULLDOWN);
#    endif
#endif

#ifdef BAT_ADC_ENABLE_PIN
    palSetLineMode(BAT_ADC_ENABLE_PIN, PAL_MODE_OUTPUT_PUSHPULL);
    gpio_write_pin(BAT_ADC_ENABLE_PIN, 1);
#endif
#ifdef BAT_ADC_PIN
    palSetLineMode(BAT_ADC_PIN, PAL_MODE_INPUT_ANALOG);
#endif
}

void battery_init(void) {
    bat_state = BAT_NOT_CHARGING;
    voltage_known = false;
    voltage_sample_pending = false;
    /* Boot starts overdue. A STOP resume preserves the schedule instead. */
    sample_timer = bat_monitor_timer_buffer = timer_read32() - VOLTAGE_MEASURE_INTERVAL - 1;
    battery_init_pins();
}

static uint32_t capped_age(uint32_t age) {
    return age > VOLTAGE_MEASURE_INTERVAL ? VOLTAGE_MEASURE_INTERVAL + 1 : age;
}

void battery_stop(void) {
    stopped_query_age = capped_age(timer_elapsed32(bat_monitor_timer_buffer));
    stopped_sample_age = capped_age(timer_elapsed32(sample_timer));
#if HAL_USE_RTC
    rtcGetTime(&RTCD1, &stopped_at);
#endif
#if (HAL_USE_ADC)
#    ifdef BAT_ADC_ENABLE_PIN
    gpio_write_pin(BAT_ADC_ENABLE_PIN, 0);
#    endif
#    ifdef BAT_ADC_PIN
    palSetLineMode(BAT_ADC_PIN, PAL_MODE_INPUT_ANALOG);
    analog_stop(BAT_ADC_PIN);
#    endif
#endif
}

void battery_resume(void) {
    uint32_t slept = VOLTAGE_MEASURE_INTERVAL + 1;
#if HAL_USE_RTC
    RTCDateTime current;
    rtcGetTime(&RTCD1, &current);
    /* Only ages up to three seconds matter. A date change (including sleeps
     * of 24 hours or more) or a clock correction conservatively means due. */
    if (current.year == stopped_at.year && current.month == stopped_at.month &&
        current.day == stopped_at.day && current.millisecond >= stopped_at.millisecond) {
        slept = capped_age(current.millisecond - stopped_at.millisecond);
    }
#endif
    uint32_t now = timer_read32();
    if (slept > VOLTAGE_MEASURE_INTERVAL) voltage_known = false;
    else voltage_time -= slept;
    bat_monitor_timer_buffer = now - capped_age(stopped_query_age + slept);
    sample_timer = now - capped_age(stopped_sample_age + slept);
    /* Do not discard an unread sample or restart the startup counters. */
    battery_init_pins();
}

bool battery_can_sleep(void) {
    /* Healthy steady-state telemetry can wait for the next natural wake.
     * Finish startup/low-voltage evaluation at its existing sample cadence. */
    return (wireless_get_state() != WT_CONNECTED && !battery_power_on_sample()) ||
           !voltage_sample_pending || (!battery_power_on_sample() && voltage >= EMPTY_VOLTAGE_VALUE);
}

__attribute__((weak)) void battery_measure(void) {
    lkbt51_read_state_reg(0x05, 0x02);
}

/* Calculate the voltage */
__attribute__((weak)) void battery_calculate_voltage(bool vol_src_bt, uint16_t value) {
    uint16_t voltage;

    if (vol_src_bt)
        voltage = ((uint32_t)value) * (LKBT51_RVD_R1 + LKBT51_RVD_R2) / LKBT51_RVD_R2;
    else
        voltage = (uint32_t)value * 3300 / 1024 * (RVD_R1 + RVD_R2) / RVD_R2;

#ifdef LED_MATRIX_ENABLE
    if (led_matrix_is_enabled()) {
        /* We assumpt it is linear relationship*/
        uint32_t compensation = (VOLTAGE_TRIM_LED_MATRIX * led_matrix_driver.get_load_ratio());
        voltage += compensation;
    }
#endif
#ifdef RGB_MATRIX_ENABLE
    if (!rgb_matrix_is_driver_shutdown()) {

        /* We assumpt it is linear relationship*/
        uint32_t compensation = (VOLTAGE_TRIM_RGB_MATRIX * rgb_matrix_driver.get_load_ratio());
        voltage += compensation;
    }
#endif

    battery_set_voltage(voltage);
}

void battery_set_voltage(uint16_t value) {
    voltage = value;
    voltage_time = timer_read32();
    voltage_known = true;
    voltage_sample_pending = true;
}

bool battery_voltage_recent(void) {
    return voltage_known && timer_elapsed32(voltage_time) <= 5 * VOLTAGE_MEASURE_INTERVAL;
}

uint16_t battery_get_voltage(void) {
    return voltage;
}

uint8_t battery_get_percentage(void) {
    if (voltage > FULL_VOLTAGE_VALUE) return 100;

    if (voltage > EMPTY_VOLTAGE_VALUE) {
        return ((uint32_t)voltage - EMPTY_VOLTAGE_VALUE) * 80 / (FULL_VOLTAGE_VALUE - EMPTY_VOLTAGE_VALUE) + 20;
    }

    if (voltage > SHUTDOWN_VOLTAGE_VALUE) {
        return ((uint32_t)voltage - SHUTDOWN_VOLTAGE_VALUE) * 20 / (EMPTY_VOLTAGE_VALUE - SHUTDOWN_VOLTAGE_VALUE);
    } else
        return 0;
}

bool battery_is_empty(void) {
    return bat_empty > BATTERY_EMPTY_COUNT;
}

bool battery_is_critical_low(void) {
    return critical_low > CRITICAL_LOW_COUNT;
}

void battery_check_empty(void) {
    if (voltage < EMPTY_VOLTAGE_VALUE) {
        if (bat_empty <= BATTERY_EMPTY_COUNT) {
            if (++bat_empty > BATTERY_EMPTY_COUNT) {
                indicator_battery_low_enable(true);
                power_on_sample = VOLTAGE_POWER_ON_MEASURE_COUNT;
            }
        }
    } else if (voltage >= EMPTY_VOLTAGE_VALUE + BATTERY_RECOVERY_MARGIN_MV && !battery_is_empty()) {
        /* Separate load dips must not accumulate into a permanent latch. */
        bat_empty = 0;
    }
}

void battery_check_critical_low(void) {
    if (voltage < SHUTDOWN_VOLTAGE_VALUE) {
        if (critical_low <= CRITICAL_LOW_COUNT) {
            if (++critical_low > CRITICAL_LOW_COUNT) wireless_low_battery_shutdown();
        }
    } else if (critical_low <= CRITICAL_LOW_COUNT) {
        critical_low = 0;
    }
}

bool battery_power_on_sample(void) {
    return power_on_sample < VOLTAGE_POWER_ON_MEASURE_COUNT;
}

void battery_task(void) {
    if ((bat_empty || critical_low) && usb_power_connected()) {
        bat_empty    = false;
        critical_low = false;
        indicator_battery_low_enable(false);
    }
    if (!(get_transport() & TRANSPORT_WIRELESS)) {
        voltage_sample_pending = false;
        return;
    }
    if (wireless_get_state() == WT_CONNECTED || battery_power_on_sample()) {
        uint32_t interval = VOLTAGE_MEASURE_INTERVAL;
        if (battery_power_on_sample()
#if defined(LED_MATRIX_ENABLE) || defined(RGB_MATRIX_ENABLE)
            && !indicator_is_enabled()
#endif
        ) interval = BACKLIGHT_OFF_VOLTAGE_MEASURE_INTERVAL;

        /* Evaluate fresh replies without waiting for the next query. Pace
         * protection separately: unsolicited/burst replies cannot accelerate
         * the low-voltage counters, and missing replies never count. */
        if (voltage_sample_pending && timer_elapsed32(sample_timer) > interval) {
            voltage_sample_pending = false;
            sample_timer = timer_read32();
            if (power_on_sample < VOLTAGE_POWER_ON_MEASURE_COUNT) power_on_sample++;
            if (!usb_power_connected()) {
                battery_check_empty();
                battery_check_critical_low();
            }
        }
        uint32_t t = timer_elapsed32(bat_monitor_timer_buffer);
#if defined(BAT_CHARGING_PIN)
        if (usb_power_connected() && t > VOLTAGE_MEASURE_INTERVAL) {
            if (gpio_read_pin(BAT_CHARGING_PIN) == BAT_CHARGING_LEVEL)
                lkbt51_update_bat_state(BAT_CHARGING);
            else
                lkbt51_update_bat_state(BAT_FULL_CHARGED);
        }
#endif

        if (t > interval) {
            bat_monitor_timer_buffer = timer_read32();
            battery_measure();
        }
    }
}
