// SPDX-License-Identifier: GPL-2.0-or-later
#include "k1_ota.h"
#include "../../firmware/k1max_ansi_rgb/boot/layout.h"
#include "../../firmware/k1max_ansi_rgb/app/stage_hash.h"
#include "../../firmware/k1max_ansi_rgb/app/rsa_verify.h"

// Precompute the Montgomery constants once at enrollment, just like
// scripts/boot.py. All inputs here are public. Both targets are little endian.
static void expand(k1_owner *key, const uint8_t be[256]) {
    uint8_t *le = (uint8_t *)key->modulus;
    for (unsigned i=0; i<256; ++i) le[i] = be[255-i];
    uint32_t inv = 1;
    for (unsigned i=0; i<5; ++i) inv *= 2 - key->modulus[0]*inv;
    key->n0inv = 0u - inv;
    key->rr[0] = 1;
    for (unsigned i=0; i<4096; ++i) {
        uint32_t carry = 0;
        for (unsigned j=0; j<64; ++j) {
            uint32_t word = key->rr[j];
            key->rr[j] = (word << 1) | carry;
            carry = word >> 31;
        }
        if (carry || ge_modulus(key->rr, key->modulus)) {
            uint64_t borrow = 0;
            for (unsigned j=0; j<64; ++j) {
                uint64_t d = (uint64_t)key->rr[j] - key->modulus[j] - borrow;
                key->rr[j] = (uint32_t)d;
                borrow = d >> 63;
            }
        }
    }
}

bool k1_enroll(uint8_t *image, size_t size, const uint8_t be[256], k1_sign_header sign, void *ctx) {
    if (!image || !be || !sign || !(be[0]&128) || !(be[255]&1) ||
        k1_keyboard_image_check(image, size, NULL) || memcmp(image+0x3F00,"K1BOOT4",8)) return false;
    k1_owner key = {0};
    expand(&key, be);
    uint8_t test[320] = "K1 Max signing self-test";
    if (!sign(ctx, test, test+64) || !signature_ok(test, key.modulus, key.rr, key.n0inv)) return false;
    if (image[0x3F14]) return !memcmp(image+(K1_KEY-K1_BASE), &key, sizeof(key));
    for (unsigned i=0; i<sizeof(key); ++i) if (image[K1_KEY-K1_BASE+i]!=0xFF) return false;
    memcpy(image+(K1_KEY-K1_BASE), &key, sizeof(key));
    image[0x3F14] = 1;
    k1_sha256(be, 256, image+0x3F58);
    k1_sha256(image, 0x3FE0, image+0x3FE0);
    uint32_t crc = k1_crc32_update(UINT32_MAX, image, size-4);
    memcpy(image+size-4, &crc, 4);
    return !k1_keyboard_image_check(image, size, NULL);
}
