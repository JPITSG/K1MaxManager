// SPDX-License-Identifier: GPL-2.0-or-later
#include "k1core.h"
#include <stdio.h>
#include <string.h>

static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* ---- Versions ----------------------------------------------------------- */

static const char *parse_number(const char *s, unsigned limit, uint8_t *out) {
    unsigned value = 0, digits = 0;
    while (*s >= '0' && *s <= '9') {
        value = value * 10 + (unsigned)(*s++ - '0');
        if (++digits > 2 || value > limit) return NULL;
    }
    if (!digits) return NULL;
    *out = (uint8_t)value;
    return s;
}

bool k1_version_parse(const char *text, k1_version *out) {
    k1_version v;
    if (!text) return false;
    if (*text == 'v') ++text;
    if (!(text = parse_number(text, 99, &v.major)) || *text++ != '.') return false;
    if (!(text = parse_number(text, 99, &v.minor)) || *text++ != '.') return false;
    if (!(text = parse_number(text, 99, &v.patch)) || *text) return false;
    *out = v;
    return true;
}

void k1_version_format(k1_version v, char out[12]) {
    snprintf(out, 12, "%u.%u.%u", v.major, v.minor, v.patch);
}

int k1_version_compare(k1_version a, k1_version b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    return 0;
}

bool k1_version_from_bcd(uint16_t bcd, k1_version *out) {
    unsigned tens = bcd >> 12, ones = (bcd >> 8) & 15, minor = (bcd >> 4) & 15, patch = bcd & 15;
    if (tens > 9 || ones > 9 || minor > 9 || patch > 9) return false;
    out->major = (uint8_t)(tens * 10 + ones);
    out->minor = (uint8_t)minor;
    out->patch = (uint8_t)patch;
    return true;
}

/* ---- CRC-32 and SHA-256 ------------------------------------------------- */

uint32_t k1_crc32_update(uint32_t crc, const uint8_t *data, size_t length) {
    while (length--) {
        crc ^= *data++;
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320u : 0);
    }
    return crc;
}

