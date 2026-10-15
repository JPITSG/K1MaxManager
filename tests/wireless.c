// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "wireless.h"
#include "report_buffer.h"
#include "transport.h"
#include "policy.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static uint32_t now = 100;
static unsigned connects, keyboards, nkros, pressed;
static bool busy, io_busy, critical;
static bool radio_irq;
static unsigned stop_checks, activity_resets;
static bool auto_ack;
static unsigned held_types, extra_reports;
static uint8_t last_keyboard[8];
static uint16_t saved_keymap;
keymap_config_t keymap_config;
extern report_buffer_t kb_rpt;
extern uint16_t report_buffer_queue_head, report_buffer_queue_tail;
extern host_driver_t wireless_driver;
extern void wireless_event_task(void);
static bool capture_burst;
static uint8_t burst_keys[256];
static unsigned burst_received;
static void connect_cb(uint8_t host, uint16_t timeout) { ++connects; wireless_connect_sent(); }
static void keyboard_cb(uint8_t *data) {
    if (capture_burst && !report_buffer_is_retry()) {
        assert(burst_received<ARRAY_SIZE(burst_keys));
        burst_keys[burst_received++]=data[2];
    }
    ++keyboards;
    memcpy(last_keyboard,data,sizeof(last_keyboard));
    held_types &= ~(1U << REPORT_TYPE_KB);
    for (unsigned i = 0; i < 8; ++i) if (data[i]) { ++pressed; held_types |= 1U << REPORT_TYPE_KB; break; }
}
static void nkro_cb(uint8_t *data) {
    ++nkros;
    held_types &= ~(1U << REPORT_TYPE_NKRO);
    for (unsigned i = 0; i < 31; ++i) if (data[i]) { ++pressed; held_types |= 1U << REPORT_TYPE_NKRO; break; }
}
static void state_report(uint8_t type, bool down) {
    ++extra_reports;
    if (down) held_types |= 1U << type;
    else held_types &= ~(1U << type);
}
static void consumer_cb(uint16_t data) { state_report(REPORT_TYPE_CONSUMER,data!=0); }
static void system_cb(uint16_t data) { state_report(REPORT_TYPE_SYSTEM,data!=0); }
static void mouse_cb(uint8_t *data) { state_report(REPORT_TYPE_MOUSE,((report_mouse_t *)data)->buttons!=0); }
static void task_cb(void) { radio_irq = false; if (auto_ack) report_buffer_set_retry(0); }
bool gpio_read_pin(uint8_t pin) { assert(pin == LKBT51_INT_INPUT_PIN); return !radio_irq; }
wt_func_t wireless_transport = {.connect_ex=connect_cb, .send_keyboard=keyboard_cb, .send_nkro=nkro_cb,
    .send_consumer=consumer_cb, .send_system=system_cb, .send_mouse=mouse_cb, .task=task_cb};
uint32_t timer_read32(void) { return now; }
uint32_t timer_elapsed32(uint32_t then) { return now - then; }
void wait_ms(uint16_t value) { now += value; }
transport_t get_transport(void) { return TRANSPORT_BLUETOOTH; }
bool battery_is_critical_low(void) { return critical; }
bool battery_is_empty(void) { return false; }
uint8_t battery_get_percentage(void) { return 80; }
void battery_init(void) {}
void battery_task(void) {}
void indicator_init(void) {}
void indicator_set(wt_state_t state, uint8_t host) {}
void indicator_battery_low_enable(bool value) {}
void indicator_task(void) {}
bool indicator_is_running(void) { return false; }
void lpm_init(void) {}
void lpm_timer_reset(void) { ++activity_resets; }
void lpm_task(void) { assert(!busy && !io_busy); ++stop_checks; }
bool lkbt51_io_pending(void) { return io_busy; }
bool lkbt51_connect_pending(void) { return busy; }
void keychron_wireless_common_task(void) {}
void clear_keyboard(void) {} // QMK's unchanged empty report does not transmit.
uint16_t eeconfig_read_keymap(void) { return saved_keymap; }
bool led_update_kb(led_t state) { return true; }

