// SPDX-License-Identifier: GPL-2.0-or-later
// Real wireless state, report queue and SPI driver; only hardware is modeled.
#include "quantum.h"
#include "lkbt51.h"
#include "wireless.h"
#include "report_buffer.h"
#include "transport.h"
#include <assert.h>
#include <stdio.h>

bool k1_remote_rgb(bool on) { assert(!"unexpected remote RGB command"); return false; }

static uint32_t now=4000;
static bool selected, irq, ready=true;
static unsigned sends;
static uint8_t sent[68], received[68];
SPIDriver SPID1;
keymap_config_t keymap_config;
extern host_driver_t wireless_driver;
extern void wireless_event_task(void);
extern report_buffer_t kb_rpt;

uint32_t timer_read32(void) { return now; }
uint32_t timer_elapsed32(uint32_t then) { return now-then; }
void wait_ms(uint16_t value) { now+=value; }
void wait_us(uint16_t value) {}
void gpio_set_pin_output_push_pull(uint8_t pin) {}
void gpio_set_pin_input_high(uint8_t pin) {}
void gpio_write_pin_low(uint8_t pin) {}
void gpio_write_pin_high(uint8_t pin) {}
void gpio_write_pin(uint8_t pin, bool value) {}
void palWriteLine(uint8_t pin, bool value) {}
void palSetLineMode(uint8_t pin, unsigned mode) {}
bool gpio_read_pin(uint8_t pin) {
    if(pin==USB_POWER_SENSE_PIN) return true;
    assert(pin==LKBT51_INT_INPUT_PIN);
    return !irq && !(selected && ready);
}
void spiInit(void) {}
void spiStart(SPIDriver *driver, const SPIConfig *config) { driver->state=SPI_READY; }
void spiStop(SPIDriver *driver) {}
void spiSelect(SPIDriver *driver) { selected=true; }
void spiUnselect(SPIDriver *driver) { selected=false; }
void spiUnselectI(SPIDriver *driver) { selected=false; }
void spiSend(SPIDriver *driver, size_t length, const void *data) {
    assert(selected && length<=sizeof(sent));
    memset(sent,0,sizeof(sent)); memcpy(sent,data,length); ++sends;
}
void spiExchange(SPIDriver *driver, size_t length, const void *tx, void *rx) {
    assert(selected && length<=sizeof(received));
    memcpy(rx,received,length); irq=false;
}
void raw_hid_send(uint8_t *data, uint8_t length) {}
void battery_calculate_voltage(bool from_radio, uint16_t value) {}
bool battery_is_critical_low(void) { return false; }
bool battery_is_empty(void) { return false; }
uint8_t battery_get_percentage(void) { return 80; }
void battery_init(void) {}
void indicator_init(void) {}
void indicator_set(wt_state_t state, uint8_t host) {}
void indicator_battery_low_enable(bool value) {}
void lpm_init(void) {}
void lpm_timer_reset(void) {}
void clear_keyboard(void) {}
uint16_t eeconfig_read_keymap(void) { return 0; }
bool led_update_kb(led_t state) { return true; }
transport_t get_transport(void) { return TRANSPORT_BLUETOOTH; }
bool rgb_matrix_is_enabled(void) { return false; }
uint8_t rgb_matrix_get_val(void) { return 0; }
void rgb_matrix_enable(void) {}
void rgb_matrix_disable(void) {}
void rgb_matrix_sethsv(uint8_t h,uint8_t s,uint8_t v) {}
void itoa(int value, char *str, int base) { assert(value>=0 && value<16 && base==16); str[0]="0123456789abcdef"[value]; str[1]=0; }

