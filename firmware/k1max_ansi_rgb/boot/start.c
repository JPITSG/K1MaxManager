// SPDX-License-Identifier: GPL-2.0-or-later
// Cold-reset entry. No RTOS, writable globals, peripheral initialization or
// clock changes on the normal boot path. Stack avoids QMK's top-of-RAM flag.
#include "stm32f401xc.h"
#include "marker.h"
#include "stage_hash.h"

__attribute__((noreturn)) void boot_reset(void);
static void fault(void) { NVIC_SystemReset(); }

__attribute__((used, section(".vectors")))
const uintptr_t initial_vectors[16] = {
    K1_BOOT_STACK, (uintptr_t)boot_reset, [2 ... 15] = (uintptr_t)fault
};

static bool record_attempt(void) { return k1_mark(K1_ATTEMPT); }

static void trial_watchdog(void) {
    // Only the first start of B. A successful confirmation triggers another
    // reset to stop the software-started watchdog before normal STOP use.
    IWDG->KR = 0xCCCC;
    IWDG->KR = 0x5555;
    IWDG->PR = 6;
    IWDG->RLR = 4095;
    for (unsigned i = 0; i < 1000000 && IWDG->SR; ++i) {}
    if (IWDG->SR) NVIC_SystemReset();
    IWDG->KR = 0xAAAA;
}

__attribute__((noreturn)) static void jump(uint32_t base) {
    const uint32_t *vectors = (const uint32_t *)base;
    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL = 0;
    for (unsigned i = 0; i < 8; ++i) {
        NVIC->ICER[i] = UINT32_MAX;
        NVIC->ICPR[i] = UINT32_MAX;
    }
    if (base == K1_ROM) {
        RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
        (void)RCC->APB2ENR;
        SYSCFG->MEMRMP = SYSCFG_MEMRMP_MEM_MODE_0;
    }
    SCB->VTOR = base;
    __DSB();
    __ISB();
    // Nothing may access the previous stack after the MSP change.
    __asm volatile("msr msp, %0\n"
                   "cpsie i\n"
                   "bx %1" :: "r"(vectors[0]), "r"(vectors[1]) : "memory");
    __builtin_unreachable();
}

void boot_reset(void) {
    __disable_irq();
    volatile uint32_t *request = (volatile uint32_t *)K1_DFU_FLAG;
    if (*request == 0xDEADBEEFu) {
        *request = 0;
        jump(K1_ROM);
    }
    uint8_t digest[32];
    stage_sha256((const uint8_t *)K1_BASE, K1_SELF_HASH-K1_BASE, digest);
    if (memcmp(digest, (const void *)K1_SELF_HASH, sizeof(digest))) jump(K1_ROM);
    uint16_t kib = *(volatile const uint16_t *)FLASHSIZE_BASE;
    const uint8_t *b = (kib == 256 || kib == 384 || kib == 512) ? (const uint8_t *)K1_SECONDARY : NULL;
    k1_choice choice = k1_choose((const k1_boot_policy *)K1_DESCRIPTOR,
                                 (const uint8_t *)K1_FACTORY, b, record_attempt, (const k1_owner *)K1_KEY);
    if (choice == BOOT_ROM) jump(K1_ROM);
    if (choice == BOOT_TRIAL) trial_watchdog();
    jump(choice == BOOT_FACTORY ? K1_FACTORY : K1_ALTERNATE);
}
