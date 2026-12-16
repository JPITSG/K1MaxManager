// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "lkbt51.h"
#include "wireless.h"
#include "factory_test.h"
#include "raw_hid.h"
#include "report_buffer.h"
#include "transport.h"
#include "lighting.h"
#include "stage.h"
#include "timeouts.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static uint32_t now=4000;
static unsigned waits, sends, hid_sends;
static bool output=true, input=true, selected, ready_emulation;
static bool usb_absent;
static unsigned ready_after_waits; // Nonzero: the radio answers again after this many 1 ms waits.
static unsigned radio_resets;
static unsigned ready_delay, select_us, total_us, exchanges;
static uint8_t sent[68], received[68], hid[RAW_EPSIZE];
static uint8_t pending_type, retries, interval;
static bool retransmitting;
static bool rgb_enabled, rgb_suspended;
static uint8_t rgb_value;
static unsigned rgb_writes, voltage_samples;
static bool rgb_timed_out = true;
static rgb_t color;
static event_type_t last_event;
SPIDriver SPID1;
uint32_t timer_read32(void) { return now; }
uint32_t timer_elapsed32(uint32_t then) { return now-then; }
void wait_ms(uint16_t value) { ++waits; now+=value; if(ready_after_waits && !--ready_after_waits) ready_delay=0; }
void wait_us(uint16_t value) { select_us+=value; total_us+=value; }
void gpio_set_pin_output_push_pull(uint8_t pin) {}
void gpio_set_pin_input_high(uint8_t pin) {}
void gpio_write_pin_low(uint8_t pin) { if(pin==LKBT51_INT_OUTPUT_PIN) output=false; if(pin==LKBT51_RESET_PIN) ++radio_resets; }
void gpio_write_pin_high(uint8_t pin) { if(pin==LKBT51_INT_OUTPUT_PIN) output=true; }
void gpio_write_pin(uint8_t pin, bool value) { if(pin==LKBT51_INT_OUTPUT_PIN) output=value; }
void palWriteLine(uint8_t pin, bool value) { assert(pin==LKBT51_INT_OUTPUT_PIN); output=value; }
void palSetLineMode(uint8_t pin, unsigned mode) {}
bool gpio_read_pin(uint8_t pin) { if(pin==USB_POWER_SENSE_PIN)return usb_absent; assert(pin==LKBT51_INT_INPUT_PIN); return input && !(selected && ready_emulation && select_us>=ready_delay); }
// As in ChibiOS, a stopped driver has no configuration: selecting or
// unselecting through it would dereference a null pointer on the target.
void spiInit(void) { SPID1.state=SPI_STOP; }
void spiStart(SPIDriver *driver, const SPIConfig *config) { driver->state=SPI_READY; }
void spiStop(SPIDriver *driver) { driver->state=SPI_STOP; }
void spiSelect(SPIDriver *driver) { assert(driver->state==SPI_READY && !lkbt51_wake_pulse_active()); selected=true; select_us=0; }
void spiUnselect(SPIDriver *driver) { assert(driver->state==SPI_READY); selected=false; }
void spiUnselectI(SPIDriver *driver) { selected=false; }
void spiSend(SPIDriver *driver, size_t length, const void *data) {
    assert(selected);
    assert(length<=sizeof(sent)); memset(sent,0,sizeof(sent)); memcpy(sent,data,length); ++sends;
}
void spiExchange(SPIDriver *driver, size_t length, const void *tx, void *rx) {
    assert(selected); ++exchanges;
    assert(length<=sizeof(received)); memcpy(rx,received,length); input=true;
}
void raw_hid_send(uint8_t *data, uint8_t length) {
    assert(length==RAW_EPSIZE); memcpy(hid,data,length); ++hid_sends;
}
bool wireless_event_enqueue(wireless_event_t event) { last_event=event.evt_type; return true; }
void wireless_connect_sent(void) {}
void battery_calculate_voltage(bool from_radio, uint16_t value) { assert(from_radio && value==1700); ++voltage_samples; }
void report_buffer_set_retry(uint8_t count) { retries=count; }
void report_buffer_set_inverval(uint8_t value) { interval=value; }
uint8_t report_buffer_pending_type(void) { return pending_type; }
bool report_buffer_is_retry(void) { return retransmitting; }
uint8_t report_buffer_get_retry(void) { return retries; }
bool report_buffer_is_empty(void) { return true; }
bool rgb_matrix_is_enabled(void) { return rgb_enabled; }
uint8_t rgb_matrix_get_val(void) { return rgb_value; }
bool rgb_matrix_get_suspend_state(void) { return rgb_suspended; }
bool rgb_matrix_timeouted(void) { return rgb_timed_out; }
void rgb_matrix_enable(void) { rgb_enabled=true; ++rgb_writes; }
void rgb_matrix_disable(void) { rgb_enabled=false; ++rgb_writes; }
void rgb_matrix_sethsv(uint8_t h,uint8_t s,uint8_t v) { rgb_value=v; ++rgb_writes; }
void rgb_matrix_set_color_all(uint8_t r,uint8_t g,uint8_t b) { color=(rgb_t){r,g,b}; }
bool k1_fn_active(void) { return false; }
bool k1_diagnostics_busy(void) { return false; }
bool indicator_is_running(void) { return false; }
bool battery_is_empty(void) { return false; }
bool bat_level_animiation_actived(void) { return false; }
led_t host_keyboard_led_state(void) { return (led_t){0}; }
static transport_t test_transport=TRANSPORT_USB;
static wt_state_t test_state=WT_CONNECTED;
static unsigned rgb_wakes;
transport_t get_transport(void) { return test_transport; }
wt_state_t wireless_get_state(void) { return test_state; }
bool battery_is_critical_low(void) { return false; }
void lpm_timer_reset(void) {}
void rgb_matrix_disable_time_reset(void) { ++rgb_wakes; rgb_timed_out=false; }
void rgb_matrix_enable_noeeprom(void) { rgb_enabled=true; }
void rgb_matrix_disable_noeeprom(void) { rgb_enabled=false; }
void rgb_matrix_sethsv_noeeprom(uint16_t h,uint8_t s,uint8_t v) { rgb_value=v; }
hsv_t rgb_matrix_get_hsv(void) { return (hsv_t){10,120,rgb_value}; }
void itoa(int value, char *str, int base) {
    assert(value>=0 && value<16 && base==16);
    str[0]="0123456789abcdef"[value]; str[1]=0;
}

