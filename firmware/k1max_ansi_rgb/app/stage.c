// SPDX-License-Identifier: GPL-2.0-or-later
// Phase 3 is a write-once test slot. Nothing here participates in boot.
#include "stage.h"
#include "stage_hash.h"
#define K1_STAGE_RECEIVER
#include "stage_release.h"

#define BLOCKS ((K1_STAGE_BYTES + STAGE_BLOCK - 1) / STAGE_BLOCK)
#define END_INDEX (STAGE_FIRST + BLOCKS)
_Static_assert(STAGE_TICKET + K1_STAGE_BYTES <= STAGE_SLOT, "Stage object too large");
_Static_assert(sizeof(page_hash)/32 == (K1_STAGE_BYTES + STAGE_PAGE - 1)/STAGE_PAGE, "Missing page pins");
_Static_assert(STAGE_PAGE % STAGE_BLOCK == 0 && END_INDEX < STAGE_FINISH, "Bad block geometry");

// Fixed RSA-2048 public operation for one disposable test key, e = 65537.
// No private key operations. All operands are public. Little-endian limbs.
static bool ge_modulus(const uint32_t *a) {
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

static void mont(uint32_t *out, const uint32_t *a, const uint32_t *b) {
    uint32_t t[66] = {0};
    for (unsigned i = 0; i < 64; ++i) {
        addmul(t, a[i], b);
        addmul(t, t[0]*n0inv, modulus);
        memmove(t, t+1, 65*sizeof(uint32_t));
        t[65] = 0;
    }
    if (t[64] || ge_modulus(t)) {
        uint64_t borrow = 0;
        for (unsigned i = 0; i < 64; ++i) {
            uint64_t d = (uint64_t)t[i] - modulus[i] - borrow;
            t[i] = (uint32_t)d;
            borrow = d >> 63;
        }
    }
    memcpy(out, t, 256);
}

static bool signature_ok(const uint8_t *ticket) {
    // RFC 8017 EMSA-PKCS1-v1_5 SHA-256. Require the exact full encoding.
    static const uint8_t der[] = {0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,
                                  0x65,0x03,0x04,0x02,0x01,0x05,0,0x04,0x20};
    uint32_t sig[64] = {0}, x[64];
    for (unsigned i = 0; i < 256; ++i) sig[i/4] |= (uint32_t)ticket[319-i] << (8*(i%4));
    if (ge_modulus(sig)) return false;
    mont(x, sig, rr);
    for (unsigned i = 0; i < 16; ++i) mont(x, x, x);
    mont(x, x, sig); // Last factor in ordinary representation removes R.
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

static struct {
    uint8_t session[4], ticket[STAGE_TICKET], page[STAGE_PAGE];
    uint16_t next;
    bool active;
} rx;

void stage_disconnect(void) { rx.active = false; }

static unsigned page_bytes(unsigned offset) {
    unsigned left = K1_STAGE_BYTES-offset;
    return left < STAGE_PAGE ? left : STAGE_PAGE;
}

static bool pinned_page(const uint8_t *data, unsigned offset) {
    uint8_t digest[32];
    stage_sha256(data, page_bytes(offset), digest);
    return !memcmp(digest, page_hash[offset/STAGE_PAGE], sizeof(digest));
}

static bool blank(const uint8_t *p, unsigned n) {
    while (n--) if (*p++ != 0xFF) return false;
    return true;
}

// Only program blank bytes of an authenticated page. An interrupted write
// may have left a matching prefix. Never erase or attempt to repair conflicts.
static enum stage_status save(const uint8_t *slot, unsigned offset, const uint8_t *data, unsigned n) {
    if (offset > STAGE_SLOT || n > STAGE_SLOT-offset) return STAGE_CAPACITY;
    if (!memcmp(slot+offset, data, n)) return STAGE_OK;
    unsigned prefix = 0;
    while (prefix < n && slot[offset+prefix] == data[prefix]) ++prefix;
    if (!blank(slot+offset+prefix, n-prefix)) return STAGE_OCCUPIED;
    if (!stage_power_ok()) return STAGE_POWER;
    if (!stage_program(offset, data, n) || memcmp(slot+offset, data, n)) return STAGE_FLASH;
    return STAGE_OK;
}

static enum stage_status authorize(const uint8_t *slot) {
    if (memcmp(rx.ticket, stage_manifest, 64)) return STAGE_TARGET;
    if (!signature_ok(rx.ticket)) return STAGE_SIGNATURE;
    if (memcmp(slot, rx.ticket, STAGE_TICKET) && !blank(slot+STAGE_TICKET, STAGE_SLOT-STAGE_TICKET))
        return STAGE_OCCUPIED;
    enum stage_status status = save(slot, 0, rx.ticket, STAGE_TICKET);
    if (status != STAGE_OK) return status;
    // Recover progress from actual flash, never from a cursor supplied by the PC.
    unsigned offset = 0;
    while (offset < K1_STAGE_BYTES && pinned_page(slot+STAGE_TICKET+offset, offset))
        offset += page_bytes(offset);
    rx.next = STAGE_FIRST + (offset+STAGE_BLOCK-1)/STAGE_BLOCK;
    return STAGE_OK;
}

static enum stage_status finish(const uint8_t *slot) {
    if (memcmp(slot, stage_manifest, 64)) return STAGE_TARGET;
    if (!signature_ok(slot)) return STAGE_SIGNATURE;
    uint8_t actual[32];
    stage_sha256(slot+STAGE_TICKET, K1_STAGE_BYTES, actual);
    if (memcmp(actual, slot+32, 32)) return STAGE_HASH;
    return STAGE_VERIFIED;
}

static enum stage_status accept(const uint8_t *slot, uint16_t index, const uint8_t *data) {
    if (!slot) return STAGE_CAPACITY;
    if (!stage_power_ok()) return STAGE_POWER;
    if (index == STAGE_START || index == STAGE_FINISH) {
        if (memcmp(data+4, stage_manifest, 12)) return STAGE_TARGET;
        if (index == STAGE_START) return STAGE_OK;
        if (rx.next != END_INDEX) return STAGE_ORDER;
        return finish(slot);
    }
    // Duplicate and out-of-order packets simply return the next expected index.
    if (index != rx.next || index >= END_INDEX) return STAGE_OK;
    if (index < STAGE_FIRST) {
        memcpy(rx.ticket + index*STAGE_BLOCK, data, STAGE_BLOCK);
        return ++rx.next == STAGE_FIRST ? authorize(slot) : STAGE_OK;
    }
    unsigned offset = (index-STAGE_FIRST)*STAGE_BLOCK;
    unsigned base = offset - offset%STAGE_PAGE;
    memcpy(rx.page+offset%STAGE_PAGE, data, STAGE_BLOCK);
    if (offset+STAGE_BLOCK >= base+page_bytes(base)) {
        if (!pinned_page(rx.page, base)) return STAGE_HASH;
        enum stage_status status = save(slot, STAGE_TICKET+base, rx.page, page_bytes(base));
        if (status != STAGE_OK) return status;
    }
    ++rx.next;
    return STAGE_OK;
}

bool stage_receive(const uint8_t packet[20], uint8_t reply[8]) {
    uint16_t index = stage_index(packet);
    if (packet[0] != STAGE_PACKET) return false;
    if (index == STAGE_START) {
        if (packet[1] != packet[4]) return false;
        memcpy(rx.session, packet+4, 4);
        rx.active = true;
        rx.next = 0;
    }
    if (!rx.active || packet[1] != rx.session[0] ||
        (index == STAGE_FINISH && memcmp(packet+4, rx.session, 4))) return false;
    enum stage_status status = accept(stage_storage(), index, packet+4);
    reply[0] = STAGE_ACK;
    reply[1] = status;
    stage_set_index(reply, rx.next);
    memcpy(reply+4, rx.session, 4);
    if (status != STAGE_OK && status != STAGE_VERIFIED) stage_disconnect();
    return true;
}
