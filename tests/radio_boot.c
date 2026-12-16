// SPDX-License-Identifier: GPL-2.0-or-later
// Power-on in production order: the real mode-switch poll, transport selection,
// wireless state machine, board callbacks and SPI driver. Hardware is modeled.
#include "quantum.h"
#include "usb_main.h"
#include "lkbt51.h"
#include "wireless.h"
#include "report_buffer.h"
#include "transport.h"
#include <assert.h>
#include <stdio.h>

bool k1_remote_rgb(bool on) { assert(!"unexpected remote RGB command"); return false; }

static uint32_t now=20; // QMK and the LED driver have already initialized.
static bool selected, irq, bt_level=true, p24g_level=true;
static struct { uint8_t command, argument; } frames[32];
static unsigned frame_count;
static uint8_t received[68];
static RTCDateTime wall;
int RTCD1;
SPIDriver SPID1;
USBDriver USBD1={USB_STOP};
keymap_config_t keymap_config;
host_driver_t chibios_driver;
static host_driver_t *driver=&chibios_driver;
extern host_driver_t wireless_driver;

uint32_t timer_read32(void) { return now; }
uint32_t timer_elapsed32(uint32_t then) { return now-then; }
void wait_ms(uint16_t value) { now+=value; wall.millisecond+=value; }
void wait_us(uint16_t value) {}
void rtcGetTime(int *rtc, RTCDateTime *time) { assert(rtc==&RTCD1); *time=wall; }
void rtcSetTime(int *rtc, const RTCDateTime *time) { assert(rtc==&RTCD1); wall=*time; }
void gpio_set_pin_output_push_pull(uint8_t pin) {}
void gpio_set_pin_input_high(uint8_t pin) {}
void gpio_write_pin_low(uint8_t pin) {}
void gpio_write_pin_high(uint8_t pin) {}
void gpio_write_pin(uint8_t pin, bool value) {}
void palWriteLine(uint8_t pin, bool value) {}
void palSetLineMode(uint8_t pin, unsigned mode) {}
bool gpio_read_pin(uint8_t pin) {
    if(pin==BT_MODE_SELECT_PIN) return bt_level;
    if(pin==P24G_MODE_SELECT_PIN) return p24g_level;
    if(pin==USB_POWER_SENSE_PIN) return true;
    assert(pin==LKBT51_INT_INPUT_PIN);
    return !irq;
}
// As in ChibiOS, only a started driver has a configuration to select with.
void spiInit(void) { SPID1.state=SPI_STOP; }
void spiStart(SPIDriver *spi, const SPIConfig *config) { spi->state=SPI_READY; }
void spiStop(SPIDriver *spi) { spi->state=SPI_STOP; }
void spiSelect(SPIDriver *spi) { assert(spi->state==SPI_READY); selected=true; }
void spiUnselect(SPIDriver *spi) { assert(spi->state==SPI_READY); selected=false; }
void spiUnselectI(SPIDriver *spi) { selected=false; }
void spiSend(SPIDriver *spi, size_t length, const void *data) {
    const uint8_t *frame=data;
    assert(selected && length>10 && frame_count<ARRAY_SIZE(frames));
    frames[frame_count].command=frame[9]; frames[frame_count++].argument=frame[10];
}
void spiExchange(SPIDriver *spi, size_t length, const void *tx, void *rx) {
    assert(selected && length<=sizeof(received));
    memcpy(rx,received,length); irq=false;
}
void raw_hid_send(uint8_t *data, uint8_t length) {}
void battery_calculate_voltage(bool from_radio, uint16_t value) {}
bool battery_is_critical_low(void) { return false; }
bool battery_is_empty(void) { return false; }
uint8_t battery_get_percentage(void) { return 80; }
void battery_init(void) {}
void battery_task(void) {}
void indicator_init(void) {}
void indicator_stop(void) {}
void indicator_task(void) {}
void indicator_set(wt_state_t state, uint8_t host) {}
void indicator_battery_low_enable(bool value) {}
void lpm_init(void) {}
void lpm_task(void) {}
void lpm_timer_reset(void) {}
void lpm_timer_stop(void) {}
void clear_keyboard(void) {}
uint16_t eeconfig_read_keymap(void) { return 0; }
bool led_update_kb(led_t state) { return true; }
host_driver_t *host_get_driver(void) { return driver; }
void host_set_driver(host_driver_t *value) { driver=value; }
void k1_rgb_reinitialize_driver(void) { assert(!"The first transport selection must not reinitialize LEDs"); }
void k1_power_activity(void) {}
void k1_rgb_wait_for_key(void) {}
void rgb_matrix_disable_timeout_set(uint32_t timeout) {}
void rgb_matrix_disable_time_reset(void) {}
void keychron_log(const char *message) {}

