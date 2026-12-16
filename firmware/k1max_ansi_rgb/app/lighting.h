// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "quantum.h"

bool k1_lighting_process(uint16_t keycode, keyrecord_t *record);
bool k1_remote_rgb(bool on);
void k1_hints_render(void);
bool k1_fn_active(void);
bool k1_green_active(void);
bool k1_overlay_active(void);
void k1_rgb_keypress(void);
void k1_rgb_wait_for_key(void);
uint8_t k1_rgb_effect(uint8_t effect);
/* Renderer-only effect id for the black base under overlays; never stored. */
#define K1_RGB_EFFECT_OVERLAY RGB_MATRIX_EFFECT_MAX
bool k1_rgb_overlay_render(effect_params_t *params);
uint8_t k1_rgb_frame_interval(void);
bool k1_rgb_work_pending(void);
void k1_rgb_reinitialize_driver(void);
void k1_power_activity(void);
bool k1_power_idle(void);
bool k1_diagnostics_busy(void);
void k1_diagnostics_task(void);
