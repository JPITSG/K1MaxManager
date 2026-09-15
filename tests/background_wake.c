// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "usb_main.h"
#include "lpm.h"
#include "wireless.h"
#include "transport.h"
#include <assert.h>
#include <stdio.h>

matrix_row_t matrix[MATRIX_ROWS], raw_matrix[MATRIX_ROWS];
struct test_scb test_scb;
struct test_pwr test_pwr;
struct test_rcc test_rcc;
USBDriver USBD1;
wt_func_t wireless_transport;
static bool pins[64], enabled[64], irq[64];
static palcallback_t callbacks[64];
static uint32_t now, primask;
static unsigned locked, waits, full_resumes, pin_resumes, battery_stops, battery_resumes;
static unsigned frees, queue_resets;
static bool report_empty = true, retry, indicator, kb_idle = true, driver_off = true, battery_ready = true;
static transport_t transport = TRANSPORT_BLUETOOTH;
static wt_state_t state = WT_CONNECTED;
static const char *scenario;
static bool dip_grounded, dip_pullup = true;
static bool clock_restart, clock_irq_pending, clock_was_masked;
static unsigned clock_restarts, clock_irqs;
static uint32_t saved_apb1, saved_apb1lp, saved_apb2, saved_apb2lp, saved_pwr, saved_now;
#define RUN_PWR_FLAGS (PWR_CR_DBP | PWR_CR_PVDE | PWR_CR_PLS)
#define TEST_VOS (1U << 14)

static void assert_clocks_restored(void) {
    assert(RCC->APB1ENR & RCC_APB1ENR_TIM2EN);
    assert(RCC->APB1ENR == (saved_apb1 | RCC_APB1ENR_PWREN));
    assert(RCC->APB1LPENR == saved_apb1lp);
    assert(RCC->APB2ENR == (saved_apb2 | RCC_APB2ENR_SYSCFGEN));
    assert(RCC->APB2LPENR == saved_apb2lp);
    assert(PWR->CR == (TEST_VOS | saved_pwr));
    assert(now == saved_now);
}

static void advance_time(uint32_t elapsed) {
    if (RCC->APB1ENR & RCC_APB1ENR_TIM2EN) now += elapsed;
}

