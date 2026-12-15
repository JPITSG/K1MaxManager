// SPDX-License-Identifier: GPL-2.0-or-later
// Phase 3 sends only the bundled, signed test object. Installation has no
// opcode. The only resume cursor is the one returned by the keyboard.
#include "k1_ble.h"
#include "../../firmware/k1max_ansi_rgb/app/stage.h"
#include "../../firmware/k1max_ansi_rgb/app/stage_release.h"
#include <stdio.h>
#include <string.h>

static const char *reason(unsigned code) {
    switch (code) {
        case STAGE_CAPACITY: return "Keyboard flash size or reserved area mismatch.";
        case STAGE_POWER: return "Wake or charge the keyboard to at least 30%, then resume.";
        case STAGE_TARGET: return "Keyboard rejected the target or image version.";
        case STAGE_SIGNATURE: return "Keyboard rejected the staging signature.";
        case STAGE_OCCUPIED: return "Staging space contains other data. Nothing was erased.";
        case STAGE_FLASH: return "Staging write or readback failed. Nothing was installed.";
        case STAGE_HASH: return "Keyboard rejected a page or the final image hash.";
        case STAGE_ORDER: return "Keyboard has not received every block. Resume the test.";
        default: return "Unexpected staging response.";
    }
}

static void packet(uint8_t frame[20], const uint8_t id[4], unsigned index, const uint8_t *image) {
    frame[0] = STAGE_PACKET;
    frame[1] = id[0];
    stage_set_index(frame, index);
    if (index == STAGE_START || index == STAGE_FINISH) {
        memcpy(frame+4, id, 4);
        memcpy(frame+8, stage_manifest, 12);
    } else if (index < STAGE_FIRST) {
        if (index < 4) memcpy(frame+4, stage_manifest+index*16, 16);
        else memcpy(frame+4, stage_signature+(index-4)*16, 16);
    } else {
        unsigned offset = (index-STAGE_FIRST)*STAGE_BLOCK;
        unsigned remaining = K1_STAGE_BYTES-offset;
        memset(frame+4, 0xFF, 16);
        memcpy(frame+4, image+offset, remaining < 16 ? remaining : 16);
    }
}

const char *k1_ble_stage(const k1_ble_io *io, const char *version, const uint8_t nonce[4], const k1_stage_job *job) {
    if (strcmp(version, K1_STAGE_VERSION)) return "Staging requires radio " K1_STAGE_VERSION ". Update the radio over USB.";
    if (!job || !job->image || job->size != K1_STAGE_BYTES ||
        k1_radio_image_check(job->image, job->size, K1_STAGE_VERSION))
        return "Invalid bundled radio image.";
    uint8_t hash[32];
    k1_sha256(job->image, job->size, hash);
    if (memcmp(hash, stage_manifest+32, 32)) return "Bundled image does not match the signed test object.";

    uint8_t id[4], ack[K1_BLE_SIZE], frame[20];
    if (io->read(io->ctx, ack) != 8) return "Cannot read staging channel.";
    memcpy(id, nonce, 4);
    if (!memcmp(id, ack+4, 4)) id[0] ^= 1;
    const unsigned end = STAGE_FIRST + (K1_STAGE_BYTES+15)/16;
    unsigned next = STAGE_START, stalled = 0, sent_limit = 0;
    io->log(io->ctx, K1_LOG_INFO, "BLE: checking staging capacity, power and signed manifest.");
    while (stalled < 12) {
        // Small bursts with cumulative acknowledgements. Never cross the
        // signature boundary or a page write before receiving its ACK.
        unsigned limit = next + 1;
        if (next < end) {
            unsigned boundary = next < STAGE_FIRST ? STAGE_FIRST :
                next + STAGE_PAGE/16 - (next-STAGE_FIRST)%(STAGE_PAGE/16);
            limit = next + (stalled ? 1 : 8);
            if (limit > boundary) limit = boundary;
            if (limit > end) limit = end;
        }
        for (unsigned i = next; i < limit; ++i) {
            if (job->pause(job->ctx)) return "Paused. Resume to continue from verified flash.";
            packet(frame, id, i, job->image);
            if (!io->write(io->ctx, frame, 20)) return "Stage write interrupted. Reconnect and resume.";
            io->sleep_ms(io->ctx, 10);
        }
        // A delayed cumulative ACK can cover an earlier, longer burst.
        if (next < end && limit > sent_limit) sent_limit = limit;
        ++stalled;
        io->sleep_ms(io->ctx, stalled > 1 ? 140 : 35);
        if (io->read(io->ctx, ack) != 8) return "Stage read interrupted. Reconnect and resume.";
        if (ack[0] != STAGE_ACK || memcmp(ack+4, id, 4)) continue;
        unsigned cursor = stage_index(ack);
        if (ack[1] == STAGE_VERIFIED) {
            if (next != STAGE_FINISH || cursor != end) return "Premature verification reply.";
            return NULL;
        }
        if (ack[1] != STAGE_OK) return reason(ack[1]);
        if (next == STAGE_FINISH) continue;
        if (next == STAGE_START) {
            if (cursor != 0) return "Bad staging start reply.";
        } else {
            if (cursor <= next) continue;
            bool resume = next < STAGE_FIRST && sent_limit == STAGE_FIRST;
            if (cursor > end || (cursor > sent_limit && !resume) ||
                (resume && cursor > STAGE_FIRST && cursor != end &&
                 (cursor-STAGE_FIRST) % (STAGE_PAGE/16))) return "Bad staging block number.";
            if (resume && cursor >= STAGE_FIRST) {
                unsigned bytes = cursor == end ? K1_STAGE_BYTES : (cursor-STAGE_FIRST)*16;
                char log[100];
                snprintf(log, sizeof(log), "STM32: signature accepted. %u of %u bytes already verified.", bytes, K1_STAGE_BYTES);
                io->log(io->ctx, K1_LOG_INFO, log);
            }
        }
        stalled = 0;
        next = cursor;
        if (cursor >= STAGE_FIRST) {
            unsigned bytes = cursor == end ? K1_STAGE_BYTES : (cursor-STAGE_FIRST)*16;
            job->progress(job->ctx, bytes, K1_STAGE_BYTES);
            if (cursor == end) {
                io->log(io->ctx, K1_LOG_INFO, "BLE: requesting final signature and SHA-256 verification from flash.");
                next = STAGE_FINISH;
            }
        }
    }
    return "No staging progress. Check firmware and Bluetooth, then resume.";
}
