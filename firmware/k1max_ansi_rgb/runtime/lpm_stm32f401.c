/* Copyright 2023 ~ 2025 @ lokher (https://www.keychron.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/******************************************************************************
 *
 *  Filename:      lpm_stm32f401.c
 *
 *  Description:   Contains low power mode implementation
 *
 ******************************************************************************/

#include "quantum.h"
#include <usb_main.h>
#include "wireless.h"
#include "lpm.h"
#include "lpm_stm32f401.h"
#include "config.h"
#include "hal.h"

static pm_t power_mode = PM_RUN;

void lpm_post_enter_low_power(void) {
    /*  USB D+/D- */
    palSetLineMode(A12, PAL_MODE_INPUT_PULLDOWN);
    palSetLineMode(A11, PAL_MODE_INPUT_PULLDOWN);
}

void lpm_pre_wakeup(void) {
    /*  USB D+/D- */
#if (HAL_USE_USB == TRUE)
    palSetLineMode(A11, PAL_STM32_OTYPE_PUSHPULL | PAL_STM32_OSPEED_HIGHEST | PAL_STM32_PUPDR_FLOATING | PAL_MODE_ALTERNATE(10U));
    palSetLineMode(A12, PAL_STM32_OTYPE_PUSHPULL | PAL_STM32_OSPEED_HIGHEST | PAL_STM32_PUPDR_FLOATING | PAL_MODE_ALTERNATE(10U));
#endif

    /* SPI */
#if (HAL_USE_SPI == TRUE)
    palSetLineMode(SPI_SCK_PIN, PAL_MODE_ALTERNATE(5));
    if (SPI_MOSI_PIN != NO_PIN) {
        palSetLineMode(SPI_MOSI_PIN, PAL_MODE_ALTERNATE(5));
    }
    if (SPI_MISO_PIN != NO_PIN) {
        palSetLineMode(SPI_MISO_PIN, PAL_MODE_ALTERNATE(5));
    }
#endif
}

bool lpm_set(pm_t mode) {
    bool ret = true;

    switch (mode) {
        case PM_SLEEP:
            /* Wake source: Any interrupt or event */
            if (power_mode != PM_RUN)
                ret = false;
            else
                SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;
            break;

        case PM_STOP:
            /* Wake source: Reset pin, all I/Os, BOR, PVD, PVM, RTC, LCD, IWDG,
               COMPx, USARTx, LPUART1, I2Cx, LPTIMx, USB, SWPMI */
            if (power_mode != PM_RUN)
                ret = false;
            else {
                SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;
                PWR->CR |=
#if STOP_MODE_MAIN_REGULATOR_LOW_VOLTAGE
                    PWR_CR_MRLVDS |
#endif
#if STOP_MODE_LOW_POWER_REGULATOR_LOW_VOLTAG
                    PWR_CR_LPLVDS |
#endif
#if STOP_MODE_FLASH_POWER_DOWN
                    PWR_CR_FPDS |
#endif
#if STOP_MODE_LOW_POWER_DEEPSLEEP
                    PWR_CR_LPDS |
#endif
                    0;
            }
            break;

        case PM_STANDBY:
            if (power_mode != PM_RUN)
                ret = false;
            else {
                SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;
            }
            break;

        case PM_RUN:
            SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;
            break;

        default:
            ret = false;
            break;
    }
    if (ret) power_mode = mode;

    return ret;
}

void lpm_standby(pm_t mode) {
#if STM32_HSE_ENABLED
    /* Switch to HSI */
    RCC->CFGR = (RCC->CFGR & (~STM32_SW_MASK)) | STM32_SW_HSI;
    while ((RCC->CFGR & RCC_CFGR_SWS) != (STM32_SW_HSI << 2))
        ;

    /* Set HSE off  */
    RCC->CR &= ~RCC_CR_HSEON;
    while ((RCC->CR & RCC_CR_HSERDY))
        ;

    /* To avoid power consumption of floating GPIO */
    palSetLineMode(H0, PAL_MODE_INPUT_PULLDOWN);
    palSetLineMode(H1, PAL_MODE_INPUT_PULLDOWN);
#endif

    /* Keep an edge arriving after the level check pending until WFI. If the
     * edge was already serviced, the held-low level still aborts STOP. */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (!lpm_wakeup_pending()) {
        __DSB();
        __WFI();
        __ISB();
    }

    SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;
    __set_PRIMASK(primask);
}

void lpm_wakeup_init(void) {
    gpio_write_pin_low(LKBT51_INT_OUTPUT_PIN);

    /* The startup clock initializer clears APB1ENR and PWR->CR. A radio-only
     * wake skips halInit(), so retain the enabled peripheral clocks (TIM2 in
     * particular) and the RTC/PVD access policy without resetting peripherals
     * or their counters. Keep IRQs out of the partially restored clock tree. */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    uint32_t apb1_enr = RCC->APB1ENR;
    uint32_t pwr_cr = PWR->CR & (PWR_CR_DBP | PWR_CR_PVDE | PWR_CR_PLS);
    stm32_clock_init();
    RCC->APB1ENR |= apb1_enr;
    (void)RCC->APB1ENR;
    PWR->CR |= pwr_cr;
    (void)PWR->CR;
    __DSB();
    __set_PRIMASK(primask);

    gpio_write_pin_high(LKBT51_INT_OUTPUT_PIN);
}

void usb_power_connect(void) {}

void usb_power_disconnect(void) {}
