// SPDX-License-Identifier: GPL-2.0-or-later
#include "packet.h"

bool k1_packet_valid(const uint8_t *data, size_t available, uint8_t marker) {
    if (!data || available < 8 || data[0] != 0xAA || data[1] != marker) return false;
    size_t length = data[2];
    if ((uint8_t)(data[2] ^ data[3]) != 0xFF || length < 3 || length > available - 5) return false;
    uint16_t checksum = 0;
    for (size_t i = 0; i < length - 2; ++i) checksum += data[5 + i];
    return data[5 + length - 2] == (checksum & 0xFF) && data[5 + length - 1] == (checksum >> 8);
}