static void wake_test(void) {
    unsigned before=sends;
    lkbt51_connect(1,42);
    assert(now==4000 && !waits && !output && lkbt51_connect_pending());
    assert(lkbt51_wake_pulse_active() && sends==before);
    now+=9; lkbt51_task(); assert(!output && sends==before);
    now+=1; lkbt51_task(); assert(output && !lkbt51_wake_pulse_active() && sends==before);
    lkbt51_connect(3,123); // New host wins while waiting; no restarted pulse.
    now+=299; lkbt51_task(); assert(sends==before);
    now+=1; lkbt51_task();
    assert(sends==before+1 && !lkbt51_connect_pending() && !waits);
    assert(sent[9]==0x22 && sent[10]==3 && sent[11]==123 && sent[12]==0);
    before=sends;
    now+=10; lkbt51_connect(2,0); assert(sends==before+1 && !lkbt51_connect_pending());
    // A transport change must cancel the deferred connection.
    now+=4000; lkbt51_connect(1,0); assert(lkbt51_connect_pending());
    lkbt51_disconnect(); assert(!lkbt51_connect_pending());
    before=sends; now+=500; lkbt51_task(); assert(sends==before && sent[9]==0x23);
    // Timer wrap must not stretch either stage or block a scan.
    now=UINT32_MAX-5; waits=0; lkbt51_connect(24,0);
    now=4; lkbt51_task(); assert(output && lkbt51_connect_pending());
    now=304; lkbt51_task(); assert(!lkbt51_connect_pending() && !waits && sent[10]==24);
    now+=4000; lkbt51_connect(1,0); waits=0;
    uint32_t started=now; lkbt51_wait_for_wake_pulse();
    assert(now-started==10 && output && lkbt51_connect_pending());
    now+=300; lkbt51_task(); assert(!lkbt51_connect_pending());
}
static void query(uint8_t length, uint8_t status) {
    assert(length<=50);
    memset(received,0,sizeof(received));
    uint8_t *p=received+10;
    p[0]=0xAA; p[1]=0x57; p[2]=length+3; p[3]=~p[2]; p[4]=1; p[5]=0xA2;
    if(length>1) p[7]=0x72;
    if(length>2) p[8]=status;
    uint16_t checksum=0;
    for(unsigned i=0; i<length+1U; ++i) checksum+=p[5+i];
    p[6+length]=checksum; p[7+length]=checksum>>8;
    input=false; lkbt51_task();
}
static void factory_bounds_test(void) {
    for(unsigned length=0; length<=50; ++length) {
        unsigned before=hid_sends;
        query(length,0);
        assert(hid_sends==before+(length>=3 && length<=29));
    }
    unsigned before=hid_sends; query(3,1); assert(hid_sends==before);
    const unsigned lengths[]={0,1,2,3,29,30,50,255};
    for(unsigned k=0; k<ARRAY_SIZE(lengths); ++k) {
        unsigned length=lengths[k];
        uint8_t *payload=malloc(length ? length : 1); assert(payload);
        memset(payload,0x5A,length); factory_test_send(payload,length); free(payload);
        assert(hid[0]==0xAB);
        for(unsigned i=1; i<30; ++i) assert(hid[i]==(i<=length ? 0x5A : 0));
        uint16_t sum=0; for(unsigned i=1; i<29; ++i) sum+=hid[i];
        assert(hid[30]==(sum&255) && hid[31]==(sum>>8));
    }
    before=hid_sends; factory_test_send(NULL,10); assert(hid_sends==before);
    uint8_t request[32]={0xAB,8};
    request[30]=8;
    factory_test_rx(request,sizeof(request));
    assert(hid[0]==0xAB && hid[1]==8 && !memcmp(hid+2,"v12.3.4 2026-09-07",18));
}