static void radio_status(uint8_t mask, uint8_t state) {
    memset(received,0,sizeof(received));
    received[4]=0xAA; received[5]=mask; received[6]=state; received[7]=1;
    received[9]=0x74; received[10]=0x0E; received[12]=0x86;
    irq=true; wireless_task();
}
static void expect(const uint8_t *commands, unsigned count) {
    assert(frame_count==count);
    for(unsigned i=0;i<count;i++) assert(frames[i].command==commands[i]);
}
static unsigned connects(uint8_t host) {
    unsigned found=0;
    for(unsigned i=0;i<frame_count;i++) found+=frames[i].command==0x22 && frames[i].argument==host;
    return found;
}

int main(int argc, char **argv) {
    assert(argc==2);
    transport_t mode=!strcmp(argv[1],"bt") ? TRANSPORT_BLUETOOTH : !strcmp(argv[1],"p24") ? TRANSPORT_P2P4 : TRANSPORT_USB;
    assert(mode!=TRANSPORT_USB || !strcmp(argv[1],"usb"));
    bt_level=mode!=TRANSPORT_BLUETOOTH; p24g_level=mode!=TRANSPORT_P2P4; // Active-low selector.

    lkbt51_init(false); wireless_init();   // keyboard_post_init_kb()
    wireless_pre_task();                    // First housekeeping pass selects the transport.
    assert(get_transport()==mode && now<1000 && !selected);
    assert(driver==(mode==TRANSPORT_USB ? &chibios_driver : &wireless_driver));

    // Mode selection synchronizes the module, then asks for the remembered host.
    const uint8_t remembered=mode==TRANSPORT_BLUETOOTH ? 30 : P24G_INDEX;
    const uint8_t usb[]={0x23}, wireless[]={0x23,0x22};
    if(mode==TRANSPORT_USB) expect(usb,ARRAY_SIZE(usb));
    else { expect(wireless,ARRAY_SIZE(wireless)); assert(frames[1].argument==remembered); }

    // The module's power-on status arrives next: reset, disconnected, battery
    // and interval flags together. It is acknowledged and configured for the
    // reset and again for the boot-time disconnect, exactly as the vendor does.
    radio_status(0x1D,0x23);
    const uint8_t configured[]={0x23,0x22,0xA4,0x45,0x41,0x45,0x41,0x22};
    if(mode==TRANSPORT_BLUETOOTH) {
        // Only now is the module configured. The connection request must
        // follow that configuration even though the selector's own request
        // armed the keypress retry throttle a moment earlier.
        expect(configured,ARRAY_SIZE(configured));
        assert(frames[7].argument==0 && connects(30)==1 && connects(0)==1);
        assert(wireless_get_state()==WT_RECONNECTING);
        // The throttle itself is intact: typing cannot add requests.
        report_keyboard_t key={.keys={KC_A}};
        for(unsigned i=0;i<20;i++) { wait_ms(10); wireless_driver.send_keyboard(&key); wireless_task(); }
        assert(connects(30)+connects(0)==2);
        radio_status(1,0x22); radio_status(1,0x20);
        assert(wireless_get_state()==WT_CONNECTED && connects(30)+connects(0)==2);
        // The post-install reset occurs long after the boot-only path.
        extern void k1_radio_update_ended(void);
        wait_ms(60000);
        lkbt51_init(false);
        k1_radio_update_ended();
        radio_status(0x1D,0x23);
        wait_ms(11); wireless_task();
        wait_ms(310); wireless_task();
        assert(connects(0)==2 && wireless_get_state()==WT_RECONNECTING);
        radio_status(1,0x20);
        wait_ms(1200); wireless_task();
        assert(connects(0)==2 && wireless_get_state()==WT_CONNECTED);
    } else if(mode==TRANSPORT_P2P4) {
        expect(configured,ARRAY_SIZE(configured)-1);
        assert(connects(P24G_INDEX)==1 && connects(0)==0); // The receiver request stands alone.
    } else {
        const uint8_t wired[]={0x23,0xA4,0x45,0x41,0x45,0x41};
        expect(wired,ARRAY_SIZE(wired)); // Cable mode configures the module but never connects.
        assert(wireless_get_state()==WT_DISCONNECTED);
    }
    printf("Power-on through real mode poll/transport/state/board/SPI code: %s passed\n",argv[1]);
    return 0;
}
