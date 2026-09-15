// SPDX-License-Identifier: GPL-2.0-or-later
#include "snled27351-spi.h"
#include "spi_master.h"
#include <assert.h>
#include <stdio.h>

const snled27351_led_t g_snled27351_leds[2] = {{0,0,1,2},{1,0,1,2}};
static unsigned transfers;
static bool fail;
static bool wake_low;
bool lkbt51_wake_pulse_active(void) { return wake_low; }
void lkbt51_wait_for_wake_pulse(void) { wake_low = false; }
bool spi_start(uint8_t pin,bool lsb,uint8_t mode,uint16_t divisor) { (void)pin;(void)lsb;(void)mode;(void)divisor;return true; }
void spi_stop(void) {}
void spi_init(void) {}
int spi_transmit(const uint8_t *data,uint16_t length) { (void)data;(void)length;++transfers;return fail ? -1 : 0; }
void gpio_set_pin_output_push_pull(uint8_t pin) { (void)pin; }
void gpio_write_pin_high(uint8_t pin) { (void)pin; }
void gpio_write_pin_low(uint8_t pin) { (void)pin; }

int main(void) {
    snled27351_init_drivers(); snled27351_flush();
    assert(snled27351_get_load_ratio() == 0);
    transfers=0;
    snled27351_set_color(0,10,20,30); snled27351_flush(); assert(transfers==2);
    float load = snled27351_get_load_ratio();
    assert(load > 0.039f && load < 0.04f);
    transfers=0;
    // Simulate a background effect followed by an overlay restoring the pixel.
    snled27351_set_color(0,0,0,0); snled27351_set_color(0,10,20,30);
    snled27351_flush(); assert(transfers==0);
    fail=true; snled27351_set_color(1,20,30,40); snled27351_flush(); assert(transfers==1);
    assert(snled27351_get_load_ratio() == load); // A failed write is not a displayed frame.
    fail=false; transfers=0; snled27351_flush(); assert(transfers==2); // Retry, not silently lost.
    transfers=0; snled27351_flush(); assert(transfers==0);
    snled27351_init(1); transfers=0; snled27351_flush(); assert(transfers==2); // Reset invalidates cache.
    load = snled27351_get_load_ratio();
    wake_low=true; transfers=0;
    snled27351_set_color(0,255,255,255);
    assert(snled27351_get_load_ratio() == load); // Partially rendered frame has no effect.
    snled27351_flush(); assert(transfers==0 && snled27351_get_load_ratio() == load);
    wake_low=false; snled27351_flush(); assert(transfers==2 && snled27351_get_load_ratio() > load);
    wake_low=true; transfers=0; snled27351_init(0);
    assert(!wake_low && transfers>0); // Configuration writes wait instead of being discarded.
    puts("LED unchanged-frame suppression, SPI failure retry, reset invalidation: PASS");
}