static void ack(uint8_t sequence, uint8_t command, uint8_t status) {
    memset(received,0,sizeof(received));
    uint8_t *p=received+10;
    p[0]=0xAA; p[1]=0x57; p[2]=7; p[3]=~p[2]; p[4]=1;
    p[5]=0xA1; p[6]=sequence; p[7]=command; p[8]=status; p[9]=1;
    uint16_t sum=0xA1+sequence+command+status+1;
    p[10]=sum; p[11]=sum>>8;
    input=false; lkbt51_task();
}

static void send_test_report(uint8_t type) {
    uint8_t data[31]={0};
    report_mouse_t mouse={.x=1};
    switch(type) {
        case REPORT_TYPE_KB: lkbt51_send_keyboard(data); break;
        case REPORT_TYPE_NKRO: lkbt51_send_nkro(data); break;
        case REPORT_TYPE_CONSUMER: lkbt51_send_consumer(1); break;
        case REPORT_TYPE_SYSTEM: lkbt51_send_system(0); break;
        case REPORT_TYPE_MOUSE: lkbt51_send_mouse((uint8_t *)&mouse); break;
        default: assert(false);
    }
}

static void report_ack_test(void) {
    lkbt51_send_system(0); assert(sent[9]==0x14 && sent[10]==0 && sent[5]==0x56);
    unsigned before=sends; lkbt51_send_system(0x80); assert(sends==before);
    report_mouse_t mouse={.buttons=1,.x=-2,.y=3,.v=-1,.h=2};
#ifdef MOUSE_SHARED_EP
    mouse.report_id=REPORT_ID_MOUSE;
#endif
    lkbt51_send_mouse((uint8_t *)&mouse);
    const uint8_t expect[]={0x16,1,0xFE,0xFF,3,0,0xFF,2};
    assert(sent[5]==0x56 && !memcmp(sent+9,expect,sizeof(expect)));
    uint8_t sequence=sent[8];
    lkbt51_update_bat_lvl(40); // An interleaved control command must not change a retry's sequence.
    retransmitting=true; lkbt51_send_mouse((uint8_t *)&mouse);
    assert(sent[8]==sequence); retransmitting=false;
    const uint8_t commands[]={0x11,0x12,0x13,0x14,0x16};
    for(unsigned type=REPORT_TYPE_KB; type<REPORT_TYPE_COUNT; type++) {
        pending_type=type; retries=30;
        send_test_report(type); sequence=sent[8];
        ack(sequence,commands[(type-1+1)%5],0); assert(retries==30);
        uint8_t previous_interval=interval;
        for(unsigned status=0;status<4;status++) {
            ack(sequence-1,commands[type-1],status);
            assert(retries==30 && interval==previous_interval);
        }
        ack(sequence,commands[type-1],3); assert(retries==30 && interval>=10);
        // Vendor dispatch remembers rejected IDs too: only a new ID retries
        // an explicitly rejected report. A timeout must retain the same ID.
        retransmitting=true; send_test_report(type); retransmitting=false;
        uint8_t next=sent[8]; assert(next!=sequence);
        previous_interval=interval;
        for(unsigned status=0;status<4;status++) {
            ack(sequence,commands[type-1],status);
            assert(retries==30 && interval==previous_interval);
        }
        ack(next,commands[type-1],1); assert(retries==30);
        lkbt51_update_bat_lvl(60);
        retransmitting=true; send_test_report(type); retransmitting=false;
        assert(sent[8]==next); // Retry identity survives interleaved controls.
        ack(next,commands[type-1],2); assert(retries==0);
        retries=30; send_test_report(type);
        ack(sent[8],commands[type-1],0); assert(retries==0);
    }
}

extern void lkbt51_dfu_tx(uint8_t rsp,uint8_t *data,uint8_t len,uint8_t sn);
static void dfu_format_test(void) {
    uint8_t data[56]; for(unsigned i=0;i<sizeof(data);i++) data[i]=i;
    unsigned before=hid_sends;
    lkbt51_dfu_tx(0xA3,data,25,7);
    const uint8_t header[]={3,0xAA,0x57,25,(uint8_t)~25,7,0xA3};
    assert(hid_sends==before+1 && !memcmp(hid,header,sizeof(header)) && !memcmp(hid+7,data,25));
    lkbt51_dfu_tx(0xA3,data,56,7);
    assert(hid_sends==before+3 && hid[0]==3 && !memcmp(hid+1,data+25,31));
}

