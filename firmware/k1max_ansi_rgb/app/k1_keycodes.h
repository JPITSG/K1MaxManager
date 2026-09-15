// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "keychron_common.h"

enum k1_layers { MAC_BASE, MAC_FN, WIN_BASE, WIN_FN };
/* Keep the custom keycode ABI of the original default keymap. */
enum k1_keycodes { FN_LOGGING = SAFE_RANGE, RGB_CYCLE };
