// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "scan_wait.h"
#include "transport.h"
#include "wireless.h"
#include <assert.h>
#include <stdio.h>

stm32_gpio_t test_gpio[4];
test_timer_t test_timer;
test_scb_t test_scb;
test_rcc_t test_rcc;
matrix_row_t reference_raw[MATRIX_ROWS], reference_cooked[MATRIX_ROWS];
void reference_init(void);
uint8_t reference_scan(void);
static matrix_row_t keys[MATRIX_ROWS], sampled[MATRIX_ROWS];
static const pin_t rows[]=MATRIX_ROW_PINS, cols[]=MATRIX_COL_PINS;
static uint32_t masks[4], unrelated_moder[4], unrelated_pupdr[4];
static uint32_t primask, basepri, ipsr, random_state=21;
static uint8_t transport, state;
static bool usb, irq_enabled, irq_pending, event, locked, compare_armed, compare_fired;
static unsigned selects, waits, finishes, frames, wfe_calls, early_wakes, event_checks;
static uint32_t armed_at, armed_compare, min_interval, max_interval;
static bool spurious, before_wait, long_isr, wrap, at_wfe_boundary, mutate_other_pins;

static uint32_t random32(void) { random_state^=random_state<<13; random_state^=random_state>>17; random_state^=random_state<<5; return random_state; }
uint8_t get_transport(void) { return transport; }
uint8_t wireless_get_state(void) { return state; }
bool usb_power_connected(void) { return usb; }
uint32_t __get_IPSR(void) { return ipsr; }
uint32_t __get_PRIMASK(void) { return primask; }
uint32_t __get_BASEPRI(void) { return basepri; }
bool test_lock(void) { bool old=locked; locked=true; return old; }
void test_unlock(bool *old) { locked=*old; }
bool NVIC_GetEnableIRQ(int irq) { assert(irq==26); return irq_enabled; }
bool NVIC_GetPendingIRQ(int irq) { assert(irq==26); return irq_pending; }
void NVIC_ClearPendingIRQ(int irq) {
    assert(irq==26 && !(TIM11->DIER & TIM_DIER_CC1IE));
    assert(!(TIM11->SR & TIM_SR_CC1IF)); irq_pending=false;
    // Count each completed interval when the peripheral/NVIC are rearmed.
    if (compare_armed) { assert(compare_fired); compare_armed=false; compare_fired=false; ++finishes; }
}
void rccEnableTIM11(bool lp) {
    assert(lp && !locked && !(RCC->APB2ENR & RCC_APB2ENR_TIM11EN));
    RCC->APB2ENR|=RCC_APB2ENR_TIM11EN; ++frames;
}
void rccResetTIM11(void) { memset(&test_timer,0,sizeof(test_timer)); }
void rccDisableTIM11(void) {
    assert(!TIM11->CR1 && !TIM11->DIER && !TIM11->SR && !irq_pending);
    RCC->APB2ENR&=~RCC_APB2ENR_TIM11EN;
}
static void fire_compare(void) {
    assert(compare_armed && !irq_enabled);
    compare_fired=true; TIM11->CNT=armed_compare; TIM11->SR|=TIM_SR_CC1IF;
    // ARM event on new pending, including disabled IRQs, with SEVONPEND.
    if (!irq_pending && (SCB->SCR & SCB_SCR_SEVONPEND_Msk)) event=true;
    irq_pending=true;
}
void __DSB(void) {
    if (!(TIM11->DIER & TIM_DIER_CC1IE) || compare_armed) return;
    assert(locked && !primask && !basepri && !ipsr && !irq_enabled);
    assert(TIM11->PSC==0 && TIM11->ARR==65535 && (TIM11->CR1&TIM_CR1_CEN));
    assert(RCC->APB2ENR & RCC_APB2ENR_TIM11EN);
    armed_at=TIM11->CNT; armed_compare=TIM11->CCR1;
    uint32_t interval=(uint16_t)(armed_compare-armed_at);
    assert(interval>=MATRIX_IO_DELAY*48 && interval<=MATRIX_IO_DELAY*48+1);
    if(interval<min_interval) min_interval=interval;
    if(interval>max_interval) max_interval=interval;
    compare_armed=true; ++waits;
    if (before_wait) fire_compare(); // ISR preemption while arming, before polling.
}
void __WFE(void) {
    assert(!locked && !primask && !basepri && !ipsr);
    assert(compare_armed && (SCB->SCR&SCB_SCR_SEVONPEND_Msk));
    assert(!(SCB->SCR&SCB_SCR_SLEEPDEEP_Msk));
    ++wfe_calls;
    if(mutate_other_pins) {
        // An ISR changes an unrelated pin while the main thread waits.
        // Later column RMWs must preserve this, rather than writing an old
        // whole-port snapshot (a risk with a MODER DMA sequence).
        GPIOA->MODER^=1U<<6; unrelated_moder[0]^=1U<<6;
        GPIOC->PUPDR^=1U<<8; unrelated_pupdr[2]^=1U<<8;
        SCB->SCR|=0x80;
    }
    if (at_wfe_boundary && !irq_pending) { fire_compare(); ++event_checks; }
    // An old/spurious event must never shorten the required recovery.
    if (event) { event=false; ++early_wakes; return; }
    if (spurious && TIM11->CNT==armed_at) {
        TIM11->CNT=(uint16_t)(armed_at+50); ++early_wakes; return;
    }
    fire_compare(); event=false;
    if (long_isr) TIM11->CNT=(uint16_t)(armed_at+150000); // Flag survives multiple wraps.
}
void gpio_set_pin_input_high(pin_t pin) {
    stm32_gpio_t *p=PAL_PORT(pin); unsigned n=PAL_PAD(pin); uint32_t mask=3U<<(2*n);
    p->OTYPER&=~(1U<<n); p->OSPEEDR&=~mask;
    p->MODER&=~mask; p->PUPDR=(p->PUPDR&~mask)|(1U<<(2*n));
}
void gpio_set_pin_output_push_pull(pin_t pin) {
    stm32_gpio_t *p=PAL_PORT(pin); unsigned n=PAL_PAD(pin); uint32_t mask=3U<<(2*n);
    p->OTYPER&=~(1U<<n); p->OSPEEDR&=~mask;
    p->PUPDR&=~mask; p->MODER=(p->MODER&~mask)|(1U<<(2*n));
}
void gpio_write_pin_low(pin_t pin) { PAL_PORT(pin)->BSRR.W=1U<<(16+PAL_PAD(pin)); }
void gpio_write_pin_high(pin_t pin) { (void)pin; assert(!"Scanner must not drive a column high"); }
bool gpio_read_pin(pin_t pin) { return !!(PAL_PORT(pin)->IDR&(1U<<PAL_PAD(pin))); }
void matrix_output_select_delay(void) {
    assert(!locked);
    int selected=-1;
    for(unsigned i=0;i<MATRIX_COLS;i++) {
        stm32_gpio_t *p=PAL_PORT(cols[i]); unsigned n=PAL_PAD(cols[i]);
        if(((p->MODER>>(2*n))&3)!=1) continue;
        assert(selected==-1); selected=(int)i;
        assert(!(p->PUPDR&(3U<<(2*n))) && !(p->OTYPER&(1U<<n)) && !(p->OSPEEDR&(3U<<(2*n))));
        assert(p->BSRR.W==(1U<<(16+n))); // Low latch precedes drive, no high glitch.
    }
    assert(selected==(int)(selects%MATRIX_COLS)); ++selects;
    for(unsigned row=0;row<MATRIX_ROWS;row++) {
        stm32_gpio_t *p=PAL_PORT(rows[row]); unsigned n=PAL_PAD(rows[row]);
        p->IDR=(p->IDR&~(1U<<n))|((keys[row]&(1U<<selected))?0:(1U<<n));
    }
    if(wrap) TIM11->CNT=65500; // Representative late-frame counter rollover.
}
void matrix_output_unselect_delay(uint8_t line, bool pressed) { (void)line; (void)pressed; ++waits; }
void reference_debounce_init(uint8_t n) { (void)n; }
bool reference_debounce(matrix_row_t *raw, matrix_row_t *cooked, uint8_t n, bool changed) {
    // Differential comparison is of physical/raw samples. The existing idle
    // tests exercise the unchanged production debounce algorithm separately.
    memcpy(cooked,raw,n*sizeof(*raw)); return changed;
}
void matrix_init_kb(void) {}
void matrix_scan_kb(void) {}