static void idle_config_test(void) {
    _Static_assert(sizeof(module_param_t)==22, "Keep the vendor configuration packet layout");
    module_param_t param={.event_mode=2, .connected_idle_timeout=K1_RADIO_IDLE_WIRE_VALUE,
        .pairing_timeout=K1_PAIRING_SECONDS, .reconnect_timeout=K1_RECONNECT_SECONDS,
        .report_rate=90, .rsvd1=K1_RADIO_IDLE_MARKER_1, .rsvd2=K1_RADIO_IDLE_MARKER_2,
        .vendor_id_source=1, .verndor_id=0x3434, .product_id=0x0A10};
    lkbt51_set_param(&param);
    assert(sent[9]==0x41 && sent[10]==2); // Four SPI preamble bytes, then five framing bytes.
    assert(sent[11]==0xC0 && sent[12]==0xA8); // 43,200 two-second units, little endian.
    assert(sent[19]==0x24 && sent[20]==0x48); // Config offsets 9/10, no shifted fields.
    assert(sent[13]==180 && sent[14]==0 && sent[16]==5 && sent[18]==90);
}

static void backlight_command(uint8_t mode) {
    uint8_t request[32]={0xAB,1,mode};
    uint16_t sum=1U+mode; request[30]=sum; request[31]=sum>>8;
    factory_test_rx(request,sizeof(request));
}

static void factory_overlay_test(void) {
    const rgb_t colors[]={{255,255,255},{255,0,0},{0,255,0},{0,0,255}};
    for(unsigned setting=0;setting<3;setting++) {
        rgb_enabled=setting==2; rgb_value=setting ? 0 : 120;
        unsigned before=rgb_writes;
        assert(!k1_overlay_active() && k1_power_idle());
        backlight_command(255); assert(!factory_backlight_test_active());
        for(unsigned mode=1;mode<=ARRAY_SIZE(colors);mode++) {
            backlight_command(mode);
            assert(factory_backlight_test_active() && k1_overlay_active() && !k1_power_idle());
            assert(k1_rgb_effect(0)==K1_RGB_EFFECT_OVERLAY);
            effect_params_t params={0}; k1_rgb_overlay_render(&params);
            assert(!factory_test_indicator() && !memcmp(&color,&colors[mode-1],sizeof(color)));
            rgb_suspended=true; assert(!k1_overlay_active() && k1_rgb_effect(0)==0); rgb_suspended=false;
            assert(rgb_writes==before && rgb_enabled==(setting==2) && rgb_value==(setting ? 0 : 120));
        }
        backlight_command(0);
        assert(!factory_backlight_test_active() && factory_test_indicator());
        assert(k1_rgb_effect(0)==0 && k1_power_idle());
    }
}

static void status_events_test(void) {
    const event_type_t events[]={EVT_BT_PINCODE_ENTRY,EVT_EXIT_BT_PINCODE_ENTRY};
    for(unsigned i=0;i<ARRAY_SIZE(events);i++) {
        memset(received,0,sizeof(received));
        received[4]=0xAA; received[5]=1; received[6]=0x24+i; received[7]=1;
        input=false; lkbt51_task(); assert(last_event==events[i]);
    }
    memset(received,0,sizeof(received));
    received[4]=0xAA; received[9]=1700&255; received[10]=1700>>8;
    input=false; lkbt51_task(); assert(!voltage_samples); // Cached register bytes without the sample flag.
    received[5]=4; input=false; lkbt51_task(); assert(voltage_samples==1);
    lkbt51_task(); assert(voltage_samples==1); // No interrupt, no new sample.
    input=false; lkbt51_task(); assert(voltage_samples==2); // Same value in another flagged reply.
}

static void sleep_response(uint8_t sequence, uint8_t phase, bool valid) {
    memset(received,0,sizeof(received));
    uint8_t *p=received+10;
    const uint8_t data[]={sequence,0x4C,0,'K','1','P','M',phase};
    p[0]=0xAA; p[1]=0x57; p[2]=11; p[3]=~p[2]; p[4]=17; p[5]=0xA2;
    memcpy(p+6,data,sizeof(data));
    if (!valid) p[9]='X';
    uint16_t sum=0; for(unsigned i=5;i<14;i++) sum+=p[i];
    p[14]=sum; p[15]=sum>>8;
    input=false; lkbt51_task();
}

static void enable_sleep(bool confirm) {
    lkbt51_init(false);
    idle_config_test(); lkbt51_task();
    assert(sent[9]==0x4C && !memcmp(sent+10,"K1PM",4) && sent[14]==1);
    uint8_t sequence=sent[8];
    unsigned before=sends;
    sleep_response(sequence,1,false); assert(sends==before);
    sleep_response(sequence+1,1,true); assert(sends==before);
    ready_emulation=true; ready_delay=70;
    unsigned micros=total_us;
    sleep_response(sequence,1,true);
    assert(sent[9]==0x4C && sent[14]==2 && total_us==micros+70);
    sequence=sent[8];
    if (confirm) {
        sleep_response(sequence,2,true);
    } else {
        // The radio may have enabled sleep even if every phase-two reply is lost.
        before=sends;
        for(unsigned attempt=0;attempt<3;attempt++) { now+=250; lkbt51_task(); }
        assert(sends==before+2);
    }
    assert(!lkbt51_io_pending());
}

