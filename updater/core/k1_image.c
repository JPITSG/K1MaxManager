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

#include "../../firmware/k1max_ansi_rgb/app/stage_hash.h"

void k1_sha256(const uint8_t *data, size_t length, uint8_t digest[32]) {
    stage_sha256(data, length, digest);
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

static const char *check_factory(const uint8_t *data, size_t body) {
    // All offsets are relative to the wired image at 0x08000000.
    const uint8_t *policy = data + 0x3F00;
    uint32_t entry = le32(data+4);
    if (le32(data) != 0x2000FFC0 || !(entry & 1) || entry < 0x08000040 || entry >= 0x08003F00)
        return "Invalid recovery loader vectors";
    uint8_t hash[32];
    k1_sha256(data, 0x3FE0, hash);
    if (memcmp(hash, data+0x3FE0, 32)) return "Damaged recovery loader";
    if (body <= 0x8400 || body > 0x20000 || !le32(policy+8) || le32(policy+8) > 9999 ||
        le32(policy+12) != body-0x8000 || le32(policy+16) <= 1024 || le32(policy+16) > 96*1024 || le32(policy+20) > 1)
        return "Invalid recovery layout";
    uint32_t stack = le32(data+0x8000), reset = le32(data+0x8004);
    if (stack <= 0x20000000u || stack > 0x20010000u || (stack & 7) ||
        !(reset & 1) || reset < 0x08008400u || reset >= K1_KB_FLASH_BASE+body)
        return "Invalid factory application vectors";
    k1_sha256(data+0x8000, body-0x8000, hash);
    if (memcmp(hash, policy+24, 32)) return "Factory application digest mismatch";
    return NULL;
}

const char *k1_keyboard_image_check(const uint8_t *data, size_t length, size_t *body_length) {
    /* Mirrors scripts/manage.py validate_binary, plus the suffix target. */
    if (length <= 32768 || length > 256 * 1024 + 16) return "Keyboard image does not fit the STM32F401 flash layout";
    uint32_t stack = le32(data), reset = le32(data + 4);
    if (!(stack > 0x20000000u && stack <= 0x20010000u && stack % 8 == 0)) return "Keyboard image has an invalid stack pointer";
    if (!memcmp(data+0x3F00, "K1BOOT4", 8)) {
        const char *error = check_factory(data, length-16);
        if (error) return error;
    } else if (!((reset & 1) && reset >= 0x08008000u && reset < K1_KB_FLASH_BASE + length - 16))
        return "Keyboard image has an invalid reset vector";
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