static void event(event_type_t type, uint8_t host) {
    wireless_event_enqueue((wireless_event_t){.evt_type=type, .params.hostIndex=host});
    wireless_event_task();
}
static void drain(void) {
    for (unsigned i=0; i<600 && (!report_buffer_is_empty() || report_buffer_get_retry()); ++i) {
        report_buffer_set_retry(0); now += 25; report_buffer_task();
    }
    report_buffer_set_retry(0);
    assert(report_buffer_is_empty());
}
static void assert_cleared(void) {
    assert(report_buffer_is_empty() && !report_buffer_get_retry());
    assert(kb_rpt.type == REPORT_TYPE_NONE);
}
static void stale_reports_test(void) {
    const event_type_t transitions[] = {EVT_RECONNECTING, EVT_SLEEP, EVT_RESET, EVT_DISCOVERABLE, EVT_DISCONNECTED};
    for (unsigned i=0; i<ARRAY_SIZE(transitions); ++i) {
        event(EVT_CONNECTED,1); drain();
        report_keyboard_t key = {.keys={KC_A}};
        report_nkro_t nkro = {.bits={1}};
        now += 5;
        wireless_driver.send_keyboard(&key); // Sent press now waits for ACK/retry.
        wireless_driver.send_nkro(&nkro); // Another stale report is queued.
        assert(report_buffer_get_retry() && !report_buffer_is_empty());
        event(transitions[i],1); assert_cleared();
        key = (report_keyboard_t){0}; wireless_driver.send_keyboard(&key);
        unsigned k=keyboards, n=nkros, p=pressed;
        event(EVT_CONNECTED,1); drain();
        assert(keyboards==k+1 && nkros==n+1 && pressed==p);
        key.keys[0]=KC_B; now+=5; wireless_driver.send_keyboard(&key); drain();
        assert(pressed==p+1);
    }
    // Host selection, explicit pairing and transport-driven disconnect also discard old reports.
    for (unsigned action=0; action<3; ++action) {
        event(EVT_CONNECTED,1); drain();
        report_keyboard_t key={.keys={KC_A}};
        now+=5; wireless_driver.send_keyboard(&key);
        if (action==0) wireless_connect_ex(2,0);
        if (action==1) wireless_pairing_ex(2,NULL);
        if (action==2) wireless_disconnect();
        assert_cleared();
    }
}
static void reconnect_test(void) {
    event(EVT_DISCONNECTED,1); now=10000;
    unsigned before=connects;
    report_keyboard_t key={0}; report_nkro_t nkro={.report_id=REPORT_ID_NKRO};
    report_mouse_t mouse={0}; report_extra_t extra={.report_id=REPORT_ID_CONSUMER};
    wireless_driver.send_keyboard(&key); wireless_driver.send_nkro(&nkro);
    wireless_driver.send_mouse(&mouse); wireless_driver.send_extra(&extra);
    extra.report_id=REPORT_ID_SYSTEM; wireless_driver.send_extra(&extra);
    assert(connects==before);
    key.mods=1;
    for (unsigned i=0; i<100; ++i) wireless_driver.send_keyboard(&key);
    assert(connects==before+1 && wireless_get_state()==WT_RECONNECTING);
    now+=100; event(EVT_DISCONNECTED,1); wireless_driver.send_keyboard(&key);
    assert(connects==before+1); // Radio bounce cannot cause a new command flood.
    now+=900; wireless_driver.send_keyboard(&key); assert(connects==before+2);
    event(EVT_DISCONNECTED,1); now=UINT32_MAX-499; wireless_driver.send_keyboard(&key);
    before=connects; event(EVT_DISCONNECTED,1); now=200; wireless_driver.send_keyboard(&key);
    assert(connects==before); now=500; wireless_driver.send_keyboard(&key); assert(connects==before+1);
    busy=true; wireless_task(); busy=false; // Pending asynchronous wake keeps MCU awake.
}

