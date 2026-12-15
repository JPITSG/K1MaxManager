// SPDX-License-Identifier: GPL-2.0-or-later
// Phase 5. All linked application bytes and every page are authenticated
// before programming. The loader independently checks the committed record.
#include "radio_install.h"
#include "stage_hash.h"
#include "rsa_verify.h"

_Static_assert(sizeof(ota_metadata) % STAGE_BLOCK == 0, "metadata blocks");
_Static_assert(OTA_OFFSET + K1_SLOT_SIZE <= STAGE_SLOT, "alternate overflow");
_Static_assert(sizeof(k1_candidate) == 64 && (unsigned)STAGE_TICKET == K1_COMMIT, "ticket ABI");

static struct {
    ota_metadata manifest;
    uint8_t id[4], page[STAGE_PAGE];
    uint32_t length;
    uint16_t next;
    bool active, checked, leaving, radio;
} update;

void ota_disconnect(void) { update.active = false; }

static bool empty(const uint8_t *p, unsigned n) {
    while (n--) if (*p++ != 255) return false;
    return true;
}

static bool matches(const uint8_t *p, unsigned n, const uint8_t *hash) {
    uint8_t actual[32];
    stage_sha256(p, n, actual);
    return !memcmp(actual, hash, 32);
}

static bool signed_by(const k1_owner *key, const uint8_t *ticket) {
    return signature_ok(ticket, key->modulus, key->rr, key->n0inv);
}

static bool fallback_ok(const ota_device *dev) {
    const k1_boot_policy *p = dev->policy;
    return p->a_size > 1024 && p->a_size <= K1_SLOT_SIZE &&
           matches(dev->factory, p->a_size, p->a_hash);
}

static bool page_ok(const uint8_t *page, unsigned base) {
    return matches(page, ota_page_size(update.length, base), update.manifest.pages[base/STAGE_PAGE]);
}

static bool failed_trial(const uint8_t *slot) {
    return !memcmp(slot, "K1SLOT4", 8) && !memcmp(slot+K1_COMMIT, "K1GO", 4) &&
           slot[K1_RETIRED] == 255 && slot[K1_ATTEMPT] != 255 && slot[K1_CONFIRM] != 0;
}

static unsigned prepare(const ota_device *dev) {
    const ota_metadata *m = &update.manifest;
    const uint8_t *slot = dev->slot;
    k1_candidate h;
    memcpy(&h, m->ticket, sizeof(h));
    if (h.vid != 0x3434 || h.pid != 0x0A10 || h.format != 1) return STAGE_TARGET;
    if (update.radio) {
        if ((memcmp(h.tag,"K1RAD6I",8) && memcmp(h.tag,"K1RAD6T",8)) ||
            h.link || h.version!=32 || (h.base_version!=30 && h.base_version!=31 &&
            !(h.base_version==32 && !memcmp(h.tag,"K1RAD6T",8))) ||
            h.length<=RF_FLASH || h.length>RF_FLASH+RF_RAM) return STAGE_TARGET;
    } else {
        if (memcmp(h.tag, "K1SLOT4", 8) || h.link != K1_ALTERNATE || h.base_version != dev->policy->version ||
            h.length <= 1024 || h.length > K1_SLOT_SIZE || h.version > 9999) return STAGE_TARGET;
        if (h.version <= dev->generation || h.version <= h.base_version) return OTA_OLD;
    }
    if (!signed_by(dev->key, m->ticket) || memcmp(m->proof, "K1PAGE5", 8) ||
        memcmp(m->proof+8, m->ticket+8, 24) ||
        !matches((const uint8_t *)m, offsetof(ota_metadata, proof), m->proof+32) ||
        !signed_by(dev->key, m->proof)) return OTA_BAD_KEY;
    if (!fallback_ok(dev)) return OTA_BAD_A;
    update.length = h.length;
    if (update.radio) {
        if (!rf_power_ok()) return OTA_RF_POWER;
        if (dev->alternate) {
            uint32_t size;
            memcpy(&size,slot+offsetof(k1_candidate,length),4);
            if (size<=1024 || size>RF_TAIL-OTA_OFFSET || slot[K1_CONFIRM] || slot[K1_RETIRED]!=255)
                return STAGE_CAPACITY;
        } else if (!memcmp(slot,"K1-STAGE3-LK",12)) {
            // A prior diagnostic copy can only be cleared from the wired link.
            if (!ota_erase() || !empty(slot, STAGE_SLOT)) return STAGE_FLASH;
        }
        unsigned done=0;
        while (done<h.length && page_ok(rf_page(dev,done),done))
            done+=ota_page_size(h.length,done);
        update.next=ota_end(done);
        return OTA_NEXT;
    }
    if (dev->alternate) {
        // Only a signed newer release can request a return to the wired
        // fallback. The active application never erases itself.
        update.leaving = true;
        return OTA_LEAVE_B;
    }
    bool same = !memcmp(slot, m->ticket, STAGE_TICKET);
    if (same && failed_trial(slot)) return OTA_ROLLBACK;
    if (!stage_power_ok()) return STAGE_POWER;
    unsigned base = 0;
    bool reuse = same && empty(slot+K1_ATTEMPT, 3);
    if (reuse) {
        while (base < h.length && page_ok(slot+OTA_OFFSET+base, base))
            base += ota_page_size(h.length, base);
        // Resume at a clean boundary. A torn page or commit can be rebuilt
        // from the signed manifest without ever making a partial image live.
        if (base < h.length)
            reuse = empty(slot+K1_COMMIT,4) && empty(slot+OTA_OFFSET+base, h.length-base);
        else
            reuse = empty(slot+K1_COMMIT,4) || !memcmp(slot+K1_COMMIT,"K1GO",4);
    }
    if (!reuse) {
        // Sector 5 belongs exclusively to staging / B. This is the single
        // erase site, reachable only after both signatures and A validate.
        if (!empty(slot, STAGE_SLOT) && (!ota_erase() || !empty(slot, STAGE_SLOT))) return STAGE_FLASH;
        if (!stage_program(0, m->ticket, STAGE_TICKET) || memcmp(slot, m->ticket, STAGE_TICKET))
            return STAGE_FLASH;
        base = 0;
    }
    update.next = ota_end(base);
    return OTA_NEXT;
}

