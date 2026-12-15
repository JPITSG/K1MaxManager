// SPDX-License-Identifier: GPL-2.0-or-later
// Phase 5 sender. A transport ACK is never proof of a successful install.
#include "k1_ota.h"
#include "../../firmware/k1max_ansi_rgb/app/ota.h"
#include <stdio.h>
#include <string.h>

static const char paused[] = "Paused. Resume to continue from verified flash.";
static const char interrupted[] = "Transfer interrupted. Reconnect and resume.";
static const char rollback[] = "Startup failed. Slot A recovered. Save the log and use USB.";
static const char no_reply[] = "No update reply. Check BT and set up wireless updates via USB.";
static const char no_key[] = "Signing key mismatch. Use the original Windows account or set up via USB.";
static const char unknown[] = "Restart unconfirmed. Reconnect and check again.";

static const char *reason(unsigned status) {
    switch (status) {
        case OTA_NO_KEY: case OTA_BAD_KEY: return no_key;
        case OTA_OLD: return "A newer or identical version is already installed.";
        case OTA_ROLLBACK: return rollback;
        case OTA_BAD_A: return "Recovery image damaged. Reinstall via USB.";
        case OTA_BUSY: case OTA_TRIAL: return "Keyboard is starting. Wait and try again.";
        case STAGE_CAPACITY: return "Keyboard flash layout mismatch.";
        case STAGE_POWER: return "Charge to at least 30% or connect USB power and retry.";
        case STAGE_TARGET: return "Keyboard rejected the image or its version.";
        case STAGE_FLASH: return "Storage or readback failed. Check power and retry.";
        case STAGE_HASH: return "Image verification failed. Resume to retry.";
        case STAGE_ORDER: return "Incomplete update. Resume to retry.";
        default: return "Unexpected keyboard update response.";
    }
}

typedef struct {
    const k1_ble_io *io;
    const k1_ota_job *job;
    uint8_t id[4];
    ota_metadata meta;
} sender;

static void log_line(sender *s, const char *line) {
    s->io->log(s->io->ctx, K1_LOG_INFO, line);
}

static bool sign_image(sender *s, unsigned base) {
    const k1_stage_job *t = &s->job->transfer;
    ota_metadata *m = &s->meta;
    k1_candidate h = {"K1SLOT4", 0x3434, 0x0A10, K1_ALTERNATE, (uint32_t)t->size,
                      s->job->generation, base, 1, {0}};
    k1_sha256(t->image, t->size, h.hash);
    memcpy(m->ticket, &h, sizeof(h));
    if (!s->job->sign(s->job->session, m->ticket, m->ticket+64)) return false;
    for (unsigned i=0; i<t->size; i+=STAGE_PAGE)
        k1_sha256(t->image+i, ota_page_size((unsigned)t->size, i), m->pages[i/STAGE_PAGE]);
    memcpy(h.tag, "K1PAGE5", 8);
    k1_sha256((const uint8_t *)m, offsetof(ota_metadata, proof), h.hash);
    memcpy(m->proof, &h, sizeof(h));
    return s->job->sign(s->job->session, m->proof, m->proof+64);
}

static void fresh(sender *s) {
    for (unsigned i=0; i<4; ++i) if (++s->id[i]) break;
}

static bool send_frame(sender *s, unsigned index) {
    uint8_t frame[20] = {STAGE_PACKET, s->id[0]};
    stage_set_index(frame, index);
    if (index >= OTA_INFO) {
        memcpy(frame+4, s->id, 4);
        memcpy(frame+8, OTA_DOMAIN, 12);
    } else if (index < OTA_DATA) {
        memcpy(frame+4, (const uint8_t *)&s->meta + (index-OTA_FIRST)*16, 16);
    } else {
        const k1_stage_job *t = &s->job->transfer;
        size_t off = (index-OTA_DATA)*16;
        if (off >= t->size) return false;
        memcpy(frame+4, t->image+off, t->size-off < 16 ? t->size-off : 16);
    }
    return s->io->write(s->io->ctx, frame, sizeof(frame));
}