static void reset(void) {
    memset(&test_timer,0,sizeof(test_timer)); memset(test_gpio,0,sizeof(test_gpio));
    memset(masks,0,sizeof(masks)); memset(sampled,0,sizeof(sampled)); memset(keys,0,sizeof(keys));
    for(unsigned i=0;i<MATRIX_COLS;i++) masks[cols[i]/16]|=3U<<(2*PAL_PAD(cols[i]));
    for(unsigned i=0;i<4;i++) {
        test_gpio[i].MODER=random32(); test_gpio[i].PUPDR=random32();
        test_gpio[i].OTYPER=random32(); test_gpio[i].OSPEEDR=random32();
    }
    transport=TRANSPORT_BLUETOOTH; state=WT_CONNECTED; usb=false;
    primask=basepri=ipsr=0; RCC->APB2ENR=0x20; SCB->SCR=0;
    irq_enabled=irq_pending=locked=event=compare_armed=compare_fired=false;
    spurious=before_wait=long_isr=wrap=at_wfe_boundary=mutate_other_pins=false;
    selects=waits=finishes=frames=wfe_calls=early_wakes=event_checks=0;
    min_interval=UINT32_MAX; max_interval=0;
    reference_init(); matrix_init_custom();
    for(unsigned i=0;i<4;i++) {
        unrelated_moder[i]=test_gpio[i].MODER&~masks[i];
        unrelated_pupdr[i]=test_gpio[i].PUPDR&~masks[i];
    }
}
static void restored(void) {
    assert(!locked && !compare_armed);
    for(unsigned i=0;i<MATRIX_COLS;i++) {
        stm32_gpio_t *p=PAL_PORT(cols[i]); unsigned n=PAL_PAD(cols[i]);
        assert(!(p->MODER&(3U<<(2*n))) && ((p->PUPDR>>(2*n))&3)==1);
    }
    for(unsigned i=0;i<4;i++) {
        assert((test_gpio[i].MODER&~masks[i])==unrelated_moder[i]);
        assert((test_gpio[i].PUPDR&~masks[i])==unrelated_pupdr[i]);
    }
}
static void differential(void) {
    bool old_changed=reference_scan();
    unsigned wait_before=waits, frame_before=frames;
    bool changed=matrix_scan_custom(sampled);
    assert(changed==old_changed && !memcmp(sampled,reference_raw,sizeof(sampled)));
    assert(!memcmp(sampled,keys,sizeof(keys)) && waits-wait_before==MATRIX_COLS);
    if(frames>frame_before) {
        assert(!TIM11->CR1 && !TIM11->DIER && !irq_pending && RCC->APB2ENR==0x20);
        assert(min_interval==MATRIX_IO_DELAY*48+1 && max_interval==min_interval);
    }
    restored();
}

