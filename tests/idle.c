// SPDX-License-Identifier: GPL-2.0-or-later
// Compile the actual idle policy, QMK timer and selected debounce algorithm.
#include "quantum.h"
#include "ch.h"
#include "timer.h"
#include "idle.h"
#include "debounce.h"
#include "wireless.h"
#include "transport.h"
#include <assert.h>
#include <stdio.h>

matrix_row_t raw_matrix[MATRIX_ROWS], cooked[MATRIX_ROWS];
static const pin_t rows[] = MATRIX_ROW_PINS, cols[] = MATRIX_COL_PINS, dips[] = DIP_SWITCH_PINS;
static const pin_t inputs[] = {LKBT51_INT_INPUT_PIN, USB_POWER_SENSE_PIN, BT_MODE_SELECT_PIN, P24G_MODE_SELECT_PIN};
static uint32_t ticks, deadline, sleep_start, sleep_end;
static unsigned sleeps, resumes, arms, settles;
static bool locked, levels[64], outputs[64], low_latch[64], enabled[16], keys[MATRIX_ROWS][MATRIX_COLS];
static pin_t owner[16];
static palcallback_t callbacks[16];
static void *callback_args[16];
static uint8_t transport, state, retry;
static bool queued, connecting, radio_io, diagnostics, rgb_pending;
enum injection { NONE, BEFORE_ARM, DURING_SETUP, AFTER_READ, DURING_SLEEP, TIMEOUT_SETUP };
static enum injection injection;
static pin_t event_pin;
static bool event_level, irq_waiting;
static unsigned read_locks;

static void deliver_irq(void) {
    assert(!locked);
    unsigned pad=event_pin%16;
    if (enabled[pad] && owner[pad]==event_pin) {
        assert(callbacks[pad]); callbacks[pad](callback_args[pad]);
    }
    irq_waiting=false;
}
static void edge(void) {
    levels[event_pin]=event_level;
    if (locked) irq_waiting=true; else deliver_irq();
}
uint32_t chVTGetSystemTimeX(void) {
    if (injection==AFTER_READ && read_locks==2) { injection=NONE; edge(); }
    return ticks;
}
void chSysLock(void) {
    assert(!locked);
    if (injection==BEFORE_ARM) { injection=NONE; edge(); }
    locked=true; ++read_locks;
}
void chSysUnlock(void) { assert(locked); locked=false; if (irq_waiting) deliver_irq(); }
void chSysLockFromISR(void) { assert(!locked); locked=true; }
void chSysUnlockFromISR(void) { assert(locked); locked=false; }
syssts_t chSysGetStatusAndLockX(void) { bool was=locked; locked=true; return was; }
void chSysRestoreStatusX(syssts_t was) { locked=was; }
void chThdResumeI(thread_reference_t *ref, int msg) {
    assert(locked && msg==MSG_OK);
    if (*ref) { *ref=NULL; ++resumes; }
}
int chThdSuspendTimeoutS(thread_reference_t *ref, sysinterval_t timeout) {
    assert(locked && !*ref && timeout>CH_CFG_ST_TIMEDELTA && timeout<=100);
    for (unsigned i=0;i<MATRIX_COLS;i++) assert(outputs[cols[i]]);
    *ref=&sleeps;
    ++sleeps; sleep_start=ticks;
    assert(ticks+timeout==deadline); // Time spent in tasks/setup is deducted.
    locked=false;
    if (irq_waiting) deliver_irq();
    if (injection==DURING_SLEEP) { ticks+=5; injection=NONE; edge(); }
    if (*ref) { ticks+=timeout; *ref=NULL; }
    sleep_end=ticks; locked=true;
    return sleep_end-sleep_start==timeout ? MSG_TIMEOUT : MSG_OK;
}
bool gpio_read_pin(pin_t pin) {
    assert(pin<64);
    for (unsigned row=0;row<MATRIX_ROWS;row++) {
        if (pin!=rows[row]) continue;
        for (unsigned col=0;col<MATRIX_COLS;col++) {
            if (keys[row][col] && outputs[cols[col]]) return false;
        }
    }
    return levels[pin];
}
void gpio_write_pin_low(pin_t pin) { assert(locked); low_latch[pin]=true; }
void gpio_set_pin_output_push_pull(pin_t pin) { assert(locked && low_latch[pin]); outputs[pin]=true; }
void gpio_set_pin_input_high(pin_t pin) { assert(locked); outputs[pin]=false; }
bool palIsLineEventEnabledX(pin_t pin) { assert(locked); return enabled[pin%16]; }
void palEnableLineEventI(pin_t pin, unsigned mode) {
    assert(locked && !enabled[pin%16] && mode==PAL_EVENT_MODE_BOTH_EDGES);
    enabled[pin%16]=true; owner[pin%16]=pin; ++arms;
}
void palDisableLineEventI(pin_t pin) {
    assert(locked && enabled[pin%16] && owner[pin%16]==pin);
    enabled[pin%16]=false; callbacks[pin%16]=NULL;
}
void palSetLineCallbackI(pin_t pin, palcallback_t cb, void *arg) {
    assert(locked && enabled[pin%16]); callbacks[pin%16]=cb; callback_args[pin%16]=arg;
}
void matrix_output_select_delay(void) {
    assert(!locked); ticks+=2;
    if (injection==DURING_SETUP) {
        injection=NONE; edge();
        // A short pulse can disappear before the final level read. Its ISR
        // has run already, and must still prevent sleeping on an old scan.
        levels[event_pin]=!event_level;
    }
    if (injection==TIMEOUT_SETUP) { injection=NONE; ticks=deadline; }
}
void matrix_output_unselect_delay(uint8_t line, bool key_pressed) {
    (void)line; (void)key_pressed;
    assert(!locked);
    for (unsigned i=0;i<MATRIX_COLS;i++) assert(!outputs[cols[i]]);
    ++settles;
}
matrix_row_t matrix_get_row(uint8_t row) { return cooked[row]; }
uint8_t get_transport(void) { return transport; }
uint8_t wireless_get_state(void) { return state; }
bool usb_power_connected(void) { return !levels[USB_POWER_SENSE_PIN]; }
bool report_buffer_is_empty(void) { return !queued; }
uint8_t report_buffer_get_retry(void) { return retry; }
bool lkbt51_connect_pending(void) { return connecting; }
bool lkbt51_io_pending(void) { return radio_io; }
bool k1_diagnostics_busy(void) { return diagnostics; }
bool k1_rgb_work_pending(void) { return rgb_pending; }

