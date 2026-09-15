// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>

/* Own TIM11 only for one synchronous matrix frame. A false begin leaves
 * hardware untouched; the caller must use the original polled delay. */
bool k1_scan_wait_begin(void);
void k1_scan_wait_arm(void);
void k1_scan_wait_finish(void);
void k1_scan_wait_end(void);
