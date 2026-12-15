// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "marker.h"

// Only the trial image can confirm itself. A stuck or interrupted startup
// leaves an attempted, unconfirmed record, causing rollback at next reset.
__attribute__((noinline, used)) static void k1_confirm_startup(void) {
    if (SCB->VTOR != K1_ALTERNATE) return;
    const volatile uint8_t *slot = (const volatile uint8_t *)K1_SECONDARY;
    if (slot[K1_ATTEMPT] != 0 || slot[K1_CONFIRM] != 0xFF) return;
    __disable_irq();
    k1_mark(K1_CONFIRM);
    NVIC_SystemReset(); // on write failure the loader falls back to A
}