int main(void) {
    reset(); differential();
    for(unsigned row=0;row<MATRIX_ROWS;row++) for(unsigned col=0;col<MATRIX_COLS;col++) {
        keys[row]=1U<<col; differential(); differential();
        keys[row]=0; differential();
    }
    // Every pair covers same-row and same-column chords and modifiers.
    for(unsigned first=0;first<102;first++) for(unsigned second=first+1;second<102;second++) {
        memset(keys,0,sizeof(keys)); keys[first/17]|=1U<<(first%17); keys[second/17]|=1U<<(second%17);
        differential();
    }
    for(unsigned frame=0;frame<2000;frame++) {
        for(unsigned row=0;row<MATRIX_ROWS;row++) keys[row]=random32()&0x1ffff;
        differential();
    }
    memset(keys,0,sizeof(keys)); differential(); assert(wfe_calls && finishes);
    for(unsigned mode=0;mode<6;mode++) {
        reset(); keys[2]=0x1ffff; keys[5]=1;
        if(mode==0) spurious=true;
        if(mode==1) before_wait=true;
        if(mode==2) { long_isr=true; wrap=true; }
        if(mode==3) wrap=true;
        if(mode==4) at_wfe_boundary=true;
        if(mode==5) { mutate_other_pins=true; SCB->SCR=SCB_SCR_SEVONPEND_Msk; }
        differential(); differential();
        assert(frames==2 && finishes==34);
        if(mode==0) assert(early_wakes==34);
        if(mode==1) assert(!wfe_calls);
        if(mode==4) assert(event_checks==34);
        assert(SCB->SCR==(mode==5 ? (SCB_SCR_SEVONPEND_Msk|0x80) : 0));
    }
    // Resource/context/transport fallback must not alter another owner's state.
    for(unsigned condition=0;condition<12;condition++) {
        reset(); keys[0]=1; keys[4]=0x18000;
        switch(condition) {
            case 0: transport=TRANSPORT_USB; break;
            case 1: transport=TRANSPORT_P2P4; break;
            case 2: usb=true; break;
            case 3: state=WT_PAIRING; break;
            case 4: state=WT_RECONNECTING; break;
            case 5: ipsr=1; break;
            case 6: primask=1; break;
            case 7: basepri=4; break;
            case 8: SCB->SCR=SCB_SCR_SLEEPDEEP_Msk; break;
            case 9: RCC->APB2ENR|=RCC_APB2ENR_TIM11EN; break;
            case 10: irq_enabled=true; break;
            case 11: irq_pending=true; break;
        }
        test_timer_t before=test_timer; uint32_t scr=SCB->SCR, rcc=RCC->APB2ENR;
        bool enabled=irq_enabled, pending=irq_pending;
        differential(); assert(!frames && !wfe_calls && !memcmp(&before,&test_timer,sizeof(before)));
        assert(SCB->SCR==scr && RCC->APB2ENR==rcc && irq_enabled==enabled && irq_pending==pending);
    }
    reset(); keys[3]=5; differential(); // Re-init after STOP/halInit and resume.
    matrix_init_custom(); reference_init(); memset(sampled,0,sizeof(sampled)); differential();
    puts("scanner: pinned-QMK differential, all positions/pairs, random NKRO, timer WFE races/wrap, GPIO preservation and fallbacks: PASS");
}
