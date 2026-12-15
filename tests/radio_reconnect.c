// SPDX-License-Identifier: GPL-2.0-or-later
// Real wireless state, report queue and SPI driver; only hardware is modeled.
#include "quantum.h"
#include "lkbt51.h"
#include "wireless.h"
#include "report_buffer.h"
#include "transport.h"
#include "rtc_timer.h"
#include "policy.h"
#include <assert.h>
#include <stdio.h>

bool k1_remote_rgb(bool on) { assert(!"unexpected remote RGB command"); return false; }

static uint32_t now=4000;
static bool selected, irq, ready=true;
static unsigned sends, connects, rtc_reads;
static RTCDateTime wall;
int RTCD1;
static void advance(uint32_t ms, bool stopped) {
    if (!stopped) now+=ms;
    uint64_t total=(uint64_t)wall.millisecond+ms;
    wall.day+=total/86400000UL;
    wall.millisecond=total%86400000UL;
}
void rtcGetTime(int *driver, RTCDateTime *time) { assert(driver==&RTCD1); ++rtc_reads; *time=wall; }
void rtcSetTime(int *driver, const RTCDateTime *time) { assert(driver==&RTCD1); wall=*time; }
static uint8_t sent[68], received[68];
SPIDriver SPID1;
keymap_config_t keymap_config;
extern host_driver_t wireless_driver;
extern void wireless_event_task(void);
extern report_buffer_t kb_rpt;

uint32_t timer_read32(void) { return now; }
uint32_t timer_elapsed32(uint32_t then) { return now-then; }
void wait_ms(uint16_t value) { advance(value,false); }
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
    if(length>9 && sent[9]==0x22) ++connects;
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


void keychron_log(const char *message) {}
void indicator_task(void) {}
void battery_task(void) {}
void lpm_task(void) {}

