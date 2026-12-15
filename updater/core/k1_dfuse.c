// SPDX-License-Identifier: GPL-2.0-or-later
// STM32 system-bootloader flashing (USB DFU 1.1 with ST's DfuSe extensions,
// UM0424/AN3156): erase sectors, program with explicit address pointers,
// read back everything written, then leave DFU to start the application.
#include "k1core.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

enum { DFU_DNLOAD = 1, DFU_UPLOAD = 2, DFU_GETSTATUS = 3, DFU_CLRSTATUS = 4, DFU_ABORT = 6 };
enum { STATE_IDLE = 2, STATE_DNBUSY = 4, STATE_DNLOAD_IDLE = 5, STATE_ERROR = 10 };
enum { CMD_SET_ADDRESS = 0x21, CMD_ERASE = 0x41 };
enum { OUT = 0x21, IN = 0xA1 };

typedef struct { uint8_t status, state; uint32_t poll; } dfu_status;
typedef struct {
    const k1_dfu_io *io;
    uint8_t interface_number;
    uint16_t transfer_size;
    char *error;
    size_t error_size;
} session;

static int fail(session *s, const char *format, ...) {
    va_list args;
    va_start(args, format);
    if (s->error && s->error_size) vsnprintf(s->error, s->error_size, format, args);
    va_end(args);
    return K1_EFAIL;
}

static void note(session *s, int level, const char *format, ...) {
    char line[200];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (s->io->log) s->io->log(s->io->ctx, level, line);
}

static void pause_ms(session *s, unsigned ms) { if (s->io->sleep_ms) s->io->sleep_ms(s->io->ctx, ms); }
static void report(session *s, int stage, uint32_t done, uint32_t total) {
    if (s->io->progress) s->io->progress(s->io->ctx, stage, done, total);
}

static int control(session *s, uint8_t type, uint8_t request, uint16_t value, uint8_t *data, uint16_t length) {
    return s->io->control(s->io->ctx, type, request, value, s->interface_number, data, length);
}

static bool get_status(session *s, dfu_status *out) {
    uint8_t b[6] = {0};
    if (control(s, IN, DFU_GETSTATUS, 0, b, sizeof(b)) != (int)sizeof(b)) return false;
    out->status = b[0];
    out->poll = b[1] | (uint32_t)b[2] << 8 | (uint32_t)b[3] << 16;
    out->state = b[4];
    return true;
}

static const char *status_name(uint8_t status) {
    static const char *names[] = {"OK", "errTARGET", "errFILE", "errWRITE", "errERASE", "errCHECK_ERASED",
                                  "errPROG", "errVERIFY", "errADDRESS", "errNOTDONE", "errFIRMWARE",
                                  "errVENDOR", "errUSBR", "errPOR", "errUNKNOWN", "errSTALLEDPKT"};
    return status < sizeof(names) / sizeof(names[0]) ? names[status] : "error";
}

static int to_idle(session *s) {
    for (int attempt = 0; attempt < 5; ++attempt) {
        dfu_status st;
        if (!get_status(s, &st)) { pause_ms(s, 50); continue; }
        if (st.state == STATE_IDLE && st.status == 0) return K1_OK;
        control(s, OUT, st.state == STATE_ERROR ? DFU_CLRSTATUS : DFU_ABORT, 0, NULL, 0);
        pause_ms(s, 10);
    }
    return fail(s, "Bootloader did not return to dfuIDLE");
}

/* The bootloader executes a download on the following GETSTATUS and reports
 * dfuDNBUSY with a poll interval until the operation has completed. */
static int wait_download(session *s, const char *what, uint32_t address) {
    unsigned errors = 0;
    for (unsigned i = 0; i < 500; ++i) {
        dfu_status st;
        if (!get_status(s, &st)) {
            if (++errors > 5) return fail(s, "%s 0x%08lX: no status from bootloader", what, (unsigned long)address);
            pause_ms(s, 100);
            continue;
        }
        if (st.status != 0) return fail(s, "%s 0x%08lX failed: %s", what, (unsigned long)address, status_name(st.status));
        if (st.state == STATE_DNBUSY) {
            pause_ms(s, st.poll ? (st.poll > 5000 ? 5000 : st.poll) : 5);
            continue;
        }
        if (st.state == STATE_DNLOAD_IDLE) return K1_OK;
        return fail(s, "%s 0x%08lX: unexpected bootloader state %u", what, (unsigned long)address, st.state);
    }
    return fail(s, "%s 0x%08lX: bootloader stayed busy", what, (unsigned long)address);
}

static int command(session *s, uint8_t code, uint32_t address, const char *what) {
    uint8_t b[5] = {code, (uint8_t)address, (uint8_t)(address >> 8), (uint8_t)(address >> 16), (uint8_t)(address >> 24)};
    if (control(s, OUT, DFU_DNLOAD, 0, b, sizeof(b)) != (int)sizeof(b))
        return fail(s, "%s 0x%08lX: request rejected", what, (unsigned long)address);
    return wait_download(s, what, address);
}