static void edge(uint8_t pin, bool level) {
    if (pin == B14) dip_grounded = !level;
    pins[pin] = level;
    if (enabled[pin]) irq[pin] = true;
}
static void dispatch(void) {
    for (unsigned i = 0; i < 64; ++i) {
        if (irq[i]) {
            irq[i] = false;
            if (callbacks[i]) callbacks[i](NULL);
        }
    }
}
uint32_t __get_PRIMASK(void) { return primask; }
void __disable_irq(void) { primask = 1; }
void __set_PRIMASK(uint32_t value) {
    primask = value;
    if (!primask) {
        if (clock_irq_pending) {
            assert_clocks_restored();
            clock_irq_pending = false;
            ++clock_irqs;
        }
        dispatch();
    }
}
void __DSB(void) { assert(primask); }
void __ISB(void) {}
void __WFI(void) {
    assert(primask); ++waits;
    if (!strcmp(scenario, "unknown")) return;
    if (!strcmp(scenario, "key")) { edge(20, false); return; }
    edge(LKBT51_INT_INPUT_PIN, false);
    if (!strcmp(scenario, "pulse")) { edge(21, false); edge(21, true); }
    if (!strcmp(scenario, "usb")) edge(USB_POWER_SENSE_PIN, false);
    if (!strcmp(scenario, "mode")) edge(BT_MODE_SELECT_PIN, false);
    if (!strcmp(scenario, "dip")) edge(B14, false);
}
bool gpio_read_pin(uint8_t pin) { assert(pin < 64); return pin == B14 ? dip_pullup && !dip_grounded : pins[pin]; }
void gpio_set_pin_input_high(uint8_t pin) { if (pin == B14) dip_pullup = true; }
void gpio_set_pin_output_push_pull(uint8_t pin) {}
void gpio_write_pin_low(uint8_t pin) {}
void gpio_write_pin_high(uint8_t pin) {
    if (clock_restart && pin == LKBT51_INT_OUTPUT_PIN) {
        assert_clocks_restored();
        assert(clock_was_masked);
        clock_restart = false;
    }
}
void gpio_write_pin(uint8_t pin, bool value) {}
void palSetLineMode(uint8_t pin, unsigned mode) {}
void setPinInputLow(uint8_t pin) { assert(pin == B14); dip_pullup = false; }
void wait_us(uint16_t us) { assert(us >= MATRIX_IO_DELAY); }
void select_all_cols(void) {
    if (!strcmp(scenario, "early-radio")) { edge(LKBT51_INT_INPUT_PIN, false); dispatch(); }
    if (!strcmp(scenario, "early-pulse")) { edge(20, false); edge(20, true); dispatch(); }
}
void osalSysLock(void) { assert(!locked); locked = 1; }
void osalSysUnlock(void) { assert(locked); locked = 0; dispatch(); }
void palEnableLineEventI(uint8_t pin, unsigned mode) { assert(locked && !enabled[pin]); enabled[pin] = true; }
void palSetLineCallbackI(uint8_t pin, palcallback_t cb, void *arg) { assert(locked); callbacks[pin] = cb; }
void palDisableLineEvent(uint8_t pin) { enabled[pin] = false; callbacks[pin] = NULL; }
void halInit(void) {
    for (unsigned i = 0; i < 64; ++i) assert(!enabled[i]);
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;
    PWR->CR |= PWR_CR_DBP;
    now = 0;
    ++full_resumes;
}
void stm32_clock_init(void) {
    assert(!clock_restart && !clock_irq_pending);
    clock_restart = true;
    clock_was_masked = primask != 0;
    ++clock_restarts;
    saved_apb1 = RCC->APB1ENR;
    saved_apb1lp = RCC->APB1LPENR;
    saved_apb2 = RCC->APB2ENR;
    saved_apb2lp = RCC->APB2LPENR;
    saved_pwr = PWR->CR & RUN_PWR_FLAGS;
    saved_now = now;
    // Model the pinned STM32F4 hal_lld.c startup writes that the old empty
    // stub missed. Peripheral configuration survives, but its clock does not.
    RCC->APB1ENR = RCC_APB1ENR_PWREN;
    PWR->CR = TEST_VOS;
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    clock_irq_pending = true;
}
void matrix_init(void) { ++pin_resumes; memset(matrix, 0, sizeof(matrix)); memset(raw_matrix, 0, sizeof(raw_matrix)); }
void matrix_init_custom(void) { ++pin_resumes; }
void debounce_free(void) { ++frees; }
void dip_switch_init(void) {}
void dip_switch_read(bool forced) { assert(forced); }
void battery_stop(void) { ++battery_stops; }
void battery_resume(void) { ++battery_resumes; }
bool battery_can_sleep(void) { return battery_ready; }
uint32_t timer_read32(void) { return now; }
uint32_t sync_timer_elapsed32(uint32_t then) { return now - then; }
transport_t get_transport(void) { return transport; }
wt_state_t wireless_get_state(void) { return state; }
bool indicator_is_running(void) { return indicator; }
bool lpm_is_kb_idle(void) { return kb_idle; }
bool rgb_matrix_is_driver_shutdown(void) { return driver_off; }
void rgb_matrix_driver_shutdown(void) { driver_off = true; }
void rgb_matrix_set_color_all(uint8_t r, uint8_t g, uint8_t b) {}
__typeof__(rgb_matrix_driver) rgb_matrix_driver;
bool report_buffer_is_empty(void) { return report_empty; }
uint8_t report_buffer_get_retry(void) { return retry; }
void report_buffer_init(void) { ++queue_resets; }
void usbStop(USBDriver *driver) {
    driver->state = USB_STOP;
    // A selector changes before EXTI is armed: the saved level must catch it.
    if (!strcmp(scenario, "early-switch")) dip_grounded = true;
}
void usbDisconnectBus(USBDriver *driver) {}
void usb_event_queue_init(void) {}
void init_usb_driver(USBDriver *driver) { driver->state = USB_ACTIVE; }
void keychron_log(const char *message) {}

static void no_stop(void) {
    unsigned before = battery_stops;
    lpm_task();
    assert(battery_stops == before);
}