static void status(uint8_t mask, uint8_t state) {
    memset(received,0,sizeof(received));
    received[4]=0xAA; received[5]=mask; received[6]=state; received[7]=1;
    received[9]=0x74; received[10]=0x0E; received[12]=0x86;
    irq=true; wireless_task();
}
static void finish_wake(void) {
    advance(10,false); wireless_task(); advance(300,false); wireless_task();
}
static void calendar_test(void) {
    const struct { RTCDateTime from, to; uint32_t elapsed; } cases[]={
        {{.year=46,.month=10,.day=15,.millisecond=2000}, {.year=46,.month=10,.day=15,.millisecond=8000},6000},
        {{.year=46,.month=10,.day=15,.millisecond=2000}, {.year=46,.month=10,.day=16,.millisecond=2000},86400000},
        {{.year=46,.month=10,.day=15,.millisecond=86399000}, {.year=46,.month=10,.day=16,.millisecond=5000},6000},
        {{.year=46,.month=10,.day=31,.millisecond=86399000}, {.year=46,.month=11,.day=1,.millisecond=5000},6000},
        {{.year=46,.month=12,.day=31,.millisecond=86399000}, {.year=47,.month=1,.day=1,.millisecond=5000},6000},
        {{.year=46,.month=2,.day=28,.millisecond=86399000}, {.year=46,.month=3,.day=1,.millisecond=5000},6000},
        {{.year=48,.month=2,.day=28,.millisecond=86399000}, {.year=48,.month=2,.day=29,.millisecond=5000},6000},
        {{.year=48,.month=2,.day=29,.millisecond=86399000}, {.year=48,.month=3,.day=1,.millisecond=5000},6000},
        {{.year=120,.month=2,.day=28,.millisecond=86399000}, {.year=120,.month=3,.day=1,.millisecond=5000},6000},
    };
    for(unsigned i=0;i<ARRAY_SIZE(cases);i++) {
        wall=cases[i].from; uint32_t start=rtc_timer_read32(); wall=cases[i].to;
        assert((uint32_t)(rtc_timer_read32()-start)==cases[i].elapsed);
    }
    // The hardware calendar only rolls over from a valid date. Boot must
    // program one, and the timestamp must follow its real month lengths.
    rtc_timer_init();
    assert(wall.month>=1 && wall.month<=12 && wall.day>=1 && wall.day<=31);
    assert(wall.dayofweek>=1 && wall.dayofweek<=7 && !wall.millisecond);
    uint32_t boot=rtc_timer_read32(), days=0;
    // The RTC treats two-digit years divisible by four as leap years.
    for(unsigned month=wall.month;month<=12;month++) {
        const uint8_t length[]={31,(wall.year%4) ? 28 : 29,31,30,31,30,31,31,30,31,30,31};
        days+=length[month-1];
        RTCDateTime next=wall; next.month=month%12+1; next.year+=month==12;
        RTCDateTime start=wall; wall=next;
        assert((uint32_t)(rtc_timer_read32()-boot)==(uint32_t)(days*86400000ULL));
        wall=start;
    }
}
int main(int argc,char **argv) {
    assert(argc==2);
    if(!strcmp(argv[1],"calendar")) { calendar_test(); return 0; }
    if(!strcmp(argv[1],"startup")) {
        now=100; lkbt51_init(false); wireless_init();
        wall=(RTCDateTime){.year=46,.month=10,.day=15,.millisecond=100};
        status(0x1D,0x23);
        assert(connects==1); // Boot configuration/negotiation must not suppress initial connect.
        return 0;
    }
    connect_radio();
    wall=(RTCDateTime){.year=46,.month=10,.day=15,.millisecond=4000};
    // The radio disconnects after a day; the STM32's timer stopped during STOP.
    advance(86400000,true); status(1,0x23); status(1,0x26);
    assert(wireless_get_state()==WT_DISCONNECTED);
    bool slow=!strcmp(argv[1],"slow");
    if(slow) ready=false;
    send_key(KC_A); finish_wake();
    assert(connects==(slow ? 0U : 1U) && wireless_get_state()==WT_RECONNECTING);
    if(slow) {
        advance(10000,false); send_key(KC_A); wireless_task(); assert(connects==0);
        ready=true; wireless_task(); assert(connects==1 && !lkbt51_io_pending());
    }
    const uint32_t radio_window=K1_RECONNECT_SECONDS*1000UL+K1_RECONNECT_GRACE_MS;
    const uint32_t window=radio_window+radio_window/2; // RTC's uncalibrated LSI allowance.
    if(!strcmp(argv[1],"normal")) {
        status(1,0x22); status(1,0x20); assert(wireless_get_state()==WT_CONNECTED);
        // Normal typing and task polling do not add RTC reads or reconnects.
        unsigned reads=rtc_reads;
        for(unsigned i=0;i<100;i++) { advance(10,false); send_key(i%2 ? KC_A : 0); wireless_task(); }
        assert(reads==rtc_reads && connects==1);
        return 0;
    }
    if(!strcmp(argv[1],"sleep")) {
        advance(100,false); status(1,0x26);
        assert(wireless_get_state()==WT_SUSPEND);
        send_key(KC_A); assert(connects==1); // Preserve one-second bounce throttle.
        advance(1400,true);
    } else if(!strcmp(argv[1],"boot")) {
        status(0x1D,0x23); assert(wireless_get_state()==WT_DISCONNECTED);
        advance(1500,true);
    } else if(!strcmp(argv[1],"day")) {
        advance(86400000,true);
    } else {
        if(!strcmp(argv[1],"fast-clock")) {
            // Worst characterized LSI rate: six real seconds must still fit
            // inside the guard, including its one-second notification grace.
            uint32_t rtc_elapsed=(uint64_t)(radio_window-1)*47000/32768;
            advance(rtc_elapsed,true); send_key(KC_A); assert(connects==1);
            advance(window-rtc_elapsed-1,true);
        } else if(!strcmp(argv[1],"duplicate")) {
            advance(window/2,true); status(1,0x22);
            advance(window-window/2-1,true);
        } else {
            advance(window-1,true);
        }
        send_key(KC_A); assert(connects==1);
        advance(1,true);
    }
    unsigned reads=rtc_reads;
    for(unsigned i=0;i<100;i++) { send_key(0); wireless_task(); }
    assert(connects==1 && reads==rtc_reads); // No periodic or release-triggered retry.
    send_key(KC_A); finish_wake();
    assert(connects==2 && wireless_get_state()==WT_RECONNECTING);
    status(1,0x20); assert(wireless_get_state()==WT_CONNECTED);
    printf("Reconnect recovery through real SPI/state/board/RTC code: %s passed\n",argv[1]);
    return 0;
}
