// SPDX-License-Identifier: MIT
// Phase 5 sender. A transport ACK is never proof of a successful install.
#include "k1_ota.h"
#include "../../firmware/k1max_ansi_rgb/app/radio_install.h"
#include "../../firmware/k1max_ansi_rgb/app/stage_release.h"
#include <stdio.h>
#include <string.h>

_Static_assert(K1_HEADER_BYTES == sizeof(ota_metadata), "Header progress size");

static const char paused[] = "Paused. Resume to continue from verified flash.";
static const char interrupted[] = "Transfer interrupted. Reconnect and resume.";
static const char rollback[] = "Startup failed. Slot A recovered. Save the log and use USB.";
static const char no_reply[] = "No keyboard reply. Check the BT slot, tap Shift once and retry.";
static const char no_key[] = "Signing key mismatch. Use the original Windows account or set up via USB.";
static const char unknown[] = "Restart unconfirmed. Reconnect and check again.";

static const char *reason(unsigned status) {
    switch (status) {
        case OTA_RF_POWER: return "Charge to at least 60% or connect USB power and retry.";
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
    bool radio, dry_run;
    const uint8_t *alternate;
    ota_metadata meta;
} sender;

static void log_line(sender *s, const char *line) {
    s->io->log(s->io->ctx, K1_LOG_INFO, line);
}

static void step(sender *s, k1_update_step what, unsigned done, unsigned total) {
    if (s->job && s->job->step) s->job->step(s->job->session,what,done,total);
}

static bool sign_image(sender *s, unsigned base) {
    step(s,K1_SIGN,0,0);
    log_line(s,"Signing the update header and page hashes.");
    const k1_stage_job *t = &s->job->transfer;
    ota_metadata *m = &s->meta;
    k1_candidate h = {"K1SLOT4", 0x3434, 0x0A10, K1_ALTERNATE, (uint32_t)t->size,
                      s->job->generation, base, 1, {0}};
    if (s->radio) {
        memcpy(h.tag,s->dry_run ? "K1RAD6T" : "K1RAD6I",8);
        h.link=0;
        h.version=32;
    }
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
    bool wake = op==OTA_INFO;
    for (unsigned i=0; i<8; ++i) {
        if (s->job && s->job->transfer.pause(s->job->transfer.ctx)) return -1;
        if (wake && i==2) log_line(s,"Still waiting for the keyboard. Sending another read-only wake request.");
        if (send_frame(s, op)) {
            s->io->sleep_ms(s->io->ctx, i ? 160 : 60);
            int status = receive(s,value);
            if (status>0 || (!wake && status<0)) return status;
        } else if (!wake) return -1;
        // Never replay an activation request. The read-only INFO command
        // is safe to retry when the first link operation loses its reply.
        if (wake) s->io->sleep_ms(s->io->ctx, 250);
    }
    return 0;
}

static int info(sender *s, unsigned *version) {
    step(s,K1_WAKE,0,0);
    log_line(s,"BLE: requesting a fresh keyboard version and slot.");
    int status = query(s, OTA_INFO, version);
    if (status == OTA_A || status == OTA_B || status == OTA_ROLLBACK || status == OTA_TRIAL) {
        if (!*version || *version > 9999) return -1;
        step(s,K1_READY,0,0);
        char line[120];
        snprintf(line, sizeof(line), "STM32: running %u.%u.%u in slot %c%s.", *version/100,
                 *version/10%10, *version%10, status == OTA_B || status == OTA_TRIAL ? 'B' : 'A',
                 status == OTA_TRIAL ? " (trial)" : status == OTA_ROLLBACK ? " (rollback)" : "");
        log_line(s,line);
    }
    return status;
}

char k1_ble_version(const k1_ble_io *io, const uint8_t nonce[4], char version[12]) {
    sender s = {.io=io};
    uint8_t previous[K1_BLE_SIZE];
    version[0] = 0;
    if (io->read(io->ctx, previous) != 8) return 0;
    memcpy(s.id, nonce, 4);
    // query() increments the ID before sending. Even a random collision
    // with the last reply in the radio must never count as a fresh read.
    if ((uint8_t)(s.id[0]+1) == previous[4]) fresh(&s);
    unsigned generation = 0;
    int status = info(&s, &generation);
    if (status != OTA_A && status != OTA_B) return 0;
    k1_version_format((k1_version){generation/100, generation/10%10, generation%10}, version);
    return status == OTA_A ? 'A' : 'B';
}

static const char *confirm_running(sender *s, int slot) {
    uint8_t expected[32], actual[32];
    if (slot == OTA_B && s->alternate) memcpy(expected,s->alternate,32);
    else if (slot == OTA_B) k1_sha256(s->job->transfer.image, s->job->transfer.size, expected);
    else memcpy(expected,s->job->factory_hash,32);
    for (unsigned i=0; i<16; ++i) {
        if (s->job->transfer.pause(s->job->transfer.ctx)) return paused;
        step(s,K1_DIGEST,i+1,16);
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
    int status = 0;
    step(s,K1_POWER,0,0);
    log_line(s,"STM32: checking power and transfer readiness.");
    for (unsigned i=0; i<6; ++i) {
        if (job->pause(job->ctx)) return paused;
        status = query(s, s->radio ? RF_BEGIN : OTA_BEGIN, &next);
        if (status!=STAGE_POWER && status!=OTA_RF_POWER) break;
        // After STOP the first battery sample may have expired. Recheck
        // readiness only, with a new session ID and the original thresholds.
        if (!i) log_line(s,"Waiting for a fresh battery reading or stable power.");
        if (i<5) s->io->sleep_ms(s->io->ctx,700);
    }
    if (status <= 0) return no_reply;
    if (status != OTA_NEXT || next != OTA_FIRST) return reason(status);
    unsigned end = ota_end((unsigned)job->size), sent = next, stalled = 0;
    step(s,K1_HEADER,0,OTA_DATA-OTA_FIRST);
    log_line(s,"BLE: sending signed metadata for keyboard authorization.");
    while (next < end) {
        if (stalled >= 24) return interrupted;
        if (stalled==3 || stalled==12) {
            char line[112];
            snprintf(line,sizeof(line),"BLE: waiting for %s block %u (retry %u).",
                     next<OTA_DATA ? "header" : "image",next<OTA_DATA?next-OTA_FIRST:next-OTA_DATA,stalled);
            log_line(s,line);
        }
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
        if (status == OTA_LEAVE_B && leaving && sent == OTA_DATA && cursor == OTA_DATA) {
            log_line(s,"STM32: newer release authorized by Slot B.");
            return NULL;
        }
        if (status != OTA_NEXT) return reason(status);
        if (cursor <= next) continue;
        bool resume = next < OTA_DATA && sent == OTA_DATA && cursor >= OTA_DATA;
        if (cursor > end || (cursor > sent && !resume) ||
            (resume && (leaving || (cursor != end && (cursor-OTA_DATA)%64)))) return "Unexpected update cursor.";
        if (cursor<OTA_DATA) {
            step(s,K1_HEADER,cursor-OTA_FIRST,OTA_DATA-OTA_FIRST);
            if (next==OTA_FIRST || (cursor-OTA_FIRST)/64 != (next-OTA_FIRST)/64) {
                char line[96];
                snprintf(line,sizeof(line),"STM32: header blocks acknowledged %u/%u.",cursor-OTA_FIRST,OTA_DATA-OTA_FIRST);
                log_line(s,line);
            }
        }
        if (next==OTA_DATA && cursor>OTA_DATA) log_line(s,"STM32: first image blocks acknowledged.");
        stalled = 0;
        next = cursor;
        if (next >= OTA_DATA) {
            unsigned bytes = next == end ? (unsigned)job->size : (next-OTA_DATA)*16;
            if (resume) {
                step(s,K1_ACCEPTED,0,0);
                char line[112];
                snprintf(line,sizeof(line),"STM32: signatures accepted. %u of %u bytes already verified.",bytes,(unsigned)job->size);
                log_line(s,line);
            }
            job->progress(job->ctx, bytes, (unsigned)job->size);
        }
    }
    log_line(s,s->radio ? "STM32: checking decompressed radio SHA-256 and CRC." :
                         "BLE: verifying the complete image and signature from slot B.");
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
    if (strcmp(radio,"0.3.0") && strcmp(radio,"0.3.1") && strcmp(radio,K1_STAGE_VERSION)) return "Wireless updates require radio 0.3.0, 0.3.1 or 0.3.2.";
    if (!job || !job->factory_hash || !job->confirmed_slot || !job->transfer.image || job->transfer.size <= 1024 || job->transfer.size > K1_SLOT_SIZE ||
        !job->generation || job->generation > 9999) return "Invalid wireless keyboard image.";
    *job->confirmed_slot = 0;
    sender s = {.io=io, .job=job};
    memcpy(s.id, nonce, 4);
    unsigned current = 0, base = 0;
    int slot = info(&s, &current);
    if (slot <= 0) return job->transfer.pause(job->transfer.ctx) ? paused : no_reply;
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

static const char *radio_result(unsigned result) {
    switch (result) {
        case RF_OK: return NULL;
        case RF_MODEL: return "Radio model or source version mismatch. No update started.";
        case RF_PROTOCOL: return "Radio setup failed. Activation was not requested.";
        case RF_TRANSFER: return "Radio block or CRC failed. Activation was not requested.";
        case RF_VERIFY: return "Radio rejected verification. Activation was not requested.";
        case RF_ACTIVATE: return "Activation reply missing. Check the radio version.";
        case RF_VERSION: return "Radio startup version unconfirmed. Check via USB.";
        case RF_POWER: return "Power check failed. Charge before retrying.";
        case RF_CORRUPT: return "Radio package did not verify. No update started.";
        case RF_TIMEOUT: return "Radio maintenance timed out. Check via USB.";
        default: return "Radio operation unconfirmed. Check the installed version.";
    }
}

const char *k1_ble_radio(const k1_ble_io *io,const char *radio,const uint8_t nonce[4],const k1_ota_job *job,
                         const uint8_t alternate_hash[32],bool dry_run,bool (*newest)(void *ctx)) {
    if (strcmp(radio,"0.3.0") && strcmp(radio,"0.3.1") && strcmp(radio,K1_STAGE_VERSION)) return "Radio 0.3.0 is required first.";
    if (!job || !job->transfer.image || job->transfer.size<=RF_FLASH || job->transfer.size>RF_FLASH+RF_RAM ||
        !alternate_hash || !job->factory_hash || !job->confirmed_slot || !newest) return "Invalid radio package.";
    *job->confirmed_slot=0;
    sender s={.io=io,.job=job,.radio=true,.dry_run=dry_run,.alternate=alternate_hash};
    memcpy(s.id,nonce,4);
    unsigned current=0;
    int slot=info(&s,&current);
    if (slot<=0) return job->transfer.pause(job->transfer.ctx) ? paused : no_reply;
    if ((slot!=OTA_A && slot!=OTA_B) || current!=job->generation)
        return "Install the bundled keyboard via BT first.";
    const char *error=confirm_running(&s,slot);
    if (error) return error;
    if (!dry_run && !strcmp(radio,K1_STAGE_VERSION)) {
        log_line(&s,"Radio " K1_STAGE_VERSION " is already running. No installation requested.");
        return NULL;
    }
    unsigned base;
    int status=query(&s,OTA_BASE,&base);
    if (status!=OTA_BASE_OK) return status>0 ? reason(status) : no_reply;
    if (!sign_image(&s,30+(unsigned)(radio[4]-'0'))) return "Cannot sign the radio transfer with the enrolled Windows key.";
    error=upload(&s,false);
    if (error || dry_run) return error;
    if (!job->activate(job->transfer.ctx)) return paused;
    log_line(&s,"Radio verified in keyboard storage. Bluetooth will go offline during local installation.");
    uint8_t activation[4];
    memcpy(activation,s.id,4);
    for (unsigned attempt=0;attempt<4;++attempt) {
        if (!send_frame(&s,RF_APPLY)) break;
        io->sleep_ms(io->ctx,150);
        unsigned cursor;
        int ack=receive(&s,&cursor);
        if (ack<0 || ack==OTA_RF_START) break;
        if (ack && ack!=OTA_CHECKED) return reason(ack);
    }
    // Never automatically replay the installation. Reopen the same device
    // and check the actual revision, local SPI result and keyboard identity.
    io->sleep_ms(io->ctx,25000);
    for (unsigned attempt=0;attempt<72;++attempt) {
        if (attempt) io->sleep_ms(io->ctx,3000);
        if (!job->reconnect(job->session)) continue;
        unsigned blocks=0;
        int result=query(&s,RF_STATUS,&blocks);
        if (result<OTA_RF_REPLY) continue;
        // A fresh challenge was answered. Bind the report to this installation.
        memcpy(s.id,activation,4);
        int check=0;
        for (unsigned n=0;n<6 && check<OTA_RF_REPLY;++n) {
            if (!send_frame(&s,RF_TOKEN)) break;
            io->sleep_ms(io->ctx,150);
            check=receive(&s,&blocks);
        }
        if (check!=result || result==OTA_RF_REPLY+RF_IDLE) return "Missing radio update receipt. Check via USB.";
        char line[120];
        snprintf(line,sizeof(line),"STM32: radio install result %d, %u blocks acknowledged.",result-OTA_RF_REPLY,blocks);
        log_line(&s,line);
        error=radio_result(result-OTA_RF_REPLY);
        if (error) return error;
        if (blocks!=(K1_STAGE_BYTES+15)/16 || !newest(job->session))
            return "Radio version or block count unconfirmed. Check via USB.";
        unsigned version=0;
        if (info(&s,&version)!=slot || version!=current) return "Keyboard changed during radio update.";
        return confirm_running(&s,slot);
    }
    return "No Bluetooth reconnection. Keep power on and check via USB.";
}
