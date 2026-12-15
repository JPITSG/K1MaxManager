// SPDX-License-Identifier: GPL-2.0-or-later
// Boot decisions are shared by the ARM loader and power-loss tests.
#include "layout.h"
#include "stage_hash.h"
#include "rsa_verify.h"

_Static_assert(sizeof(k1_boot_policy) == 88, "Boot descriptor ABI");
_Static_assert(sizeof(k1_candidate) == 64, "Signed header ABI");

static bool valid_app(const uint8_t *app, uint32_t link, uint32_t size, const uint8_t hash[32]) {
    uint32_t stack, reset;
    if (size <= 1024 || size > K1_SLOT_SIZE) return false;
    memcpy(&stack, app, 4);
    memcpy(&reset, app+4, 4);
    if (stack <= 0x20000000u || stack > 0x20010000u || (stack & 7)) return false;
    if (!(reset & 1) || reset < link+1024 || reset >= link+size) return false;
    uint8_t digest[32];
    stage_sha256(app, size, digest);
    return !memcmp(hash, digest, sizeof(digest));
}

static bool approved(const k1_boot_policy *p, const uint8_t *slot, const k1_owner *owner) {
    k1_candidate h;
    memcpy(&h, slot, sizeof(h));
    if (memcmp(h.tag, "K1SLOT4", 8) || h.vid != 0x3434 || h.pid != 0x0A10 ||
        h.link != K1_ALTERNATE || h.format != 1 || h.base_version != p->version) return false;
    // The alternate link of this exact wired build is pinned in sector 0.
    // Different code needs a newer signed release and an enrolled owner key.
    bool trusted = h.version == p->version && h.length == p->b_size && !memcmp(h.hash, p->b_hash, 32);
    if (!trusted && owner && p->owner == 1 && h.version > p->version && h.version <= 9999)
        trusted = signature_ok(slot, owner->modulus, owner->rr, owner->n0inv);
    return trusted && valid_app(slot + (K1_ALTERNATE-K1_SECONDARY), h.link, h.length, h.hash);
}

k1_choice k1_choose(const k1_boot_policy *p, const uint8_t *factory, const uint8_t *slot, k1_mark_attempt mark, const k1_owner *owner) {
    if (memcmp(p->tag, "K1BOOT4", 8) || !p->version || p->version > 9999) return BOOT_ROM;
    k1_choice fallback = valid_app(factory, K1_FACTORY, p->a_size, p->a_hash) ? BOOT_FACTORY : BOOT_ROM;
    // A blank, interrupted or Phase 3 radio slot never causes a flash write.
    if (!slot || memcmp(slot + K1_COMMIT, "K1GO", 4) || slot[K1_RETIRED] != 0xFF || !approved(p, slot, owner)) return fallback;
    if (slot[K1_ATTEMPT] == 0 && slot[K1_CONFIRM] == 0) return BOOT_ALTERNATE;
    // Only an untouched record with a known-good fallback gets one trial.
    if (fallback == BOOT_FACTORY && slot[K1_ATTEMPT] == 0xFF && slot[K1_CONFIRM] == 0xFF && mark())
        return BOOT_TRIAL;
    return fallback;
}