int main(int argc, char **argv) {
    assert(argc == 2); scenario = argv[1];
    RCC->APB1ENR = RCC_APB1ENR_PWREN | RCC_APB1ENR_TIM2EN | RCC_APB1ENR_TIM5EN;
    RCC->APB1LPENR = RCC_APB1ENR_PWREN | RCC_APB1ENR_TIM2EN;
    PWR->CR = TEST_VOS | PWR_CR_DBP;
    memset(pins, true, sizeof(pins));
    if (!strcmp(scenario, "radio-mac")) dip_grounded = true;
    if (!strcmp(scenario, "p24")) transport = TRANSPORT_P2P4;
    if (!strcmp(scenario, "disconnected")) state = WT_DISCONNECTED;
    lpm_init(); now = 2001;
    lpm_task();
    assert(battery_stops == 1 && battery_resumes == 1 && pin_resumes == 1 && queue_resets == 1);
    assert(!(SCB->SCR & SCB_SCR_SLEEPDEEP_Msk));
    for (unsigned i = 0; i < 64; ++i) assert(!enabled[i] && !callbacks[i]);
    bool fast = !strcmp(scenario, "radio") || !strcmp(scenario, "early-radio") || !strcmp(scenario, "radio-mac");
    assert(full_resumes == !fast && frees == !fast);
    assert(waits == (strcmp(scenario, "early-radio") != 0 && strcmp(scenario, "early-pulse") != 0));
    memset(pins, true, sizeof(pins)); scenario = "radio";
    dip_grounded = false;
    uint32_t resumed_time = timer_read32();
    assert(resumed_time == (fast ? 2001U : 0U));
    advance_time(1);
    assert(timer_read32() == resumed_time + 1);
    if (!fast) { no_stop(); advance_time(RUN_MODE_PROCESS_TIME + 1); }

    // Existing work/lighting/input gates also apply to immediate re-entry.
    raw_matrix[0] = 1; no_stop(); raw_matrix[0] = 0;
    matrix[1] = 1; no_stop(); matrix[1] = 0;
    report_empty = false; no_stop(); report_empty = true;
    retry = true; no_stop(); retry = false;
    indicator = true; no_stop(); indicator = false;
    kb_idle = false; no_stop(); kb_idle = true;
    driver_off = false; no_stop(); driver_off = true;
    battery_ready = false; no_stop(); battery_ready = true;
    pins[LKBT51_INT_INPUT_PIN] = false; no_stop(); pins[LKBT51_INT_INPUT_PIN] = true;
    lpm_task(); assert(battery_stops == 2);

    // A real key/state transition re-arms the full grace period even after a
    // radio-only wake; continuous background traffic cannot extend it.
    memset(pins, true, sizeof(pins));
    lpm_timer_reset(); no_stop(); advance_time(RUN_MODE_PROCESS_TIME); no_stop();
    advance_time(1); lpm_task(); assert(battery_stops == 3);

    // Preserve the caller's interrupt state and enabled/disabled PWR options.
    // Keep startup's SYSCFG enable, and do not force unrelated sleep clocks on.
    const uint32_t pwr_options[] = {0, PWR_CR_DBP, PWR_CR_PVDE | (2U << 5), RUN_PWR_FLAGS};
    for (unsigned masked = 0; masked < 2; ++masked) {
        for (unsigned i = 0; i < ARRAY_SIZE(pwr_options); ++i) {
            primask = masked;
            RCC->APB1ENR = RCC_APB1ENR_PWREN | RCC_APB1ENR_TIM2EN | (i & 1 ? RCC_APB1ENR_TIM5EN : 0);
            RCC->APB1LPENR = RCC_APB1ENR_TIM2EN;
            RCC->APB2ENR = RCC_APB2ENR_SPI1EN;
            RCC->APB2LPENR = 0;
            PWR->CR = TEST_VOS | pwr_options[i] | PWR_CR_FPDS | PWR_CR_LPDS;
            now = UINT32_MAX - 2;
            lpm_wakeup_init();
            assert(!clock_restart && primask == masked);
            assert(clock_irq_pending == (masked != 0));
            __set_PRIMASK(0);
            advance_time(5);
            assert(timer_read32() == 2);
        }
    }
    assert(clock_restarts == 11 && clock_irqs == clock_restarts);
    puts("radio-only STOP resume, retained clocks/time, IRQ ordering, input races and user grace: PASS");
}
