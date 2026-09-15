#pragma once
void eeconfig_init_rgb_matrix(void);
void eeconfig_flag_rgb_matrix(bool write);
void eeconfig_flush_rgb_matrix(bool force);
#define EECONFIG_DEBOUNCE_HELPER(...)