// -1 indicates a transport failure, 0 an older session still in the mailbox.
static int receive(sender *s, unsigned *cursor) {
    uint8_t ack[K1_BLE_SIZE];
    if (s->io->read(s->io->ctx, ack) != 8) return -1;
    if (ack[0] != STAGE_ACK || memcmp(ack+4, s->id, 4)) return 0;
    *cursor = stage_index(ack);
    return ack[1];
}

static int query(sender *s, unsigned op, unsigned *value) {
    fresh(s);
    for (unsigned i=0; i<8; ++i) {
        if (!send_frame(s, op)) return -1;
        s->io->sleep_ms(s->io->ctx, i ? 160 : 60);
        int status = receive(s,value);
        if (status) return status;
    }
    return 0;
}

static int info(sender *s, unsigned *version) {
    int status = query(s, OTA_INFO, version);
    if (status == OTA_A || status == OTA_B || status == OTA_ROLLBACK || status == OTA_TRIAL) {
        if (!*version || *version > 9999) return -1;
        char line[120];
        snprintf(line, sizeof(line), "STM32: running %u.%u.%u in slot %c%s.", *version/100,
                 *version/10%10, *version%10, status == OTA_B || status == OTA_TRIAL ? 'B' : 'A',
                 status == OTA_TRIAL ? " (trial)" : status == OTA_ROLLBACK ? " (rollback)" : "");
        log_line(s,line);
    }
    return status;
}

static const char *confirm_running(sender *s, int slot) {
    uint8_t expected[32], actual[32];
    if (slot == OTA_B) k1_sha256(s->job->transfer.image, s->job->transfer.size, expected);
    else memcpy(expected,s->job->factory_hash,32);
    for (unsigned i=0; i<16; ++i) {
        unsigned word = 0;
        if (query(s,OTA_DIGEST+i,&word) != OTA_MATCH) return "Cannot read the running image hash. Check again.";
        actual[i*2] = (uint8_t)word;
        actual[i*2+1] = (uint8_t)(word>>8);
    }
    if (memcmp(expected,actual,32)) return "Running firmware hash mismatch. Check the build via USB.";
    *s->job->confirmed_slot = slot == OTA_B ? 'B' : 'A';
    log_line(s,"STM32: running image SHA-256 matches the bundle.");
    return NULL;
}

static const char *upload(sender *s, bool leaving) {
    const k1_stage_job *job = &s->job->transfer;
    unsigned next = 0;
    int status = query(s, OTA_BEGIN, &next);
    if (status <= 0) return no_reply;
    if (status != OTA_NEXT || next != OTA_FIRST) return reason(status);
    unsigned end = ota_end((unsigned)job->size), sent = next, stalled = 0;
    while (next < end) {
        if (stalled >= 24) return interrupted;
        unsigned limit = next + (stalled ? 1 : 8);
        unsigned boundary = next < OTA_DATA ? OTA_DATA : next + 64 - (next-OTA_DATA)%64;
        if (limit > boundary) limit = boundary;
        if (limit > end) limit = end;
        for (unsigned i=next; i<limit; ++i) {
            if (job->pause(job->ctx)) return paused;
            if (!send_frame(s, i)) return interrupted;
            s->io->sleep_ms(s->io->ctx, 10);
        }
        if (limit > sent) sent = limit;
        // The F401 can be busy erasing sector 5 at the authorization boundary.
        s->io->sleep_ms(s->io->ctx, limit == OTA_DATA ? 350 : stalled ? 160 : 35);
        unsigned cursor = 0;
        status = receive(s, &cursor);
        if (status < 0) return interrupted;
        ++stalled;
        if (!status) continue;
        if (status == OTA_LEAVE_B && leaving && sent == OTA_DATA && cursor == OTA_DATA) return NULL;
        if (status != OTA_NEXT) return reason(status);
        if (cursor <= next) continue;
        bool resume = next < OTA_DATA && sent == OTA_DATA && cursor >= OTA_DATA;
        if (cursor > end || (cursor > sent && !resume) ||
            (resume && (leaving || (cursor != end && (cursor-OTA_DATA)%64)))) return "Unexpected update cursor.";
        stalled = 0;
        next = cursor;
        if (next >= OTA_DATA) {
            unsigned bytes = next == end ? (unsigned)job->size : (next-OTA_DATA)*16;
            if (resume) {
                char line[112];
                snprintf(line,sizeof(line),"STM32: signatures accepted. %u of %u bytes already verified.",bytes,(unsigned)job->size);
                log_line(s,line);
            }
            job->progress(job->ctx, bytes, (unsigned)job->size);
        }
    }
    log_line(s,"BLE: verifying the complete image and signature from slot B.");
    for (unsigned i=0; i<12; ++i) {
        if (job->pause(job->ctx)) return paused;
        if (!send_frame(s, OTA_VERIFY)) return interrupted;
        s->io->sleep_ms(s->io->ctx, 160);
        unsigned cursor = 0;
        status = receive(s, &cursor);
        if (status < 0) return interrupted;
        if (status == OTA_CHECKED && cursor == end) return NULL;
        if (status && status != OTA_NEXT) return reason(status);
    }
    return interrupted;
}

