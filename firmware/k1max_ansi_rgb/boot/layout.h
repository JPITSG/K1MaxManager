// SPDX-License-Identifier: MIT OR GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// No install-time copy. Both images execute at their own link addresses.
enum {
    K1_BASE       = 0x08000000,
    K1_KEY        = 0x08003C00,
    K1_DESCRIPTOR = 0x08003F00,
    K1_SELF_HASH  = 0x08003FE0,
    K1_FACTORY    = 0x08008000,
    K1_SECONDARY  = 0x08020000,
    K1_ALTERNATE  = 0x08020400,
    K1_SLOT_SIZE  = 96 * 1024,
    K1_ROM        = 0x1FFF0000,
    K1_BOOT_STACK = 0x2000FFC0,
    K1_DFU_FLAG   = 0x2000FFFC,
    K1_COMMIT     = 320,
    K1_ATTEMPT    = 324,
    K1_CONFIRM    = 325,
    K1_RETIRED    = 326,
};

typedef struct {
    uint32_t modulus[64], rr[64], n0inv;
} k1_owner;

typedef struct {
    uint8_t tag[8];
    uint32_t version, a_size, b_size, owner;
    uint8_t a_hash[32], b_hash[32];
} k1_boot_policy;

typedef struct {
    uint8_t tag[8];
    uint16_t vid, pid;
    uint32_t link, length, version, base_version, format;
    uint8_t hash[32];
} k1_candidate;

typedef enum { BOOT_ROM, BOOT_FACTORY, BOOT_TRIAL, BOOT_ALTERNATE } k1_choice;
typedef bool (*k1_mark_attempt)(void);
k1_choice k1_choose(const k1_boot_policy *policy, const uint8_t *factory, const uint8_t *secondary,
                    k1_mark_attempt mark, const k1_owner *owner);