static unsigned verify(const ota_device *dev) {
    if (!update.length || update.next != ota_end(update.length)) return STAGE_ORDER;
    if (update.radio) {
        if (!rf_verified(dev,update.length,update.manifest.ticket+32)) return STAGE_HASH;
        update.checked=true;
        return OTA_CHECKED;
    }
    if (dev->alternate) return STAGE_ORDER;
    const uint8_t *slot = dev->slot, *app = slot + OTA_OFFSET;
    uint32_t stack, entry;
    memcpy(&stack, app, 4);
    memcpy(&entry, app+4, 4);
    if (stack <= 0x20000000u || stack > 0x20010000u || (stack & 7) ||
        !(entry & 1) || entry < K1_ALTERNATE + 1024 || entry >= K1_ALTERNATE + update.length)
        return STAGE_TARGET;
    if (memcmp(slot, update.manifest.ticket, STAGE_TICKET) || !signed_by(dev->key, slot) ||
        !matches(app, update.length, slot+32) || !empty(slot+K1_ATTEMPT, 3)) return STAGE_HASH;
    update.checked = true;
    return OTA_CHECKED;
}

static unsigned accept(const ota_device *dev, unsigned index, const uint8_t *data) {
    if (update.radio && !rf_power_ok()) return OTA_RF_POWER;
    if (!stage_power_ok()) return STAGE_POWER;
    if (index == RF_APPLY) {
        if (!update.radio || !update.checked || memcmp(update.manifest.ticket,"K1RAD6I",8)) return STAGE_ORDER;
        if (!fallback_ok(dev) || !signed_by(dev->key,update.manifest.ticket)) return OTA_BAD_A;
        if (verify(dev)!=OTA_CHECKED) return STAGE_HASH;
        k1_candidate ticket;
        memcpy(&ticket,update.manifest.ticket,sizeof(ticket));
        rf_schedule(dev,update.length,ticket.hash,update.id,ticket.base_version);
        return OTA_RF_START;
    }
    if (index == OTA_RETURN) {
        if (!dev->alternate || !update.leaving || !fallback_ok(dev)) return STAGE_ORDER;
        if (!ota_retire()) return STAGE_FLASH;
        return OTA_RESTART;
    }
    if (update.leaving) return OTA_LEAVE_B;
    if (index == OTA_VERIFY) return verify(dev);
    if (index == OTA_APPLY) {
        if (update.radio || !update.checked) return STAGE_ORDER;
        unsigned status = verify(dev);
        if (status != OTA_CHECKED) return status;
        if (!fallback_ok(dev)) return OTA_BAD_A;
        if (!stage_power_ok()) return STAGE_POWER;
        if (memcmp(dev->slot+K1_COMMIT, "K1GO", 4) &&
            (!stage_program(K1_COMMIT, (const uint8_t *)"K1GO", 4) ||
             memcmp(dev->slot+K1_COMMIT, "K1GO", 4))) return STAGE_FLASH;
        return OTA_RESTART;
    }
    if (index != update.next) return OTA_NEXT;
    if (index < OTA_DATA) {
        memcpy((uint8_t *)&update.manifest + (index-OTA_FIRST)*16, data, 16);
        return ++update.next == OTA_DATA ? prepare(dev) : OTA_NEXT;
    }
    if ((!update.radio && dev->alternate) || !update.length || index >= ota_end(update.length)) return STAGE_ORDER;
    unsigned offset = (index-OTA_DATA)*16, base = offset-offset%STAGE_PAGE;
    unsigned n = ota_page_size(update.length, base);
    memcpy(update.page+offset-base, data, 16);
    if (offset+16 >= base+n) {
        if (!page_ok(update.page, base)) return STAGE_HASH;
        if (update.radio) {
            if (!rf_save(dev,base,update.page,n)) return STAGE_FLASH;
        } else if (!stage_program(OTA_OFFSET+base, update.page, n) ||
                   memcmp(dev->slot+OTA_OFFSET+base, update.page, n)) return STAGE_FLASH;
    }
    ++update.next;
    return OTA_NEXT;
}