static const char *restart(sender *s, bool leaving, unsigned expected) {
    const k1_stage_job *job = &s->job->transfer;
    if (!s->job->activate(job->ctx)) return paused;
    log_line(s, leaving ? "BLE: returning to slot A for the next update." :
                          "BLE: verification passed. Starting slot B and waiting for confirmation.");
    for (unsigned i=0; i<4; ++i) {
        if (!send_frame(s, leaving ? OTA_RETURN : OTA_APPLY)) break;
        s->io->sleep_ms(s->io->ctx, 110);
        unsigned cursor;
        int ack = receive(s, &cursor);
        if (ack < 0 || ack == OTA_RESTART) break;
        if (ack && ack != OTA_CHECKED && ack != OTA_LEAVE_B) return reason(ack);
    }
    // Even losing the entire activation reply is recoverable. Only a fresh
    // post-reset challenge to the same keyboard can complete this operation.
    s->io->sleep_ms(s->io->ctx, leaving ? 3000 : 8000);
    for (unsigned i=0; i<24; ++i) {
        if (i) s->io->sleep_ms(s->io->ctx, 2000);
        if (!s->job->reconnect(s->job->session)) continue;
        unsigned version = 0;
        int slot = info(s, &version);
        if (slot <= 0 || slot == OTA_TRIAL) continue;
        if (slot == OTA_ROLLBACK) return rollback;
        if (slot == (leaving ? OTA_A : OTA_B) && version == expected)
            return leaving ? NULL : confirm_running(s,slot);
        return "Unexpected running slot or version. See Activity.";
    }
    return unknown;
}

const char *k1_ble_install(const k1_ble_io *io, const char *radio, const uint8_t nonce[4], const k1_ota_job *job) {
    if (strcmp(radio, "0.3.0")) return "Wireless updates require radio 0.3.0.";
    if (!job || !job->factory_hash || !job->confirmed_slot || !job->transfer.image || job->transfer.size <= 1024 || job->transfer.size > K1_SLOT_SIZE ||
        !job->generation || job->generation > 9999) return "Invalid wireless keyboard image.";
    *job->confirmed_slot = 0;
    sender s = {.io=io, .job=job};
    memcpy(s.id, nonce, 4);
    unsigned current = 0, base = 0;
    int slot = info(&s, &current);
    if (slot <= 0) return no_reply;
    if (slot != OTA_A && slot != OTA_B && slot != OTA_ROLLBACK) return reason(slot);
    if (current == job->generation && slot != OTA_ROLLBACK) return confirm_running(&s,slot);
    if (current >= job->generation) return reason(OTA_OLD);
    int status = query(&s, OTA_BASE, &base);
    if (status <= 0) return no_reply;
    if (status != OTA_BASE_OK) return reason(status);
    if (!base || base > current || (slot != OTA_B && base != current)) return "Unexpected recovery version.";
    if (!sign_image(&s,base)) return "Cannot sign the update with the enrolled Windows key.";
    if (slot == OTA_B) {
        const char *error = upload(&s,true);
        if (error) return error;
        error = restart(&s,true,base);
        if (error) return error;
        job->transfer.progress(job->transfer.ctx,0,(uint32_t)job->transfer.size);
    }
    const char *error = upload(&s,false);
    return error ? error : restart(&s,false,job->generation);
}