static void reconnect_recovery_test(void) {
    const uint32_t window = K1_RECONNECT_SECONDS * 1000UL + K1_RECONNECT_GRACE_MS;
    report_keyboard_t key={.keys={KC_A}}, release={0};
    wireless_init(); now=10000;
    unsigned before=connects;
    wireless_driver.send_keyboard(&key);
    assert(connects==before+1);
    uint32_t started=now;
    now+=window/2; event(EVT_RECONNECTING,1);
    now=started+window-1; wireless_driver.send_keyboard(&key);
    assert(connects==before+1); // A valid attempt and repeated status retain the deadline.
    ++now; wireless_driver.send_keyboard(&key);
    assert(connects==before+2); // Missing terminal event cannot block all future keys.

    before=connects; now+=100; event(EVT_SLEEP,1);
    assert(wireless_get_state()==WT_SUSPEND); assert_cleared();
    wireless_driver.send_keyboard(&key); assert(connects==before);
    now+=900; wireless_driver.send_keyboard(&release); assert(connects==before);
    wireless_driver.send_keyboard(&key); assert(connects==before+1);

    // Neither elapsed time, task polling nor empty releases initiate a retry.
    before=connects;
    for(unsigned i=0;i<60;i++) {
        now+=1000; wireless_driver.send_keyboard(&release); wireless_task();
    }
    assert(connects==before);
    // A wake or queued control still owns the attempt. Its eventual send starts
    // a fresh, complete window even if READY took much longer than six seconds.
    busy=true; wireless_driver.send_keyboard(&key); busy=false;
    io_busy=true; wireless_driver.send_keyboard(&key); io_busy=false;
    assert(connects==before);
    wireless_connect_sent(); started=now;
    now=started+window-1; wireless_driver.send_keyboard(&key); assert(connects==before);
    ++now; wireless_driver.send_keyboard(&key); assert(connects==before+1);

    // Explicit host/slider requests also have a deadline and honor a nondefault timeout.
    now+=100; wireless_connect_ex(2,30); before=connects; started=now;
    now+=window; wireless_driver.send_keyboard(&key); assert(connects==before);
    now=started+30000+K1_RECONNECT_GRACE_MS-1;
    wireless_driver.send_keyboard(&key); assert(connects==before);
    ++now; wireless_driver.send_keyboard(&key); assert(connects==before+1);

    // A reconnect initiated by the radio receives its own bounded window.
    event(EVT_DISCONNECTED,1); now+=1000; event(EVT_RECONNECTING,1);
    before=connects; started=now;
    now+=window-1; wireless_driver.send_keyboard(&key); assert(connects==before);
    ++now; wireless_driver.send_keyboard(&key); assert(connects==before+1);

    // The no-RTC fallback handles UINT32 rollover without premature retries.
    now=UINT32_MAX-window/2; wireless_connect_ex(30,0);
    before=connects; started=now;
    now=started+window-1; wireless_driver.send_keyboard(&key); assert(connects==before);
    ++now; wireless_driver.send_keyboard(&key); assert(connects==before+1);

    critical=true; now+=window; before=connects;
    wireless_driver.send_keyboard(&key); assert(connects==before); critical=false;
    const event_type_t protected_states[]={EVT_RESET,EVT_DISCOVERABLE,EVT_CONNECTED};
    for(unsigned i=0;i<ARRAY_SIZE(protected_states);i++) {
        event(protected_states[i],1); now+=window;
        wireless_driver.send_keyboard(&key); assert(connects==before);
    }
    drain();
}

static void negotiation_does_not_block_input_test(void) {
    event(EVT_DISCONNECTED,1);
    wireless_event_enqueue((wireless_event_t){.evt_type=EVT_CONNECTED,.params.hostIndex=1});
    io_busy=true; wireless_task();
    assert(wireless_get_state()==WT_CONNECTED); drain();
    report_keyboard_t key={.keys={KC_A}};
    unsigned before=keyboards;
    wireless_driver.send_keyboard(&key); now+=25; wireless_task();
    assert(keyboards>before); drain();
    io_busy=false;
    unsigned previous_checks = stop_checks, previous_resets = activity_resets;
    radio_irq = true; wireless_task();
    assert(stop_checks == previous_checks && activity_resets == previous_resets);
    wireless_task(); assert(stop_checks == previous_checks + 1);
    io_busy = true; wireless_task();
    assert(activity_resets == previous_resets); // Control traffic is not activity.
    io_busy = false; event(EVT_DISCONNECTED,1);
}

