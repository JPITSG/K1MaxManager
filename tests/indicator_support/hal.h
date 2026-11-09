#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#define TRUE 1
#define FALSE 0
#ifndef HAL_USE_SPI
#    define HAL_USE_SPI 1
#endif
#define PAL_MODE_INPUT_PULLUP 1
#define PAL_MODE_INPUT_PULLDOWN 2
#define PAL_MODE_OUTPUT_PUSHPULL 3
#define PAL_MODE_INPUT_ANALOG 4
#define PAL_MODE_ALTERNATE(n) (n)
#define PAL_EVENT_MODE_BOTH_EDGES 3
#define PAL_EVENT_MODE_FALLING_EDGE 2
#define PAL_PORT(n) (n)
#define PAL_PAD(n) (n)
#define SPI_CR1_MSTR 1
#define SPI_CR1_BR_1 2
#define SPI_CR1_BR_0 4
#define SPI_UNINIT 0
#define SPI_STOP 1
#define SPI_READY 2
#define NO_PIN 255
#define MATRIX_ROW_PINS {20,21,22,23,24,25}
#define MATRIX_COL_PINS {30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46}
typedef struct { int state; } SPIDriver;
typedef struct {
    bool circular, slave;
    void *data_cb, *error_cb;
    uint8_t ssport, sspad;
    uint32_t cr1, cr2;
} SPIConfig;
extern SPIDriver SPID1;
void spiInit(void);
void spiStart(SPIDriver *driver, const SPIConfig *config);
void spiStop(SPIDriver *driver);
void spiSelect(SPIDriver *driver);
void spiUnselect(SPIDriver *driver);
void spiUnselectI(SPIDriver *driver);
void spiSend(SPIDriver *driver, size_t length, const void *data);
void spiExchange(SPIDriver *driver, size_t length, const void *tx, void *rx);
void palSetLineMode(uint8_t pin, unsigned mode);
void palWriteLine(uint8_t pin, bool high);
void gpio_write_pin_low(uint8_t pin);
void gpio_write_pin_high(uint8_t pin);
bool gpio_read_pin(uint8_t pin);
void gpio_set_pin_input_high(uint8_t pin);
void palEnableLineEvent(uint8_t pin, unsigned mode);
void palDisableLineEvent(uint8_t pin);
typedef void (*palcallback_t)(void *);
void osalSysLock(void);
void osalSysUnlock(void);
void palEnableLineEventI(uint8_t pin, unsigned mode);
void palSetLineCallbackI(uint8_t pin, palcallback_t cb, void *arg);
typedef struct { uint32_t year, month, day, dayofweek, millisecond, dstflag; } RTCDateTime;
extern int RTCD1;
void rtcGetTime(int *driver, RTCDateTime *time);
void rtcSetTime(int *driver, const RTCDateTime *time);
void halInit(void);
void stm32_clock_init(void);
extern struct test_scb { uint32_t SCR; } test_scb;
extern struct test_pwr { uint32_t CR; } test_pwr;
extern struct test_rcc { uint32_t APB1ENR, APB1LPENR, APB2ENR, APB2LPENR; } test_rcc;
#define SCB (&test_scb)
#define PWR (&test_pwr)
#define RCC (&test_rcc)
#define SCB_SCR_SLEEPDEEP_Msk 4
#define PWR_CR_MRLVDS 1
#define PWR_CR_LPLVDS 2
#define PWR_CR_FPDS 4
#define PWR_CR_LPDS 8
#define PWR_CR_PVDE (1U << 4)
#define PWR_CR_PLS (7U << 5)
#define PWR_CR_DBP (1U << 8)
#define RCC_APB1ENR_TIM2EN (1U << 0)
#define RCC_APB1ENR_TIM5EN (1U << 3)
#define RCC_APB1ENR_PWREN (1U << 28)
#define RCC_APB2ENR_SPI1EN (1U << 12)
#define RCC_APB2ENR_SYSCFGEN (1U << 14)
uint32_t __get_PRIMASK(void);
void __disable_irq(void);
void __set_PRIMASK(uint32_t value);
void __DSB(void);
void __WFI(void);
void __ISB(void);