extern void lkbt51_read(uint8_t *data, uint8_t len);
static void sleep_protocol_test(void) {
    enable_sleep(true);
    uint8_t report[8]={0};
    unsigned before=sends, micros=total_us;
    lkbt51_send_keyboard(report);
    assert(sends==before+1 && total_us==micros+70 && !selected);
    uint8_t first_sequence=sent[8];
    // An already pending reply is a readiness indication: no added wait.
    input=false; micros=total_us;
    lkbt51_send_keyboard(report); assert(total_us==micros); input=true;
    // A wake timeout clocks no data. Retry keeps the same transaction ID.
    ready_delay=3000; before=sends;
    lkbt51_send_keyboard(report); assert(sends==before && !selected);
    ready_delay=20; retransmitting=true; lkbt51_send_keyboard(report); retransmitting=false;
    assert(sends==before+1 && sent[8]!=first_sequence);
    uint8_t retry_sequence=sent[8];
    retransmitting=true; lkbt51_send_keyboard(report); retransmitting=false;
    assert(sent[8]==retry_sequence);
    // Controls retain their ordering across timeouts; reports wait for them.
    ready_delay=3000; before=sends;
    for(uint8_t level=1;level<=8;level++) lkbt51_update_bat_lvl(level);
    lkbt51_send_keyboard(report); assert(sends==before && lkbt51_io_pending());
    ready_delay=0;
    for(uint8_t level=1;level<=8;level++) {
        lkbt51_task(); assert(sent[9]==0x32 && sent[10]==level);
    }
    assert(!lkbt51_io_pending());
    retransmitting=true; lkbt51_send_keyboard(report); retransmitting=false;
    assert(sent[9]==0x11 && sent[8]!=retry_sequence);
    // A timed-out read returns an empty buffer, never uninitialized/stale data.
    ready_delay=3000; before=exchanges;
    uint8_t data[68]; memset(data,0x55,sizeof(data)); lkbt51_read(data,64);
    assert(exchanges==before && !selected);
    for(unsigned i=0;i<sizeof(data);i++) assert(data[i]==0);
    // RESET clears capability and stale controls; original radios remain usable.
    lkbt51_update_bat_lvl(99);
    memset(received,0,sizeof(received)); received[4]=0xAA; received[5]=8;
    input=false; lkbt51_task(); assert(last_event==EVT_RESET && !lkbt51_io_pending());
    ready_emulation=false; micros=total_us;
    lkbt51_send_keyboard(report); assert(total_us==micros);
    idle_config_test(); before=sends;
    for(unsigned attempt=0;attempt<4;attempt++) { now+=250; lkbt51_task(); }
    assert(sends==before+3 && !lkbt51_io_pending());
    micros=total_us; lkbt51_send_keyboard(report); assert(total_us==micros);
    // Losing phase-two responses keeps READY enabled, even after probes stop.
    enable_sleep(false);
    micros=total_us; lkbt51_send_keyboard(report); assert(total_us==micros+ready_delay);
    idle_config_test(); // Reconfiguring does not revoke READY.
    assert(!lkbt51_io_pending());
    // Encryption selection still runs in the ordinary radio loop.
    uint8_t encryption[]={0x62,0}; ready_delay=30;
    micros=total_us; before=sends;
    lkbt51_send_cmd(encryption,sizeof(encryption),false,false);
    assert(sends==before+1 && total_us==micros+ready_delay);
    // Actual DFU start must wait for READY; a timeout cannot revoke it.
    uint8_t start[]={0x63,1}; ready_delay=3000; before=sends;
    lkbt51_send_cmd(start,sizeof(start),true,false);
    assert(sends==before && lkbt51_io_pending());
    ready_delay=30; micros=total_us;
    lkbt51_task(); assert(sends==before+1 && total_us==micros+ready_delay);
    assert(sent[9]==0x63 && !lkbt51_io_pending());
    // The OTA loop has no synthetic READY. Data/verification/reboot must not
    // wait for it, nor must a resumed preflight after a host-side abort.
    ready_emulation=false; micros=total_us;
    const uint8_t commands[]={0x64,0x65,0x60,0x61,0x62,0x63,0x66};
    for(unsigned i=0;i<ARRAY_SIZE(commands);i++) {
        uint8_t data[]={commands[i],0}; before=sends;
        lkbt51_send_cmd(data,sizeof(data),true,false);
        assert(sends==before+1 && total_us==micros);
    }
}

