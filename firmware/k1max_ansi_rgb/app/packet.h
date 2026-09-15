// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Validate the five-byte radio header and trailing little-endian checksum
 * before the caller indexes any command/event payload. */
bool k1_packet_valid(const uint8_t *data, size_t available, uint8_t marker);
