#pragma once
#include "../idle_support/quantum.h"
#define ROW2COL 1
#define COL2ROW 0
#define DIODE_DIRECTION ROW2COL
#define MATRIX_ROW_SHIFTER ((matrix_row_t)1)
#define NO_PIN 255
typedef struct {
    volatile uint32_t MODER, OTYPER, OSPEEDR, PUPDR, IDR, ODR;
    union { volatile uint32_t W; } BSRR;
} stm32_gpio_t;
extern stm32_gpio_t test_gpio[4];
#define GPIOA (&test_gpio[0])
#define GPIOB (&test_gpio[1])
#define GPIOC (&test_gpio[2])
#define GPIOD (&test_gpio[3])
#define PAL_PORT(pin) (&test_gpio[(pin)/16])
#define PAL_PAD(pin) ((pin)%16)
typedef struct { volatile uint32_t CR1, DIER, PSC, ARR, EGR, SR, CCR1, CNT; } test_timer_t;
typedef struct { volatile uint32_t SCR; } test_scb_t;
typedef struct { volatile uint32_t APB2ENR; } test_rcc_t;
extern test_timer_t test_timer;
extern test_scb_t test_scb;
extern test_rcc_t test_rcc;
#define TIM11 (&test_timer)
#define SCB (&test_scb)
#define RCC (&test_rcc)
#define TIM_CR1_CEN 1
#define TIM_EGR_UG 1
#define TIM_SR_CC1IF 2
#define TIM_DIER_CC1IE 2
#define RCC_APB2ENR_TIM11EN (1U<<18)
#define SCB_SCR_SLEEPDEEP_Msk 4
#define SCB_SCR_SEVONPEND_Msk 16
#define STM32_TIMCLK2 48000000
#define STM32_ST_USE_TIMER 2
#define TIM1_TRG_COM_TIM11_IRQn 26
uint32_t __get_IPSR(void);
uint32_t __get_PRIMASK(void);
uint32_t __get_BASEPRI(void);
void __DSB(void);
void __WFE(void);
bool NVIC_GetEnableIRQ(int irq);
bool NVIC_GetPendingIRQ(int irq);
void NVIC_ClearPendingIRQ(int irq);
void rccEnableTIM11(bool lp);
void rccResetTIM11(void);
void rccDisableTIM11(void);
void matrix_init_custom(void);
bool matrix_scan_custom(matrix_row_t *matrix);
#define gpio_set_pin_output(pin) gpio_set_pin_output_push_pull(pin)
void gpio_write_pin_high(pin_t pin);