static void diagnostic_command(uint8_t op, uint8_t frame, uint8_t offset, const char *magic) {
    uint8_t request[32]={0xAB,10,op,frame,offset};
    if(magic)memcpy(request+3,magic,strlen(magic));
    uint16_t sum=0; for(unsigned i=1;i<29;i++)sum+=request[i];
    request[30]=sum;request[31]=sum>>8;
    factory_test_rx(request,sizeof(request));
}
static void diagnostic_test(void) {
    unsigned before=radio_resets;
    diagnostic_command(3,0,0,"WRONG"); assert(radio_resets==before);
    usb_absent=true;
    diagnostic_command(3,0,0,"RESET"); assert(radio_resets==before);
    usb_absent=false;
    diagnostic_command(3,0,0,"RESET"); assert(radio_resets==before+1);
    assert(hid[0]==0xAB && hid[1]==10 && hid[2]==3);
    diagnostic_command(0,0,0,NULL);
    assert(hid[3]==2 && hid[4]==0 && hid[5]==0 && hid[7]==0);
    assert(hid[27]=='B' && hid[28]=='A');
    unsigned wire_sends=sends;
    diagnostic_command(1,1,0,NULL);
    uint8_t rx[68];
    for(unsigned frame=0;frame<6;frame++) {
        memset(received,0x30+frame,sizeof(received));
        lkbt51_read(rx,64);
    }
    diagnostic_command(0,0,0,NULL); assert(hid[12]==4);
    for(unsigned frame=0;frame<4;frame++)for(unsigned offset=0;offset<68;offset+=24) {
        diagnostic_command(2,frame,offset,NULL);
        unsigned n=68-offset; if(n>24)n=24;
        assert(hid[3]==frame && hid[4]==offset && hid[5]==n);
        for(unsigned i=0;i<n;i++)assert(hid[6+i]==0x30+frame);
    }
    unsigned reports=hid_sends;
    diagnostic_command(2,4,0,NULL); diagnostic_command(2,0,68,NULL);
    diagnostic_command(1,2,0,NULL); diagnostic_command(255,0,0,NULL);
    assert(hid_sends==reports && sends==wire_sends);
    diagnostic_command(1,1,0,NULL); diagnostic_command(1,0,0,NULL);
    lkbt51_read(rx,64); diagnostic_command(0,0,0,NULL); assert(hid[12]==0);
}

static void dfu_command(uint8_t command) {
    static uint8_t sequence;
    uint8_t raw[32]={0xAA,0x56,4,(uint8_t)~4,++sequence,command,0,command,0};
    lkbt51_dfu_rx(raw,sizeof(raw));
}
static void maintenance_test(void) {
    unsigned resets=radio_resets;
    diagnostic_command(4,0,0,"WRONG");
    usb_absent=true; diagnostic_command(4,0,0,"UPDATE");
    assert(radio_resets==resets);
    usb_absent=false; diagnostic_command(4,0,0,"UPDATE");
    assert(radio_resets==resets+1 && lkbt51_io_pending());
    diagnostic_command(0,0,0,NULL); assert(hid[25]==1 && hid[4]==0 && hid[26]==0);
    diagnostic_command(4,0,0,"UPDATE"); assert(radio_resets==resets+1);
    unsigned before=sends;
    module_param_t param={0}; uint8_t report[8]={0};
    lkbt51_set_param(&param); lkbt51_update_bat_lvl(80); lkbt51_send_keyboard(report);
    lkbt51_connect(1,30); lkbt51_disconnect(); lkbt51_become_discoverable(1,NULL); lkbt51_factory_reset(0);
    assert(sends==before && !lkbt51_connect_pending() && !lkbt51_wake_pulse_active());
    /* A stale reset/status must not renegotiate READY during a transfer. */
    memset(received,0,sizeof(received)); received[4]=0xAA; received[5]=9; received[6]=0x23;
    last_event=0; input=false; lkbt51_task();
    assert(last_event==0 && sends==before+1 && sent[9]==0xA4);
    before=sends;
    dfu_command(0x60); assert(sends==before+1 && sent[9]==0x60);
    dfu_command(0x63); assert(sent[9]==0x63);
    diagnostic_command(0,0,0,NULL); assert(hid[25]==1 && hid[26]==1);
    now+=4000; before=waits; dfu_command(0x64);
    assert(waits==before && sent[9]==0x64); // No recurring legacy wake pulse in OTA.
    /* Transfer traffic renews the lease, including across timer rollover. */
    now=UINT32_MAX-100; dfu_command(0x64);
    now+=59999; input=true; lkbt51_task(); assert(radio_resets==resets+1);
    now+=1; lkbt51_task(); assert(radio_resets==resets+2 && !lkbt51_io_pending());
    diagnostic_command(4,0,0,"UPDATE");
    diagnostic_command(5,0,0,"WRONG"); assert(lkbt51_io_pending());
    diagnostic_command(5,0,0,"RESUME"); assert(!lkbt51_io_pending());
    resets=radio_resets;
    diagnostic_command(5,0,0,"RESUME"); assert(radio_resets==resets);
    diagnostic_command(4,0,0,"UPDATE"); usb_absent=true; lkbt51_task(); usb_absent=false;
    assert(radio_resets==resets+2 && !lkbt51_io_pending());
    before=sends; lkbt51_send_keyboard(report); assert(sends==before+1);
    enable_sleep(true); // Normal power saving can negotiate again after cleanup.
}