static int write_chunk(session *s, uint32_t address, const uint8_t *data, uint16_t length) {
    int r = command(s, CMD_SET_ADDRESS, address, "Set address");
    if (r) return r;
    uint8_t buffer[4096];
    memcpy(buffer, data, length);
    if (control(s, OUT, DFU_DNLOAD, 2, buffer, length) != length)
        return fail(s, "Write 0x%08lX: transfer failed", (unsigned long)address);
    return wait_download(s, "Write", address);
}

/* Reads [address, address+length) and compares it with expect, or with
 * erased flash when expect is NULL. During preflight, a data mismatch
 * means replacement is needed. A USB read error always stops the job. */
static int read_compare(session *s, uint32_t address, const uint8_t *expect, uint32_t length,
                        uint32_t *done, uint32_t total, bool *same) {
    int r = command(s, CMD_SET_ADDRESS, address, "Set address");
    if (r) return r;
    if ((r = to_idle(s))) return r;
    uint8_t buffer[4096];
    for (uint32_t offset = 0, block = 2; offset < length; offset += s->transfer_size, ++block) {
        uint16_t n = (uint16_t)(length - offset < s->transfer_size ? length - offset : s->transfer_size);
        if (control(s, IN, DFU_UPLOAD, (uint16_t)block, buffer, n) != n)
            return fail(s, "Read back 0x%08lX failed", (unsigned long)(address + offset));
        for (uint16_t i = 0; i < n; ++i) {
            uint8_t want = expect ? expect[offset + i] : 0xFF;
            if (buffer[i] != want && same) *same = false;
            else if (buffer[i] != want)
                return fail(s, "Verify mismatch at 0x%08lX (read %02X, expected %02X)", (unsigned long)(address + offset + i),
                            buffer[i], want);
        }
        *done += n;
        if (total) report(s, 2, *done, total);
    }
    return to_idle(s);
}

typedef struct { uint32_t start, end; } range; /* Offsets from the flash base. */

static unsigned image_ranges(size_t length, range out[2]) {
    const uint32_t gap = K1_KB_SETTINGS_ADDRESS - K1_KB_FLASH_BASE, gap_end = gap + K1_KB_SETTINGS_SIZE;
    unsigned count = 0;
    out[count++] = (range){0, (uint32_t)(length < gap ? length : gap)};
    if (length > gap_end) out[count++] = (range){gap_end, (uint32_t)length};
    return count;
}

static bool touches(const k1_sector *sector, uint32_t base, range r) {
    uint32_t start = sector->start - base, end = start + sector->size;
    return r.start < end && start < r.end;
}

const char *k1_dfuse_plan_check(const k1_dfu_target *target, const uint8_t *image, size_t length, bool keep_settings) {
    const k1_dfuse_layout *layout = &target->layout;
    if (target->descriptor.dfu_version != 0x011A) return "Device is not an STM32 DfuSe bootloader";
    if (!strstr(layout->name, "Flash") || layout->base != K1_KB_FLASH_BASE || !layout->count)
        return "Bootloader does not expose internal flash at 0x08000000";
    uint64_t expect = layout->base;
    bool settings = false;
    for (unsigned i = 0; i < layout->count; ++i) {
        const k1_sector *sector = &layout->sectors[i];
        if (sector->start != expect) return "Bootloader flash layout is not contiguous";
        expect += sector->size;
        if (sector->start == K1_KB_SETTINGS_ADDRESS && sector->size == K1_KB_SETTINGS_SIZE) settings = true;
    }
    if (!settings) return "Bootloader flash layout lacks the 16 KiB settings sector at 0x08004000";
    if (length > expect - layout->base) return "Keyboard image is larger than the bootloader's flash";
    if (length <= 0x8000 || length > 0x20000 || layout->sectors[0].size != 0x4000 ||
        layout->count < 5 || layout->sectors[2].size != 0x4000 || layout->sectors[3].size != 0x4000 ||
        layout->sectors[4].size != 0x10000) return "Unexpected keyboard flash geometry";
    if (target->descriptor.transfer_size < 8 || target->descriptor.transfer_size > 4096 ||
        target->descriptor.transfer_size % 4) return "Invalid DFU transfer size";
    range ranges[2];
    unsigned count = image_ranges(length, ranges);
    for (unsigned i = 0; i < layout->count; ++i) {
        const k1_sector *sector = &layout->sectors[i];
        bool used = sector->start == K1_KB_SETTINGS_ADDRESS && !keep_settings;
        for (unsigned r = 0; r < count; ++r) used |= touches(sector, layout->base, ranges[r]);
        if (used && (sector->flags & 7) != 7) return "Bootloader marks a required sector read-only or unreadable";
    }
    /* The settings sector is skipped, so the image may contain only fill there. */
    uint32_t gap = K1_KB_SETTINGS_ADDRESS - K1_KB_FLASH_BASE;
    for (uint32_t i = gap + 1; i < gap + K1_KB_SETTINGS_SIZE && i < length; ++i) {
        if (image[i] != image[gap]) return "Keyboard image places data in the settings sector";
    }
    return NULL;
}

