// SPDX-License-Identifier: GPL-2.0-or-later
// STM32F401 sector 5 only. Does not change option bytes or QMK settings.
#include "quantum.h"
#include "radio_install.h"
#include "../boot/marker.h"
#include "battery.h"
#include "lpm.h"

extern const uint8_t __stage_start__[];
#define STAGE_BASE 0x08020000u
#define STAGE_ERRORS (FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR | FLASH_SR_RDERR)

static const uint8_t *secondary(void) {
    // Only documented F401 densities with a complete sector 5.
    // Reject smaller parts and unprogrammed size registers.
    uint16_t kib = *(volatile const uint16_t *)FLASHSIZE_BASE;
    if ((uintptr_t)__stage_start__ != STAGE_BASE || (kib != 256 && kib != 384 && kib != 512)) return NULL;
    return (const uint8_t *)STAGE_BASE;
}

const uint8_t *stage_storage(void) {
    // All erase and bulk write operations require the wired application.
    return SCB->VTOR == K1_FACTORY ? secondary() : NULL;
}

ota_device ota_board(void) {
    uint16_t v = DEVICE_VER;
    unsigned generation = (v >> 12)*1000 + ((v >> 8)&15)*100 + ((v >> 4)&15)*10 + (v&15);
    return (ota_device){(const k1_boot_policy *)K1_DESCRIPTOR, (const k1_owner *)K1_KEY,
                        (const uint8_t *)K1_FACTORY, secondary(), generation, SCB->VTOR == K1_ALTERNATE};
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

// Flush cached flash before any readback or jump to new instructions.
static void finish_flash(void) {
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
    finish_flash();
    return ok;
}

static bool program_bytes(uint32_t offset, const uint8_t *data, uint32_t length) {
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

bool stage_program(uint32_t offset, const uint8_t *data, uint32_t length) {
    if (!stage_storage() || offset >= STAGE_SLOT || length > STAGE_SLOT-offset || !stage_power_ok()) return false;
    return program_bytes(offset,data,length);
}

bool ota_erase(void) {
    // F401 single-bank flash stalls instruction fetch during sector erase.
    // The sender waits for readback before sending the first image block.
    if (!stage_storage() || !stage_power_ok()) return false;
    uint32_t irq = __get_PRIMASK();
    __disable_irq();
    bool ok = false;
    if (!(FLASH->SR & FLASH_SR_BSY) && (FLASH->CR & FLASH_CR_LOCK)) {
        FLASH->KEYR = 0x45670123u;
        FLASH->KEYR = 0xCDEF89ABu;
        if (!(FLASH->CR & FLASH_CR_LOCK)) {
            FLASH->SR = STAGE_ERRORS | FLASH_SR_EOP;
            FLASH->CR = FLASH_CR_SER | (5u << FLASH_CR_SNB_Pos);
            FLASH->CR |= FLASH_CR_STRT;
            __DSB();
            ok = wait_idle() && !(FLASH->SR & STAGE_ERRORS);
            finish_flash();
        }
    }
    __set_PRIMASK(irq);
    return ok;
}

bool ota_retire(void) {
    if (SCB->VTOR != K1_ALTERNATE || !secondary() || !stage_power_ok()) return false;
    uint32_t irq = __get_PRIMASK();
    __disable_irq();
    bool ok = k1_mark(K1_RETIRED);
    __set_PRIMASK(irq);
    return ok;
}

static uint32_t restart_at;
static bool restarting;

bool ota_restarting(void) { return restarting; }

void ota_schedule_restart(void) {
    restart_at = timer_read32();
    restarting = true;
}

void ota_restart_task(void) {
    // Give the radio time to publish its ACK. A lost ACK is resolved by
    // rediscovering the keyboard and querying the confirmed slot.
    if (restarting && timer_elapsed32(restart_at) >= 500) NVIC_SystemReset();
}

// Radio staging is exclusively in the unused end of sector 5, beyond the
// last byte of the executing B link. No erase is allowed from B.
bool rf_power_ok(void) {
    return usb_power_connected() || (!battery_is_empty() && !battery_is_critical_low() &&
                                     battery_voltage_recent() && battery_get_percentage() >= 60);
}

extern const uint8_t __flash2_free__[];
bool rf_program(unsigned offset,const uint8_t *data,unsigned length) {
    if (!secondary() || offset>=RF_FLASH || length>RF_FLASH-offset || !rf_power_ok() ||
        (SCB->VTOR!=K1_FACTORY && SCB->VTOR!=K1_ALTERNATE) ||
        (uintptr_t)__flash2_free__ > STAGE_BASE+RF_TAIL) return false;
    return program_bytes(RF_TAIL+offset,data,length);
}
