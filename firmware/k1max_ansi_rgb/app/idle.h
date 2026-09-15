// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Called around one complete QMK main-loop iteration. */
void k1_idle_begin(void);
void k1_idle_task(void);

/* Implemented in the pinned ChibiOS timer and sym_defer_g debounce backend. */
uint32_t k1_idle_next_tick(void);
bool k1_debounce_active(void);