int k1_dfuse_flash(const k1_dfu_io *io, const k1_dfu_target *target, const uint8_t *image, size_t length,
                   bool keep_settings, char *error, size_t error_size) {
    session s = {io, target->descriptor.interface_number, target->descriptor.transfer_size, error, error_size};
    if (error && error_size) error[0] = 0;
    const char *problem = k1_dfuse_plan_check(target, image, length, keep_settings);
    if (problem) return fail(&s, "%s", problem);
    const k1_dfuse_layout *layout = &target->layout;
    range ranges[2];
    unsigned count = image_ranges(length, ranges);
    uint32_t total_flash = 0;
    for (unsigned i = 0; i < layout->count; ++i) total_flash += layout->sectors[i].size;
    note(&s, K1_LOG_DETAIL, "Bootloader: %s, %lu KiB, transfer %u B", layout->name, (unsigned long)(total_flash / 1024),
         s.transfer_size);

    int r = to_idle(&s);
    if (r) return r;

    bool keep_loader = true;
    uint32_t compared = 0;
    if ((r = read_compare(&s, layout->base, image, 0x4000, &compared, 0, &keep_loader))) return r;
    if (keep_loader) note(&s, K1_LOG_INFO, "Recovery loader already matches. Keeping sector 0.");

    unsigned erase[48], erase_count = 0;
    for (unsigned i = 0; i < layout->count; ++i) {
        const k1_sector *sector = &layout->sectors[i];
        bool used = sector->start == K1_KB_SETTINGS_ADDRESS && !keep_settings;
        for (unsigned j = 0; j < count; ++j) used |= touches(sector, layout->base, ranges[j]);
        if (used) erase[erase_count++] = i;
    }
    note(&s, K1_LOG_INFO, "Erasing %u sectors%s", erase_count - (unsigned)keep_loader, keep_settings ? "; settings sector kept" : ", including settings");
    // Keep sector 0 intact until the replacement application has passed
    // readback. A wired bootstrap still needs ROM DFU if sector 0 loses power.
    for (unsigned i = 1; i < erase_count; ++i) {
        const k1_sector *sector = &layout->sectors[erase[i]];
        note(&s, K1_LOG_DETAIL, "Erase 0x%08lX (%lu KiB)", (unsigned long)sector->start, (unsigned long)(sector->size / 1024));
        if ((r = command(&s, CMD_ERASE, sector->start, "Erase"))) return r;
        report(&s, 0, i, erase_count-1);
    }

    uint32_t written = 0, to_write = 0;
    for (unsigned j = 0; j < count; ++j) to_write += ranges[j].end - ranges[j].start;
    uint32_t to_verify = to_write + (keep_settings ? 0 : K1_KB_SETTINGS_SIZE);
    if (keep_loader) to_write -= ranges[0].end;
    note(&s, K1_LOG_INFO, "Writing %lu bytes", (unsigned long)to_write);
    // Program reset vectors last. A failed transfer must never publish an
    // entry point for an incomplete loader. Verify each range before advancing.
    const range order[] = {ranges[1], {8, ranges[0].end}, {0, 8}};
    for (unsigned j = 0; j < (keep_loader ? 1u : 3u); ++j) {
        if (j == 1) {
            note(&s, K1_LOG_INFO, "Application verified. Writing recovery loader.");
            if ((r = command(&s, CMD_ERASE, layout->base, "Erase"))) return r;
        }
        for (uint32_t offset = order[j].start; offset < order[j].end; offset += s.transfer_size) {
            uint32_t left = order[j].end - offset;
            uint16_t n = (uint16_t)(left < s.transfer_size ? left : s.transfer_size);
            if ((r = write_chunk(&s, layout->base + offset, image + offset, n))) return r;
            written += n;
            report(&s, 1, written, to_write);
        }
        if (!keep_loader && j < 2) {
            uint32_t checked = 0;
            if ((r = read_compare(&s, layout->base + order[j].start, image + order[j].start,
                                  order[j].end-order[j].start, &checked, 0, NULL))) return r;
        }
    }

    uint32_t verified = 0;
    note(&s, K1_LOG_INFO, "Verifying %lu bytes", (unsigned long)to_verify);
    for (unsigned j = 0; j < count; ++j) {
        if ((r = read_compare(&s, layout->base + ranges[j].start, image + ranges[j].start, ranges[j].end - ranges[j].start,
                              &verified, to_verify, NULL)))
            return r;
    }
    if (!keep_settings && (r = read_compare(&s, K1_KB_SETTINGS_ADDRESS, NULL, K1_KB_SETTINGS_SIZE, &verified, to_verify, NULL)))
        return r;

    /* Leave DFU: address pointer at the vector table, then a zero-length
     * download. The bootloader resets on the status request; ignore errors. */
    if ((r = command(&s, CMD_SET_ADDRESS, layout->base, "Set address"))) return r;
    control(&s, OUT, DFU_DNLOAD, 2, NULL, 0);
    dfu_status st;
    (void)get_status(&s, &st);
    note(&s, K1_LOG_INFO, "Verified; starting keyboard firmware");
    return K1_OK;
}