static const uint32_t sha_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void sha_block(uint32_t h[8], const uint8_t *p) {
    uint32_t w[64], s[8];
    for (int i = 0; i < 16; ++i) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    memcpy(s, h, sizeof(s));
    for (int i = 0; i < 64; ++i) {
        uint32_t t1 = s[7] + (ror(s[4], 6) ^ ror(s[4], 11) ^ ror(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + sha_k[i] + w[i];
        uint32_t t2 = (ror(s[0], 2) ^ ror(s[0], 13) ^ ror(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        memmove(s + 1, s, 7 * sizeof(uint32_t));
        s[4] += t1;
        s[0] = t1 + t2;
    }
    for (int i = 0; i < 8; ++i) h[i] += s[i];
}

void k1_sha256(const uint8_t *data, size_t length, uint8_t digest[32]) {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t tail[128] = {0};
    size_t full = length & ~(size_t)63, rest = length - full;
    for (size_t i = 0; i < full; i += 64) sha_block(h, data + i);
    if (rest) memcpy(tail, data + full, rest);
    tail[rest] = 0x80;
    size_t blocks = rest < 56 ? 1 : 2;
    uint64_t bits = (uint64_t)length * 8;
    for (int i = 0; i < 8; ++i) tail[blocks * 64 - 1 - i] = (uint8_t)(bits >> (8 * i));
    for (size_t i = 0; i < blocks; ++i) sha_block(h, tail + i * 64);
    for (int i = 0; i < 8; ++i) {
        digest[i * 4] = (uint8_t)(h[i] >> 24);
        digest[i * 4 + 1] = (uint8_t)(h[i] >> 16);
        digest[i * 4 + 2] = (uint8_t)(h[i] >> 8);
        digest[i * 4 + 3] = (uint8_t)h[i];
    }
}

void k1_hex(const uint8_t *data, size_t length, char *out) {
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < length; ++i) {
        out[i * 2] = digits[data[i] >> 4];
        out[i * 2 + 1] = digits[data[i] & 15];
    }
    out[length * 2] = 0;
}

/* ---- Images ------------------------------------------------------------- */

const char *k1_keyboard_image_check(const uint8_t *data, size_t length, size_t *body_length) {
    /* Mirrors scripts/manage.py validate_binary, plus the suffix target. */
    if (length <= 32768 || length > 256 * 1024 + 16) return "Keyboard image does not fit the STM32F401 flash layout";
    uint32_t stack = le32(data), reset = le32(data + 4);
    if (!(stack > 0x20000000u && stack <= 0x20010000u && stack % 8 == 0)) return "Keyboard image has an invalid stack pointer";
    if (!((reset & 1) && reset >= 0x08008000u && reset < K1_KB_FLASH_BASE + length - 16)) return "Keyboard image has an invalid reset vector";
    if (memcmp(data + length - 8, "UFD\x10", 4)) return "Keyboard image lacks a DFU suffix";
    if (le32(data + length - 4) != k1_crc32_update(0xFFFFFFFFu, data, length - 4)) return "Keyboard image DFU checksum mismatch";
    if (le16(data + length - 14) != 0xDF11 || le16(data + length - 12) != 0x0483) return "Keyboard image is not for the STM32 DFU bootloader";
    if (body_length) *body_length = length - 16;
    return NULL;
}

static const size_t radio_version_offsets[] = {0x16BAC, 0x16E34, 0x16EF9};

const char *k1_radio_image_check(const uint8_t *data, size_t length, const char *version) {
    /* Mirrors scripts/patch_radio.py validate_image and the C# updater. */
    if (length < 0x16F00 || length % 16 != 4) return "Radio image needs 16-byte blocks and a separate 4-byte CRC";
    if (memcmp(data + 8, "KNLT", 4) || data[6] != 0x5D || data[7] != 0x02) return "Not a Telink radio image";
    if (le32(data + 0x18) != length) return "Radio image length header mismatch";
    if (k1_crc32_update(0xFFFFFFFFu, data, length) != 0) return "Radio image CRC mismatch";
    if (!version || strlen(version) != 5) return "Radio version must be five characters";
    for (size_t i = 0; i < sizeof(radio_version_offsets) / sizeof(radio_version_offsets[0]); ++i) {
        if (memcmp(data + radio_version_offsets[i], version, 5)) return "Radio image version fields differ";
    }
    return NULL;
}

/* ---- DfuSe descriptors -------------------------------------------------- */

static bool parse_uint(const char **s, uint32_t *out, int base) {
    uint32_t value = 0;
    unsigned digits = 0;
    for (;; ++*s) {
        char c = **s;
        int d = c >= '0' && c <= '9' ? c - '0' : base == 16 && c >= 'a' && c <= 'f' ? c - 'a' + 10 :
                base == 16 && c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) break;
        if (value > (UINT32_MAX - (uint32_t)d) / (uint32_t)base) return false;
        value = value * (uint32_t)base + (uint32_t)d;
        ++digits;
    }
    *out = value;
    return digits > 0;
}

bool k1_dfuse_parse_layout(const char *text, k1_dfuse_layout *out) {
    /* "@Internal Flash  /0x08000000/04*016Kg,01*064Kg,01*128Kg" */
    memset(out, 0, sizeof(*out));
    if (!text || *text++ != '@') return false;
    const char *slash = strchr(text, '/');
    if (!slash) return false;
    size_t name = (size_t)(slash - text);
    while (name && text[name - 1] == ' ') --name;
    if (name >= sizeof(out->name)) name = sizeof(out->name) - 1;
    memcpy(out->name, text, name);
    const char *s = slash + 1;
    if (s[0] != '0' || (s[1] != 'x' && s[1] != 'X')) return false;
    s += 2;
    if (!parse_uint(&s, &out->base, 16) || *s++ != '/') return false;
    uint64_t address = out->base;
    for (;;) {
        uint32_t count, size;
        if (!parse_uint(&s, &count, 10) || *s++ != '*' || !parse_uint(&s, &size, 10)) return false;
        char unit = *s;
        if (unit == 'K') size *= 1024, ++s;
        else if (unit == 'M') size *= 1024 * 1024, ++s;
        else if (unit == ' ' || unit == 'B') ++s;
        char type = *s++;
        if (type < 'a' || type > 'g' || !count || !size) return false;
        for (uint32_t i = 0; i < count; ++i) {
            if (out->count == sizeof(out->sectors) / sizeof(out->sectors[0]) || address + size > UINT32_MAX) return false;
            out->sectors[out->count++] = (k1_sector){(uint32_t)address, size, (uint8_t)(type & 7)};
            address += size;
        }
        if (*s == ',') { ++s; continue; }
        return *s == 0 || *s == '/';
    }
}

bool k1_dfu_parse_config(const uint8_t *config, size_t length, k1_dfu_descriptor *out) {
    bool found = false, functional = false, in_dfu = false;
    memset(out, 0, sizeof(*out));
    for (size_t i = 0; i + 2 <= length;) {
        uint8_t size = config[i], type = config[i + 1];
        if (size < 2 || i + size > length) return false;
        if (type == 4 && size >= 9) {
            /* DFU mode: class 0xFE, subclass 1, protocol 2. Alternate 0 is flash. */
            in_dfu = config[i + 5] == 0xFE && config[i + 6] == 0x01 && config[i + 7] == 0x02;
            if (in_dfu && config[i + 3] == 0 && !found) {
                found = true;
                out->interface_number = config[i + 2];
                out->string_index = config[i + 8];
            }
        } else if (type == 0x21 && size >= 9 && !functional) {
            functional = true;
            out->transfer_size = le16(config + i + 5);
            out->dfu_version = le16(config + i + 7);
        }
        i += size;
    }
    return found && functional && out->transfer_size >= 64 && out->transfer_size <= 4096;
}
