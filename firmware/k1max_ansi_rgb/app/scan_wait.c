// SPDX-License-Identifier: GPL-2.0-or-later
#include "quantum.h"
#include "scan_wait.h"
#include "atomic_util.h"
#include "transport.h"
#include "wireless.h"
#include "lpm.h"

/* TIM2 belongs to ChibiOS; SPI1 uses DMA2 streams 0/3. TIM11 and its
 * shared TIM1 trigger/commutation vector are otherwise unused on this board.
 * Reserve both timers against future HAL users of that shared vector. */
#if defined(STM32_TIM11_IS_USED) || defined(STM32_TIM1_IS_USED) || STM32_ST_USE_TIMER == 11 || STM32_ST_USE_TIMER == 1
#    error "K1 matrix recovery requires exclusive TIM11/shared-vector ownership"
#endif
#if STM32_TIMCLK2 % 1000000 != 0 || MATRIX_IO_DELAY < 1 || MATRIX_IO_DELAY * (STM32_TIMCLK2 / 1000000) >= 65535
#    error "Matrix recovery delay must fit the 16-bit TIM11 counter"
#endif

static bool had_sevonpend;

bool k1_scan_wait_begin(void) {
    if (get_transport() != TRANSPORT_BLUETOOTH || usb_power_connected() ||
        wireless_get_state() != WT_CONNECTED || __get_IPSR() ||
        __get_PRIMASK() || __get_BASEPRI() ||
        (SCB->SCR & SCB_SCR_SLEEPDEEP_Msk) ||
        (RCC->APB2ENR & RCC_APB2ENR_TIM11EN) ||
        NVIC_GetEnableIRQ(TIM1_TRG_COM_TIM11_IRQn) ||
        NVIC_GetPendingIRQ(TIM1_TRG_COM_TIM11_IRQn)) return false;

    had_sevonpend = (SCB->SCR & SCB_SCR_SEVONPEND_Msk) != 0;
    SCB->SCR |= SCB_SCR_SEVONPEND_Msk;
    /* Keep the timer clock running in shallow sleep, at the APB2 timer
     * clock (48 MHz here). Reset on every frame also covers STOP/halInit. */
    rccEnableTIM11(true);
    rccResetTIM11();
    TIM11->PSC = 0;
    TIM11->ARR = UINT16_MAX;
    TIM11->EGR = TIM_EGR_UG;
    TIM11->SR = 0;
    TIM11->CR1 = TIM_CR1_CEN;
    return true;
}

void k1_scan_wait_arm(void) {
    /* Keep counter capture/compare programming together. Otherwise a long
     * IRQ between them could put CCR1 in the past and add a full wrap. This
     * short lock ends before any recovery wait or WFE. */
    ATOMIC_BLOCK_RESTORESTATE {
        TIM11->DIER = 0;
        TIM11->SR = 0;
        /* Deassert the peripheral source before clearing NVIC pending. A new
         * pending transition is required to generate the next wake event. */
        __DSB();
        NVIC_ClearPendingIRQ(TIM1_TRG_COM_TIM11_IRQn);
        /* One extra timer tick rounds the interval upward from the sampled
         * counter. Compare flags latch even if an ISR delays us through wrap. */
        TIM11->CCR1 = (uint16_t)(TIM11->CNT + MATRIX_IO_DELAY * (STM32_TIMCLK2 / 1000000) + 1);
        TIM11->DIER = TIM_DIER_CC1IE;
        __DSB();
    }
}

void k1_scan_wait_finish(void) {
    /* PM0214: SEVONPEND makes an inactive->pending IRQ generate an event
     * even when disabled in NVIC. WFE consumes a latched event, so compare
     * between this check and WFE is safe. There is no timer ISR or context
     * switch per column. Other interrupts stay serviceable throughout. */
    while (!(TIM11->SR & TIM_SR_CC1IF)) __WFE();
    TIM11->DIER = 0;
}

void k1_scan_wait_end(void) {
    TIM11->DIER = 0;
    TIM11->CR1 = 0;
    TIM11->SR = 0;
    __DSB();
    NVIC_ClearPendingIRQ(TIM1_TRG_COM_TIM11_IRQn);
    rccDisableTIM11();
    if (!had_sevonpend) SCB->SCR &= ~SCB_SCR_SEVONPEND_Msk;
}
