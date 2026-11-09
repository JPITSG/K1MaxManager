/* Copyright 2023 ~ 2025 @ lokher (https://www.keychron.com)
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

#include "hal.h"

#if (HAL_USE_RTC)

#    include "rtc_timer.h"
#    include "time_math.h"

void rtc_timer_init(void) {
    rtc_timer_clear();
}

void rtc_timer_clear(void) {
    /* Midnight on a valid calendar date (Saturday 2000-01-01), not all zeros.
     * rtc_timer_read32() depends on the hardware's date rollover, and the RTC
     * defines none for month/day zero; weekday zero is a forbidden value.
     * Year zero keeps the HAL's calendar-initialization policy unchanged. */
    RTCDateTime tm = {.year = 0, .month = 1, .dayofweek = 6, .day = 1, .millisecond = 0};
    rtcSetTime(&RTCD1, &tm);
}

uint32_t rtc_timer_read_ms(void) {
    RTCDateTime tm;
    rtcGetTime(&RTCD1, &tm);

    return tm.millisecond;
}

uint32_t rtc_timer_elapsed_ms(uint32_t last) {
    return k1_rtc_elapsed(rtc_timer_read_ms(), last);
}

uint32_t rtc_timer_read32(void) {
    RTCDateTime tm;
    rtcGetTime(&RTCD1, &tm);

    /* Gregorian day count with March as month zero. Include the date so a
     * full day in STOP cannot look like zero elapsed time. The epoch is
     * immaterial: callers subtract unsigned timestamps, like timer_read32. */
    uint32_t year = tm.year + 1980U;
    year -= tm.month <= 2;
    uint32_t month = tm.month > 2 ? tm.month - 3 : tm.month + 9;
    uint32_t days = 365U * year + year / 4 - year / 100 + year / 400 +
                    (153U * month + 2) / 5 + tm.day;
    return days * 86400000UL + tm.millisecond;
}

#endif
