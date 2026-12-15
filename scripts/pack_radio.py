# SPDX-License-Identifier: GPL-2.0-or-later
"""Independent 4 KiB fixed-Huffman DEFLATE records for the STM32."""
import struct
import zlib


def pack(image):
    result = bytearray()
    for pos in range(0, len(image), 4096):
        block = image[pos:pos+4096]
        encoder = zlib.compressobj(9, zlib.DEFLATED, -12, zlib.DEF_MEM_LEVEL, zlib.Z_FIXED)
        data = encoder.compress(block) + encoder.flush()
        # A single final fixed block, or the original bytes with a raw flag.
        if len(data) >= len(block) or data[0] & 7 != 3:
            result.extend(struct.pack('<H', len(block) | 0x8000) + block)
        else:
            if zlib.decompress(data, -12) != block:
                raise ValueError('Radio record compression failed')
            result.extend(struct.pack('<H', len(data)) + data)
    if not 47*1024 < len(result) <= 68*1024:
        raise ValueError(f'Radio package exceeds the reserved memory layout ({len(result)} bytes)')
    return bytes(result)