static void ble_observation_test(void) {
    // The host sends only a one-byte read command. Its sequence differs
    // from the SPI request and response sequences assigned by the chips.
    uint8_t raw[32]={0xAA,0x55,3,0xFC,42,0x6D,0x6D,0};
    unsigned before=sends, replies=hid_sends, resets=radio_resets;
    lkbt51_dfu_rx(raw,sizeof(raw));
    assert(sends==before+1 && sent[5]==0x55 && sent[6]==3 && sent[9]==0x6D);
    memset(received,0,sizeof(received));
    uint8_t *p=received+14;
    const uint8_t header[]={0xAA,0x57,27,0xE4,15,0xA3,sent[8],0x6D,0,20};
    memcpy(p,header,sizeof(header));
    for(unsigned i=0;i<20;i++) p[10+i]=(uint8_t)(i*11);
    unsigned sum=0;
    for(unsigned i=5;i<30;i++)sum+=p[i];
    p[30]=(uint8_t)sum;
    p[31]=(uint8_t)(sum>>8);
    input=false; lkbt51_task();
    assert(hid_sends==replies+1 && radio_resets==resets && sends==before+1);
    assert(hid[0]==3 && hid[1]==0xAA && hid[2]==0x57 && hid[3]==24 && hid[4]==231);
    assert(!memcmp(hid+5,p+4,26) && !lkbt51_io_pending());
    p[30]^=1; input=false; lkbt51_task();
    assert(hid_sends==replies+1); // Corrupt SPI data cannot reach the PC.
}

static void rgb_command(uint8_t state, uint8_t mask, bool corrupt) {
    memset(received,0,sizeof(received));
    received[4]=0xAA;
    received[5]=mask;
    // The production radio's A2 packet behind its ten status bytes.
    uint8_t packet[]={0xAA,0x57,14,0xF1,7,0xA2,0,0x4D,0,'K','1','P',state,0x80,0,0x2B,0xFF,0,0};
    uint16_t sum=0;
    for(unsigned i=5;i<17;i++) sum+=packet[i];
    packet[17]=(uint8_t)sum;
    packet[18]=(uint8_t)(sum>>8);
    if(corrupt) packet[18]^=1;
    memcpy(received+14,packet,sizeof(packet));
    input=false;
    lkbt51_task();
}

static void stage_request_test(void) {
    unsigned before=sends, old_hid=hid_sends, resets=radio_resets;
    memset(received,0,sizeof(received));
    received[4]=0xAA;
    received[5]=0x80;
    uint8_t p[31]={0xAA,0x57,26,0xE5,3,0xA2,0,0x4E,0,0xD3,1,255,255,1,2,3,4};
    memcpy(p+17,"K1-STAGE3-LK",12);
    unsigned sum=0;
    for(unsigned i=5;i<29;++i)sum+=p[i];
    p[29]=(uint8_t)sum;
    p[30]=(uint8_t)(sum>>8);
    memcpy(received+14,p,sizeof(p));
    input=false; lkbt51_task();
    assert(sends==before+1 && sent[9]==0x4E && sent[10]==STAGE_ACK && sent[11]==STAGE_CAPACITY);
    assert(!memcmp(sent+14,p+13,4) && old_hid==hid_sends && resets==radio_resets);
    received[5]=2;
    input=false; lkbt51_task();
    assert(sends==before+1);
}

static void settings_request_test(unsigned index) {
    unsigned before=sends, old_hid=hid_sends, resets=radio_resets;
    memset(received,0,sizeof(received));
    received[4]=0xAA;
    received[5]=0x80;
    uint8_t p[31]={0xAA,0x57,26,0xE5,3,0xA2,0,0x4E,0,0xD3,1,0,0,1,2,3,4};
    stage_set_index(p+9,index);
    memcpy(p+17,"K1S1",4);
    unsigned sum=0;
    for (unsigned i=5;i<29;++i) sum+=p[i];
    p[29]=(uint8_t)sum;
    p[30]=(uint8_t)(sum>>8);
    memcpy(received+14,p,sizeof(p));
    input=false; lkbt51_task();
    assert(sends==before+1 && sent[9]==0x4E && sent[10]==STAGE_ACK && sent[11]==(index==SOLAR_READ ? SOLAR_EMPTY : SOLAR_WORD));
    if (index==TIMEOUT_READ) assert(stage_index(sent+10)==BT_MINUTES_DEFAULT);
    assert(!memcmp(sent+14,p+13,4) && old_hid==hid_sends && resets==radio_resets);
    received[5]=2;
    input=false; lkbt51_task(); // Cached data behind an unrelated status.
    assert(sends==before+1);
    received[5]=0x80;
    received[43]^=1;
    input=false; lkbt51_task(); // Bad outer checksum.
    assert(sends==before+1);
}

