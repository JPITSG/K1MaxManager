// SPDX-License-Identifier: MIT OR GPL-2.0-or-later
#pragma once
// The caller supplies modulus, n0inv and rr. The
// radio exercise and the separately linked loader use distinct roots.
// Fixed RSA-2048 public operation for 64-byte manifests, e = 65537.
// No private key operations. All operands are public. Little-endian limbs.
static bool ge_modulus(const uint32_t *a, const uint32_t *modulus) {
    for (int i = 63; i >= 0; --i)
        if (a[i] != modulus[i]) return a[i] > modulus[i];
    return true;
}

// Add m*b to a 66-limb accumulator. Each inner sum fits exactly in 64 bits.
static void addmul(uint32_t *a, uint32_t m, const uint32_t *b) {
    uint64_t carry = 0;
    for (unsigned j = 0; j < 64; ++j) {
        carry += (uint64_t)m * b[j] + a[j];
        a[j] = (uint32_t)carry;
        carry >>= 32;
    }
    carry += a[64];
    a[64] = (uint32_t)carry;
    a[65] += carry >> 32;
}

static void mont(uint32_t *out, const uint32_t *a, const uint32_t *b, const uint32_t *modulus, uint32_t n0inv) {
    uint32_t t[66] = {0};
    for (unsigned i = 0; i < 64; ++i) {
        addmul(t, a[i], b);
        addmul(t, t[0]*n0inv, modulus);
        memmove(t, t+1, 65*sizeof(uint32_t));
        t[65] = 0;
    }
    if (t[64] || ge_modulus(t, modulus)) {
        uint64_t borrow = 0;
        for (unsigned i = 0; i < 64; ++i) {
            uint64_t d = (uint64_t)t[i] - modulus[i] - borrow;
            t[i] = (uint32_t)d;
            borrow = d >> 63;
        }
    }
    memcpy(out, t, 256);
}

static bool signature_ok(const uint8_t *ticket, const uint32_t *modulus, const uint32_t *rr, uint32_t n0inv) {
    // RFC 8017 EMSA-PKCS1-v1_5 SHA-256. Require the exact full encoding.
    static const uint8_t der[] = {0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,
                                  0x65,0x03,0x04,0x02,0x01,0x05,0,0x04,0x20};
    uint32_t sig[64] = {0}, x[64];
    for (unsigned i = 0; i < 256; ++i) sig[i/4] |= (uint32_t)ticket[319-i] << (8*(i%4));
    if (ge_modulus(sig, modulus)) return false;
    mont(x, sig, rr, modulus, n0inv);
    for (unsigned i = 0; i < 16; ++i) mont(x, x, x, modulus, n0inv);
    mont(x, x, sig, modulus, n0inv); // Last factor in ordinary representation removes R.
    uint8_t expected[256];
    memset(expected, 0xFF, sizeof(expected));
    expected[0] = 0;
    expected[1] = 1;
    expected[204] = 0;
    memcpy(expected+205, der, sizeof(der));
    stage_sha256(ticket, 64, expected+224);
    for (unsigned i = 0; i < 256; ++i)
        if ((uint8_t)(x[i/4] >> (8*(i%4))) != expected[255-i]) return false;
    return true;
}