bool ota_receive(const ota_device *dev, const uint8_t packet[20], uint8_t reply[8]) {
    uint16_t index = stage_index(packet);
    if (packet[0] != STAGE_PACKET || !ota_index(index)) return false;
    const uint8_t *id = packet+4;
    if (index >= OTA_INFO && (packet[1] != id[0] || memcmp(packet+8, OTA_DOMAIN, 12))) return false;
    unsigned status;
    uint16_t cursor = dev->generation;
    if (!dev->slot || memcmp(dev->policy->tag, "K1BOOT4", 8)) status = STAGE_CAPACITY;
    else if (index == OTA_INFO) {
        status = dev->alternate ? (dev->slot[K1_CONFIRM] == 0 ? OTA_B : OTA_TRIAL) :
                 failed_trial(dev->slot) ? OTA_ROLLBACK : OTA_A;
#ifndef K1_BUILD_SETUP
    } else if (index >= OTA_DIGEST && index < OTA_DIGEST+16) {
        // A fresh uncached request per 16-bit word. Hash the running link
        // independently of the received header at the start of each read.
        static uint8_t digest[32];
        uint32_t length = dev->policy->a_size;
        const uint8_t *app = dev->factory;
        if (dev->alternate) {
            if (dev->slot[K1_CONFIRM] != 0) return false;
            memcpy(&length, dev->slot+offsetof(k1_candidate, length), sizeof(length));
            app = dev->slot+OTA_OFFSET;
        }
        if (length <= 1024 || length > K1_SLOT_SIZE) return false;
        if (index == OTA_DIGEST) stage_sha256(app, length, digest);
        memcpy(&cursor, digest + 2*(index-OTA_DIGEST), 2);
        status = OTA_MATCH;
#endif
    } else if (index == RF_STATUS || index == RF_TOKEN) {
        cursor=rf_progress();
        status=OTA_RF_REPLY+((index==RF_STATUS || rf_matches(id)) ? rf_result() : RF_IDLE);
    } else if (index == OTA_BASE) {
        cursor = dev->policy->version;
        status = dev->policy->owner == 1 ? OTA_BASE_OK : OTA_NO_KEY;
    } else if (dev->policy->owner != 1) status = OTA_NO_KEY;
    else if (index == OTA_BEGIN || index == RF_BEGIN) {
        update.radio = index == RF_BEGIN;
        update.active = update.checked = update.leaving = false;
        if (rf_busy() || (dev->alternate && dev->slot[K1_CONFIRM] != 0)) status = OTA_BUSY;
        else if (update.radio && !rf_power_ok()) status = OTA_RF_POWER;
        else if (!stage_power_ok()) status = STAGE_POWER;
        else {
            memcpy(update.id, id, 4);
            update.active = true;
            update.length = 0;
            update.next = cursor = OTA_FIRST;
            status = OTA_NEXT;
        }
    } else {
        if (!update.active || packet[1] != update.id[0] ||
            (index >= OTA_INFO && memcmp(id, update.id, 4))) return false;
        id = update.id;
        status = accept(dev, index, packet+4);
        cursor = update.next;
        if (status != OTA_NEXT && status != OTA_CHECKED && status != OTA_LEAVE_B) ota_disconnect();
        if (status == OTA_RESTART) ota_schedule_restart();
    }
    reply[0] = STAGE_ACK;
    reply[1] = status;
    stage_set_index(reply, cursor);
    memcpy(reply+4, id, 4);
    return true;
}