static void reset(void) {
    assert(!locked);
    memset(levels,true,sizeof(levels)); memset(outputs,0,sizeof(outputs));
    memset(enabled,0,sizeof(enabled)); memset(callbacks,0,sizeof(callbacks));
    memset(keys,0,sizeof(keys)); memset(raw_matrix,0,sizeof(raw_matrix)); memset(cooked,0,sizeof(cooked));
    transport=TRANSPORT_BLUETOOTH; state=WT_CONNECTED; retry=0;
    queued=connecting=radio_io=diagnostics=rgb_pending=irq_waiting=false;
    injection=NONE; read_locks=0;
    ticks=1729; timer_clear(); ticks+=20;
    // Clear any previous in-flight debounce by letting the real backend finish.
    debounce(raw_matrix,cooked,MATRIX_ROWS,true); ticks+=600;
    debounce(raw_matrix,cooked,MATRIX_ROWS,false);
    k1_idle_begin(); deadline=k1_idle_next_tick();
    sleeps=resumes=arms=settles=0;
    read_locks=0;
}
static void clean(void) {
    assert(!locked && !irq_waiting);
    for(unsigned i=0;i<16;i++) assert(!enabled[i] && !callbacks[i]);
    for(unsigned i=0;i<MATRIX_COLS;i++) assert(!outputs[cols[i]]);
}
static void blocked(void) { k1_idle_task(); assert(!sleeps && !arms && !settles); clean(); }

static void timer_tests(void) {
    // Exact next QMK tick, including its unusual round-UP conversion. Test
    // nonaligned timer offsets, raw timer wrap and QMK relative-tick wrap.
    const uint32_t offsets[]={0,17,1729,UINT32_MAX-200};
    for(unsigned i=0;i<ARRAY_SIZE(offsets);i++) {
        ticks=offsets[i]; timer_clear();
        for(unsigned j=0;j<600;j++) {
            uint32_t before=timer_read32(), now=ticks, next=k1_idle_next_tick();
            assert(next-now>=1 && next-now<=100);
            ticks=next-1; assert(timer_read32()==before);
            ticks=next; assert(timer_read32()==before+1);
        }
    }
    ticks=1703; timer_clear(); ticks+=UINT32_MAX-101;
    uint32_t ms=timer_read32();
    for(unsigned i=0;i<500;i++) {
        uint32_t next=k1_idle_next_tick();
        ticks=next-1; assert(timer_read32()==ms);
        ticks=next; assert(timer_read32()==++ms);
    }
    // Timer restoration after STOP rebases to an unrelated hardware count.
    timer_save(); ticks=123; timer_restore(); assert(timer_read32()==ms);
    assert(k1_idle_next_tick()==124);
    ticks=124; assert(timer_read32()==ms+1);
    // Absolute deadline addition must wrap as a 32-bit hardware time.
    ticks=UINT32_MAX-50; timer_clear(); ++ticks;
    assert(k1_idle_next_tick()==50);
}

