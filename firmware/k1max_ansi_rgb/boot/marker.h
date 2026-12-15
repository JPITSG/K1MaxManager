// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "layout.h"

// Both transitions program a single previously blank byte. Never erase,
// change option bytes, or take an address from the staged object.
static inline bool k1_mark(uint32_t offset) {
    if (offset != K1_ATTEMPT && offset != K1_CONFIRM && offset != K1_RETIRED) return false;
    volatile uint8_t *dest = (volatile uint8_t *)(K1_SECONDARY + offset);
    if (*dest != 0xFF || (FLASH->SR & FLASH_SR_BSY) || !(FLASH->CR & FLASH_CR_LOCK)) return false;
    FLASH->KEYR = 0x45670123u;
    FLASH->KEYR = 0xCDEF89ABu;
    if (FLASH->CR & FLASH_CR_LOCK) return false;
    const uint32_t errors = FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR | FLASH_SR_RDERR;
    FLASH->SR = errors | FLASH_SR_EOP;
    FLASH->CR = FLASH_CR_PG;
    *dest = 0;
    __DSB();
    for (unsigned i = 0; i < 100000 && (FLASH->SR & FLASH_SR_BSY); ++i) {}
    uint32_t status = FLASH->SR;
    FLASH->CR = FLASH_CR_LOCK;
    FLASH->SR = errors | FLASH_SR_EOP;
    uint32_t acr = FLASH->ACR;
    if (acr & FLASH_ACR_DCEN) {
        FLASH->ACR = acr & ~FLASH_ACR_DCEN;
        FLASH->ACR = (acr & ~FLASH_ACR_DCEN) | FLASH_ACR_DCRST;
        FLASH->ACR = acr & ~FLASH_ACR_DCEN;
        FLASH->ACR = acr;
    }
    __DSB();
    return !(status & (errors | FLASH_SR_BSY)) && *dest == 0;
}