static void response(uint8_t event, const uint8_t *data, uint8_t length, int leds) {
    memset(received,0,sizeof(received));
    if(leds>=0) { received[4]=0xAA; received[5]=2; received[8]=leds; }
    uint8_t *p=received+10;
    p[0]=0xAA; p[1]=0x57; p[2]=length+3; p[3]=~p[2];
    p[4]=199; p[5]=event; // Radio frame ID is independent of the request ID.
    memcpy(p+6,data,length);
    uint16_t sum=event;
    for(unsigned i=0;i<length;i++) sum+=data[i];
    p[6+length]=sum; p[7+length]=sum>>8;
    irq=true; lkbt51_task(); wireless_event_task();
}
static void ack(uint8_t sequence, uint8_t command, uint8_t status, int leds) {
    const uint8_t data[]={sequence,command,status,1};
    response(0xA1,data,sizeof(data),leds);
}
static void next_report(void) { now+=25; report_buffer_task(); }
static void send_key(uint8_t code) {
    report_keyboard_t report={.keys={code}};
    wireless_driver.send_keyboard(&report);
}
static void negotiate(void) {
    module_param_t param={.event_mode=2};
    lkbt51_set_param(&param); lkbt51_task();
    for(unsigned phase=1;phase<=2;phase++) {
        assert(sent[9]==0x4C && sent[14]==phase);
        const uint8_t data[]={sent[8],0x4C,0,'K','1','P','M',phase};
        response(0xA2,data,sizeof(data),-1);
    }
    assert(!lkbt51_io_pending());
}
static void connect_radio(void) {
    lkbt51_init(false); wireless_init(); negotiate();
    wireless_event_enqueue((wireless_event_t){.evt_type=EVT_CONNECTED,.params.hostIndex=1});
    wireless_event_task();
    // Connection recovery releases every format through the actual queue/ACK path.
    const uint8_t commands[]={0x11,0x12,0x13,0x14,0x16};
    for(unsigned i=0;i<ARRAY_SIZE(commands);i++) {
        next_report(); assert(sent[9]==commands[i]);
        ack(sent[8],sent[9],0,-1); assert(!report_buffer_get_retry());
    }
    assert(report_buffer_is_empty());
}

static void caps_then_three_taps(int leds, bool stall) {
    now+=25; send_key(KC_CAPS);
    assert(sent[9]==0x11 && sent[12]==KC_CAPS);
    ack(sent[8],0x11,0,-1);
    now+=25; send_key(0);
    uint8_t caps_sequence=sent[8];
    ack(caps_sequence,0x11,0,-1);
    // LED status arrives immediately, carrying the radio's cached keyboard ACK.
    ack(caps_sequence,0x11,0,leds);
    assert(wireless_driver.keyboard_leds()==leds);
    ready=!stall;
    unsigned before=sends;
    now+=25; send_key(KC_A);
    assert(sends==before+(stall ? 0 : 1));
    assert(report_buffer_pending_type()==REPORT_TYPE_KB && kb_rpt.keyboard.keys[0]==KC_A);
    uint8_t first_sequence=sent[8];
    // One pending A press, then all remaining press/release edges in order.
    send_key(0); send_key(KC_A); send_key(0); send_key(KC_A); send_key(0);
    ack(caps_sequence,0x11,0,leds);
    assert(report_buffer_pending_type()==REPORT_TYPE_KB && kb_rpt.keyboard.keys[0]==KC_A);
    ready=true;
    if(stall) { next_report(); first_sequence=sent[8]; }
    const uint8_t expected[]={KC_A,0,KC_A,0,KC_A,0};
    for(unsigned i=0;i<ARRAY_SIZE(expected);i++) {
        if(i) next_report();
        assert(sent[9]==0x11 && sent[12]==expected[i]);
        if(!i) assert(sent[8]==first_sequence);
        ack(sent[8],0x11,0,-1);
        assert(!report_buffer_get_retry());
    }
    assert(report_buffer_is_empty());
}

static void rejection_and_lost_ack(void) {
    now+=25; send_key(KC_A);
    uint8_t rejected=sent[8];
    ack(rejected,0x11,3,-1); // Explicit FIFO rejection cannot retire the press.
    assert(report_buffer_get_retry());
    next_report(); uint8_t accepted=sent[8]; assert(accepted!=rejected);
    ack(rejected,0x11,0,-1); assert(report_buffer_get_retry());
    // An unknown outcome retains identity, even across a control command and
    // a failed READY attempt. A late valid ACK still retires the sent report.
    lkbt51_update_bat_lvl(80); next_report(); assert(sent[8]==accepted);
    ready=false; unsigned before=sends; next_report(); assert(sends==before);
    ack(accepted,0x11,0,-1); assert(!report_buffer_get_retry());
    ready=true; now+=25; send_key(0); ack(sent[8],0x11,0,-1);
    assert(report_buffer_is_empty() && !report_buffer_get_retry());
}

int main(void) {
    connect_radio();
    for(unsigned i=0;i<260;i++) // Cross the 8-bit transaction wrap repeatedly.
        caps_then_three_taps(i%2 ? 0 : 2, i%3==0);
    rejection_and_lost_ack();
    puts("Integrated Caps/three-tap, stale ACK, READY timeout and FIFO retry tests passed");
}
