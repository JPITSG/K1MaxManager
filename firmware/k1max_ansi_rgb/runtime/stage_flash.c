// SPDX-License-Identifier: GPL-2.0-or-later
// STM32F401 sector 5 only. Deliberately no erase or option-byte operations.
#include "quantum.h"
#include "stage.h"
#include "battery.h"
#include "lpm.h"

extern const uint8_t __stage_start__[];
#define STAGE_BASE 0x08020000u
#define STAGE_ERRORS (FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR | FLASH_SR_RDERR)

const uint8_t *stage_storage(void) {
    // Only documented F401 densities with a complete sector 5.
    // Reject smaller parts and unprogrammed size registers.
    uint16_t kib = *(volatile const uint16_t *)FLASHSIZE_BASE;
    // Slot B executes from sector 5. Never allow the radio staging test there.
    if (SCB->VTOR != 0x08008000u) return NULL;
    if ((uintptr_t)__stage_start__ != STAGE_BASE || (kib != 256 && kib != 384 && kib != 512)) return NULL;
    return (const uint8_t *)STAGE_BASE;
}

bool stage_power_ok(void) {
    return usb_power_connected() || (!battery_is_empty() && !battery_is_critical_low() &&
                                     battery_voltage_recent() && battery_get_percentage() >= 30);
}

static bool wait_idle(void) {
    for (unsigned i = 0; i < 100000; ++i)
        if (!(FLASH->SR & FLASH_SR_BSY)) return true;
    return false;
}

// Keep the unlocked interval short. This runs on the QMK main thread,
// never from an IRQ. Use x8 parallelism, with interrupts restored between
// small groups. Flush the flash data cache before comparing against flash.
static bool program_group(volatile uint8_t *dest, const uint8_t *src, unsigned n) {
    if ((FLASH->SR & FLASH_SR_BSY) || !(FLASH->CR & FLASH_CR_LOCK)) return false;
    FLASH->KEYR = 0x45670123u;
    FLASH->KEYR = 0xCDEF89ABu;
    if (FLASH->CR & FLASH_CR_LOCK) return false;
    FLASH->SR = STAGE_ERRORS | FLASH_SR_EOP;
    FLASH->CR = FLASH_CR_PG;
    bool ok = true;
    for (unsigned i = 0; i < n; ++i) {
        uint8_t old = dest[i];
        if (old == src[i]) continue;
        if (old != 0xFF) { ok = false; break; }
        dest[i] = src[i];
        __DSB();
        if (!wait_idle() || (FLASH->SR & STAGE_ERRORS)) { ok = false; break; }
    }
    FLASH->CR = FLASH_CR_LOCK;
    FLASH->SR = STAGE_ERRORS | FLASH_SR_EOP;
    uint32_t acr = FLASH->ACR;
    if (acr & FLASH_ACR_DCEN) {
        FLASH->ACR = acr & ~FLASH_ACR_DCEN;
        FLASH->ACR = (acr & ~FLASH_ACR_DCEN) | FLASH_ACR_DCRST;
        FLASH->ACR = acr & ~FLASH_ACR_DCEN;
        FLASH->ACR = acr;
    }
    __DSB();
    return ok;
}

bool stage_program(uint32_t offset, const uint8_t *data, uint32_t length) {
    if (!stage_storage() || offset >= STAGE_SLOT || length > STAGE_SLOT-offset || !stage_power_ok()) return false;
    while (length) {
        unsigned n = length < 8 ? length : 8;
        uint32_t irq = __get_PRIMASK();
        __disable_irq();
        bool ok = program_group((volatile uint8_t *)(STAGE_BASE + offset), data, n);
        __set_PRIMASK(irq);
        if (!ok) return false;
        length -= n;
        offset += n;
        data += n;
    }
    return true;
}