static void remote_rgb_test(void) {
    unsigned before=sends, old_writes=rgb_writes, old_hid=hid_sends;
    rgb_enabled=false; rgb_value=125;
    rgb_command(1,0x80,false); // USB
    test_transport=TRANSPORT_P2P4; rgb_command(1,0x80,false);
    test_transport=TRANSPORT_BLUETOOTH;
    test_state=WT_PARING; rgb_command(1,0x80,false);
    test_state=WT_CONNECTED;
    stage_request_test(); settings_request_test(SOLAR_READ); settings_request_test(TIMEOUT_READ); before=sends;
    rgb_command(1,2,false); // cached frame behind an LED notification
    rgb_command(1,0x80,true);
    rgb_command(2,0x80,false);
    assert(sends==before && !rgb_enabled);
    rgb_command(1,0x80,false);
    assert(sends==before+1 && rgb_enabled && rgb_value==125 && !rgb_wakes && rgb_timed_out);
    const uint8_t expected[]={0x4D,'K','1','A',1,0x80,0,0x2B,0xFF};
    assert(sent[5]==0x55 && sent[6]==11 && !memcmp(sent+9,expected,9));
    rgb_command(1,0x80,false);
    assert(rgb_enabled && sends==before+2 && !rgb_wakes && rgb_timed_out);
    rgb_command(0,0x80,false);
    assert(!rgb_enabled && sent[12]=='A' && sent[13]==0);
    rgb_command(0,0x80,false);
    assert(!rgb_enabled && !lkbt51_io_pending());
    rgb_suspended=true;
    rgb_command(1,0x80,false);
    assert(!rgb_enabled && sent[12]=='N' && sent[13]==1);
    rgb_suspended=false;
    diagnostic_command(4,0,0,"UPDATE");
    before=sends;
    rgb_command(1,0x80,false);
    assert(sends==before && !rgb_enabled && hid_sends==old_hid+1);
    diagnostic_command(5,0,0,"RESUME");
    assert(rgb_writes==old_writes);
    test_transport=TRANSPORT_USB;
    enable_sleep(true);
}

static void drain_levels(uint8_t first, uint8_t last) {
    for(unsigned level=first;level<=last;level++) {
        lkbt51_task(); assert(sent[9]==0x32 && sent[10]==level);
    }
    unsigned before=sends; lkbt51_task();
    assert(sends==before && !lkbt51_io_pending());
}
static void control_backpressure_test(void) {
    // READY is negotiated; then the radio stops answering with a full queue.
    ready_delay=3000;
    unsigned before=sends;
    for(uint8_t level=1;level<=8;level++) lkbt51_update_bat_lvl(level);
    assert(sends==before && lkbt51_io_pending());
    // Further commands wait briefly and return: scanning, the mode switch and
    // USB must survive a dead radio. Queued commands are never overwritten.
    for(uint8_t level=9;level<=11;level++) {
        uint32_t started=now;
        lkbt51_update_bat_lvl(level);
        assert(now-started==100 && sends==before && !selected);
    }
    ready_delay=0; drain_levels(1,8);
    // A radio that answers during the wait loses nothing and keeps order.
    ready_delay=3000; before=sends;
    for(uint8_t level=21;level<=28;level++) lkbt51_update_bat_lvl(level);
    ready_after_waits=5;
    uint32_t started=now;
    lkbt51_update_bat_lvl(29);
    assert(now-started==5 && sends==before+1 && sent[9]==0x32 && sent[10]==21);
    drain_levels(22,29);
    // A disconnect queued behind another control is not clocked yet. It must
    // not keep the radio selected: the LED driver shares this SPI bus.
    ready_delay=3000;
    lkbt51_update_bat_lvl(31); assert(lkbt51_io_pending() && !selected);
    lkbt51_disconnect(); assert(!selected && lkbt51_io_pending());
    ready_delay=0;
    lkbt51_task(); assert(sent[9]==0x32 && sent[10]==31);
    lkbt51_task(); assert(sent[9]==0x23 && !lkbt51_io_pending() && !selected);
}

int main(void) {
    wake_test(); factory_bounds_test(); report_ack_test(); dfu_format_test(); idle_config_test(); factory_overlay_test(); status_events_test(); sleep_protocol_test(); diagnostic_test(); maintenance_test(); ble_observation_test(); remote_rgb_test(); control_backpressure_test();
    puts("radio wake/ACKs/framing, bounded control backpressure, factory bounds/version and factory overlays with stored RGB off: PASS");
}