static void pincode_test(void) {
    event(EVT_DISCOVERABLE,1);
    report_keyboard_t key={.keys={KC_1}};
    unsigned before=keyboards;
    wireless_driver.send_keyboard(&key); now+=25; report_buffer_task();
    assert_cleared(); assert(keyboards==before && !wireless_is_pincode_entry());

    keymap_config.nkro=true; saved_keymap=keymap_config.raw;
    event(EVT_BT_PINCODE_ENTRY,1);
    assert(wireless_is_pincode_entry() && !keymap_config.nkro);
    const uint8_t pin[]={KC_1,KC_2,KC_3,KC_4,KC_5,KC_6,KC_ENTER};
    for(unsigned i=0;i<ARRAY_SIZE(pin);i++) {
        key.keys[0]=pin[i]; now+=25; wireless_driver.send_keyboard(&key);
        assert(report_buffer_get_retry() && last_keyboard[2]==pin[i]);
        // A duplicate entry event must not discard an in-flight digit.
        event(EVT_BT_PINCODE_ENTRY,1); assert(report_buffer_get_retry());
        before=keyboards; now+=25; report_buffer_task();
        assert(keyboards==before+1 && last_keyboard[2]==pin[i]);
        key.keys[0]=0; wireless_driver.send_keyboard(&key);
        report_buffer_set_retry(0); now+=25; report_buffer_task();
        assert(report_buffer_get_retry() && !last_keyboard[2]);
        report_buffer_set_retry(0); assert_cleared();
    }
    // Exit, cancellation and implicit completion must discard PIN data and
    // restore NKRO even if the module never sends an explicit PIN-exit event.
    const event_type_t ends[]={EVT_EXIT_BT_PINCODE_ENTRY,EVT_CONNECTED,EVT_DISCONNECTED,
        EVT_RESET,EVT_SLEEP,EVT_DISCOVERABLE,EVT_RECONNECTING};
    for(unsigned i=0;i<ARRAY_SIZE(ends)+3;i++) {
        event(EVT_DISCOVERABLE,1); event(EVT_BT_PINCODE_ENTRY,1);
        key.keys[0]=KC_9; now+=25; wireless_driver.send_keyboard(&key);
        key.keys[0]=0; wireless_driver.send_keyboard(&key);
        assert(report_buffer_get_retry() && !report_buffer_is_empty());
        before=pressed;
        if(i<ARRAY_SIZE(ends)) event(ends[i],1);
        else if(i==ARRAY_SIZE(ends)) wireless_connect_ex(2,0);
        else if(i==ARRAY_SIZE(ends)+1) wireless_pairing_ex(2,NULL);
        else wireless_disconnect();
        assert(!wireless_is_pincode_entry() && keymap_config.nkro);
        if(wireless_get_state()==WT_CONNECTED) drain();
        assert_cleared(); assert(pressed==before);
        event(EVT_CONNECTED,1); drain(); assert(pressed==before);
    }
    event(EVT_BT_PINCODE_ENTRY,1); // An out-of-state event cannot enable PIN sending.
    assert(!wireless_is_pincode_entry() && keymap_config.nkro);
    saved_keymap=0;
}
static void burst_test(unsigned capacity) {
    // A modeled 100-character macro: press/release and the real macro drain
    // hook after each report, 1 ms producer steps, no ACK during the 200 ms
    // burst. This is a capacity experiment, not a hardware timing measurement.
    event(EVT_CONNECTED,1); drain();
    report_buffer_init(); report_buffer_set_inverval(1);
    capture_burst=true;
    unsigned peak=0;
    for(unsigned i=0;i<200;i++) {
        report_keyboard_t report={.keys={i%2 ? 0 : KC_A+(i/2)%26}};
        ++now; wireless_driver.send_keyboard(&report); send_string_task();
        unsigned depth=(report_buffer_queue_head+capacity-report_buffer_queue_tail)%capacity;
        if(depth>peak) peak=depth;
    }
    drain(); capture_burst=false;
    assert(!held_types && burst_keys[burst_received-1]==0);
    if(capacity==256) {
        assert(peak==199 && burst_received==200);
        for(unsigned i=0;i<200;i++) assert(burst_keys[i]==(i%2 ? 0 : KC_A+(i/2)%26));
    } else {
        assert(peak==capacity-1 && burst_received<200);
    }
    printf("100-character burst, 200 ms without ACK: capacity=%u peak=%u keyboard reports=%u/200, final release intact\n",
           capacity,peak,burst_received);
}
int main(int argc, char **argv) {
    if(argc==2) { wireless_init(); burst_test((unsigned)atoi(argv[1])); return 0; }
    wireless_init(); stale_reports_test(); reconnect_test(); reconnect_recovery_test(); negotiation_does_not_block_input_test(); pincode_test();
    event(EVT_CONNECTED,1); drain();
    report_keyboard_t key={.keys={KC_A}};
    report_mouse_t mouse={.buttons=1};
    report_extra_t extra={.report_id=REPORT_ID_CONSUMER,.usage=0xE9};
    now+=25; wireless_driver.send_keyboard(&key);
    unsigned before=extra_reports;
    wireless_driver.send_extra(&extra);
    extra.report_id=REPORT_ID_SYSTEM; extra.usage=0x81; wireless_driver.send_extra(&extra);
    wireless_driver.send_mouse(&mouse);
    assert(extra_reports==before); // No extra report bypasses the in-flight keyboard report.
    drain(); assert(held_types);
    extra.usage=0; wireless_driver.send_extra(&extra);
    extra.report_id=REPORT_ID_CONSUMER; wireless_driver.send_extra(&extra);
    mouse.buttons=0; wireless_driver.send_mouse(&mouse);
    key=(report_keyboard_t){0}; wireless_driver.send_keyboard(&key);
    drain(); assert(!held_types);
    for (uint8_t type=REPORT_TYPE_KB; type<REPORT_TYPE_COUNT; type++) {
        report_buffer_init(); report_buffer_set_inverval(1);
        report_buffer_t down={.type=type}, up={.type=type};
        if(type==REPORT_TYPE_KB) down.keyboard.keys[0]=KC_A;
        if(type==REPORT_TYPE_NKRO) down.nkro.bits[0]=1;
        if(type==REPORT_TYPE_CONSUMER) down.consumer=0xE9;
        if(type==REPORT_TYPE_SYSTEM) down.system=0x81;
        if(type==REPORT_TYPE_MOUSE) down.mouse.buttons=1;
        assert(report_buffer_enqueue(&down)); now+=25; report_buffer_task();
        // The final release arrives at a completely full queue.
        for(unsigned i=0;i<255;i++) assert(report_buffer_enqueue(&down));
        assert(report_buffer_enqueue(&up));
        for(unsigned i=0;i<70;i++) { now+=25; report_buffer_task(); }
        assert(report_buffer_get_retry() && !report_buffer_is_empty());
        drain(); assert(!held_types); // Releases survive overflow and retry exhaustion for every report type.
        assert(report_buffer_enqueue(&up)); now+=25; report_buffer_task();
        for(unsigned i=0;i<70;i++) { now+=25; report_buffer_task(); }
        assert(report_buffer_get_retry()); // Even an empty report stays pending until ACK.
        drain();
    }
    wireless_release_all(); auto_ack=true;
    assert(wireless_flush(500)); auto_ack=false;
    wireless_release_all(); uint32_t started=now;
    assert(!wireless_flush(100) && now-started==100 && report_buffer_get_retry());
    drain();
    puts("reconnect cleanup/pacing, serialized reports, overflow releases, persistent retries and bounded flush: PASS");
}
