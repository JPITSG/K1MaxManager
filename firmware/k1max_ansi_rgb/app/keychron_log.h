// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
void keychron_log(const char *message);
void keychron_log_toggle(void);
bool keychron_log_is_enabled(void);
void k1_diagnostics_cancel(void);