int main(void) {
    timer_tests();
    reset(); ticks+=30; k1_idle_task();
    assert(sleeps==1 && !resumes && sleep_end==deadline && settles==1); clean();

    for(unsigned row=0;row<MATRIX_ROWS;row++) {
        reset(); raw_matrix[row]=1; blocked();
        reset(); cooked[row]=1; blocked();
        // A newly pressed key before wake interrupts were armed: all 102
        // physical positions must be detectable with columns driven low.
        for(unsigned col=0;col<MATRIX_COLS;col++) {
            reset(); keys[row][col]=true; k1_idle_task();
            assert(!sleeps && arms && settles==1); clean();
        }
    }
    reset(); debounce(raw_matrix,cooked,MATRIX_ROWS,true); blocked();
    ticks+=500; debounce(raw_matrix,cooked,MATRIX_ROWS,false);
    k1_idle_begin(); deadline=k1_idle_next_tick(); k1_idle_task(); assert(sleeps==1); clean();

    for(unsigned i=0;i<2;i++) { reset(); transport=i?TRANSPORT_USB:TRANSPORT_P2P4; blocked(); }
    for(unsigned i=0;i<5;i++) if(i!=WT_CONNECTED) { reset(); state=i; blocked(); }
    reset(); levels[USB_POWER_SENSE_PIN]=false; blocked();
    reset(); queued=true; blocked();
    reset(); retry=1; blocked();
    reset(); connecting=true; blocked();
    reset(); radio_io=true; blocked();
    reset(); diagnostics=true; blocked();
    reset(); rgb_pending=true; blocked();
    reset(); levels[LKBT51_INT_INPUT_PIN]=false; blocked();
    reset(); ticks=deadline; blocked(); // Tasks consumed the entire interval.
    reset(); ticks=deadline-CH_CFG_ST_TIMEDELTA; blocked();
    reset(); ticks=0; blocked(); // STOP reset invalidates an old deadline.
    reset(); injection=TIMEOUT_SETUP; k1_idle_task(); assert(!sleeps && settles==1); clean();

    pin_t wake_inputs[MATRIX_ROWS+ARRAY_SIZE(inputs)+ARRAY_SIZE(dips)];
    memcpy(wake_inputs,rows,sizeof(rows)); memcpy(wake_inputs+MATRIX_ROWS,inputs,sizeof(inputs));
    memcpy(wake_inputs+MATRIX_ROWS+ARRAY_SIZE(inputs),dips,sizeof(dips));
    // Exactly one input per STM32 EXTI index, using production board pins.
    uint16_t pads=0;
    for(unsigned i=0;i<ARRAY_SIZE(wake_inputs);i++) {
        assert(!(pads & (1U<<(wake_inputs[i]%16)))); pads|=1U<<(wake_inputs[i]%16);
        for(unsigned phase=BEFORE_ARM;phase<=DURING_SLEEP;phase++) {
            reset(); injection=phase; event_pin=wake_inputs[i]; event_level=false;
            k1_idle_task();
            if(phase<DURING_SLEEP && phase!=AFTER_READ) assert(!sleeps);
            else assert(sleeps==1 && resumes==1 && sleep_end-sleep_start<=5);
            assert(settles==1); clean();
        }
        // A different owner using the same EXTI number must be left alone.
        reset(); enabled[wake_inputs[i]%16]=true;
        k1_idle_task(); assert(!sleeps && !arms && enabled[wake_inputs[i]%16]);
        enabled[wake_inputs[i]%16]=false; clean();
    }
    // Raw counter rollover must not turn a short idle into a long sleep.
    reset(); ticks=UINT32_MAX-50; timer_clear(); ticks+=20;
    k1_idle_begin(); deadline=k1_idle_next_tick(); k1_idle_task();
    assert(sleeps==1 && sleep_end==deadline && sleep_end<100); clean();
    puts("CPU idle: real timer/debounce, 102 keys, EXTI wake races, deadlines, wrap/STOP restore, busy guards and GPIO cleanup: PASS");
}
