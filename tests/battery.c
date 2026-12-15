// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "battery.h"
#include "wireless.h"
#include "transport.h"
#include <assert.h>
#include <stdio.h>

static uint32_t now;
static bool usb, shutdown, indicator_enabled=true;
static transport_t transport=TRANSPORT_BLUETOOTH;
static wt_state_t state=WT_CONNECTED;
static float load = 1.0f;
static unsigned warnings, cutoffs, measurements, ticks;
static uint64_t wall_ms;
static unsigned rtc_reads;
int RTCD1;
void rtcGetTime(int *driver, RTCDateTime *time) {
    assert(driver == &RTCD1); ++rtc_reads;
    *time = (RTCDateTime){.year = 46, .month = 9, .day = 8 + wall_ms / 86400000,
                          .millisecond = wall_ms % 86400000};
}
static void sleep_ms(uint32_t ms) {
    battery_stop(); wall_ms += ms; battery_resume();
}
static float load_ratio(void) { return load; }
__typeof__(rgb_matrix_driver) rgb_matrix_driver = {.get_load_ratio=load_ratio};
bool rgb_matrix_is_driver_shutdown(void) { return shutdown; }
bool rgb_matrix_is_enabled(void) { return false; } // Overlays can still draw.
bool indicator_is_enabled(void) { return indicator_enabled; }
void indicator_battery_low_enable(bool enable) { if(enable) ++warnings; }
void wireless_low_battery_shutdown(void) { ++cutoffs; }
transport_t get_transport(void) { return transport; }
wt_state_t wireless_get_state(void) { return state; }
bool usb_power_connected(void) { return usb; }
bool gpio_read_pin(uint8_t pin) { return true; }
void lkbt51_update_bat_state(uint8_t state) {}
void lkbt51_read_state_reg(uint8_t reg, uint8_t length) { assert(reg==5 && length==2); ++measurements; }
void palSetLineMode(uint8_t pin, unsigned mode) {}
uint32_t timer_read32(void) { ++ticks; return now; }
uint32_t timer_elapsed32(uint32_t then) { ++ticks; return now-then; }
uint32_t rtc_timer_read_ms(void) { assert(false); return 0; } // Polling must never touch the RTC.
uint32_t rtc_timer_elapsed_ms(uint32_t then) { assert(false); return 0; }
void rtc_timer_clear(void) { assert(false); }
static void poll(void) { now+=VOLTAGE_MEASURE_INTERVAL+1; battery_task(); }
static void sample(uint16_t value) { battery_set_voltage(value); poll(); }
int main(int argc, char **argv) {
    assert(argc==2);
    battery_init();
    if (!strcmp(argv[1],"fresh")) {
        assert(!battery_voltage_recent());
        now=UINT32_MAX-100;
        battery_set_voltage(4010);
        now+=3000;
        assert(battery_voltage_recent());
        now+=15000;
        assert(!battery_voltage_recent());
        battery_set_voltage(3850);
        sleep_ms(4000);
        assert(!battery_voltage_recent());
    } else if (!strcmp(argv[1],"empty")) {
        for (unsigned dip=0; dip<30; ++dip) {
            sample(3490);
            sample(3550);
            assert(!battery_is_empty());
        }
        for (unsigned i=0; i<10; ++i) sample(3490);
        sample(3520); // Inside hysteresis: retain the evidence.
        assert(!battery_is_empty());
        sample(3490);
        assert(battery_is_empty() && warnings==1);
        sample(3700); assert(battery_is_empty());
        usb=true; battery_task(); assert(!battery_is_empty());
    } else if (!strcmp(argv[1],"critical")) {
        for (unsigned i=0; i<30; ++i) {
            sample(3290);
            sample(3400);
        }
        assert(!battery_is_critical_low() && !cutoffs);
        for (unsigned i=0; i<21; ++i) sample(3290);
        assert(battery_is_critical_low() && cutoffs==1);
        sample(3700); assert(battery_is_critical_low());
        usb=true; battery_task(); assert(!battery_is_critical_low());
    } else if (!strcmp(argv[1],"missing")) {
        sample(3290);
        for(unsigned i=0;i<100;i++) poll(); // Queries receive no reply.
        assert(measurements==101 && !battery_is_empty() && !battery_is_critical_low());
        assert(battery_power_on_sample() && !warnings && !cutoffs);
        for(unsigned i=1;i<10;i++) sample(3290); // Identical but fresh replies count.
        assert(!battery_is_empty()); sample(3290);
        assert(battery_is_empty() && warnings==1);
        for(unsigned i=0;i<100;i++) poll();
        assert(!battery_is_critical_low() && !cutoffs);
        for(unsigned i=11;i<21;i++) sample(3290);
        assert(battery_is_critical_low() && cutoffs==1);
        usb=true;
        for(unsigned i=0;i<25;i++) sample(3290);
        assert(!battery_is_empty() && !battery_is_critical_low() && cutoffs==1);
        usb=false; for(unsigned i=0;i<100;i++) poll();
        assert(!battery_is_empty() && !battery_is_critical_low());
    } else if (!strcmp(argv[1],"startup")) {
        state=WT_DISCONNECTED;
        for(unsigned i=0;i<100;i++) poll();
        assert(battery_power_on_sample() && measurements==100);
        // Boot reinitialization and USB selection discard pending readings;
        // the separate STOP resume path below must preserve them.
        battery_set_voltage(3290); battery_init(); poll();
        transport=TRANSPORT_USB; battery_set_voltage(3290); poll(); transport=TRANSPORT_BLUETOOTH;
        for(unsigned i=0;i<14;i++) { sample(3800); poll(); assert(battery_power_on_sample()); }
        sample(3800); assert(!battery_power_on_sample());
        unsigned before=measurements; poll(); assert(measurements==before);
        assert(!warnings && !cutoffs);
    } else if (!strcmp(argv[1],"pacing")) {
        transport=TRANSPORT_USB;
        unsigned before=ticks;
        for(unsigned i=0;i<1000;i++) { now++; battery_task(); }
        assert(!measurements && ticks==before); // USB does not poll even the tick timer.
        transport=TRANSPORT_BLUETOOTH;
        battery_task(); assert(measurements==1); // First boot/wake request is promptly due.
        uint32_t started=now;
        for(unsigned i=0;i<3000;i++) { now++; battery_task(); }
        assert(measurements==1); now++; battery_task(); assert(measurements==2);
        indicator_enabled=false;
        now+=200; battery_task(); assert(measurements==2);
        now++; battery_task(); assert(measurements==3);
        // Wake with the tick about to wrap: no RTC or long delay is needed.
        now=UINT32_MAX-99; battery_init(); battery_task(); assert(measurements==4);
        now+=200; battery_task(); assert(measurements==4);
        now++; battery_task(); assert(measurements==5);
        assert(started==1000);
    } else if (!strcmp(argv[1],"resume")) {
        now = UINT32_MAX - 99; battery_init();
        for (unsigned i = 0; i < 15; ++i) sample(3800);
        assert(!battery_power_on_sample() && battery_can_sleep());
        unsigned before = measurements;
        battery_set_voltage(3800); // Keep this pending healthy reading over STOP.
        for (unsigned i = 0; i < 30; ++i) {
            sleep_ms(100); battery_task(); assert(measurements == before);
        }
        sleep_ms(1); battery_task(); assert(measurements == before + 1);
        assert(rtc_reads == 62); // Two reads per sleep, none in battery_task.
        before = measurements;
        sleep_ms(86400000); battery_task(); assert(measurements == before + 1);
        // A healthy pending reply may wait; a low one must finish evaluation
        // before STOP, without rapid callbacks advancing protection counters.
        battery_set_voltage(3290); battery_task();
        for (unsigned i = 0; i < 100; ++i) { battery_set_voltage(3290); now++; battery_task(); }
        assert(!battery_can_sleep() && !battery_is_empty());
        now += VOLTAGE_MEASURE_INTERVAL; battery_task(); assert(battery_can_sleep());
        for (unsigned i = 0; i < 8; ++i) {
            sleep_ms(VOLTAGE_MEASURE_INTERVAL + 1); battery_set_voltage(3290); battery_task();
        }
        assert(!battery_is_empty());
        sleep_ms(VOLTAGE_MEASURE_INTERVAL + 1); battery_set_voltage(3290); battery_task();
        assert(battery_is_empty() && warnings == 1);
        for (unsigned i = 0; i < 100; ++i) { sleep_ms(5000); battery_task(); }
        assert(!battery_is_critical_low() && cutoffs == 0); // Missing replies never count.
        // Midnight, date rollover and a backwards RTC correction all make
        // an old query due; none count a previously consumed sample twice.
        wall_ms = 2 * 86400000 - 2; before = measurements;
        sleep_ms(5); battery_task(); assert(measurements == before + 1);
        battery_stop(); wall_ms -= 1000; battery_resume(); battery_task();
        assert(measurements == before + 2 && cutoffs == 0);
        state = WT_DISCONNECTED; battery_set_voltage(3290);
        assert(battery_can_sleep()); // Inactive protection cannot deadlock STOP.
    } else if (!strcmp(argv[1],"trim")) {
        uint16_t base=1700UL*(560+499)/499;
        battery_calculate_voltage(true,1700); assert(battery_get_voltage()==base+60);
        load=0.5f; battery_calculate_voltage(true,1700); assert(battery_get_voltage()==base+30);
        shutdown=true; battery_calculate_voltage(true,1700); assert(battery_get_voltage()==base);
    } else assert(false);
    puts("fresh battery samples, missing replies/startup, dip recovery, latches and displayed RGB trim: PASS");
}
