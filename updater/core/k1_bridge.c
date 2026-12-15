// SPDX-License-Identifier: GPL-2.0-or-later
// LKBT51 radio maintenance and update through the keyboard's raw HID bridge.
// This is a direct port of scripts/KeychronRadioUpdate.cs, whose transfers
// were verified on hardware (docs/radio-updater.md). Keep the two in step.
#include "k1core.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static void note(k1_bridge *b, int level, const char *format, ...) {
    char line[200];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (b->io->log) b->io->log(b->io->ctx, level, line);
}

static int fail(k1_bridge *b, int code, const char *format, ...) {
    va_list args;
    va_start(args, format);
    vsnprintf(b->error, sizeof(b->error), format, args);
    va_end(args);
    return code;
}

static void pause_ms(k1_bridge *b, unsigned ms) { b->io->sleep_ms(b->io->ctx, ms); }
static uint64_t now_ms(k1_bridge *b) { return b->io->now_ms(b->io->ctx); }

static void trace(k1_bridge *b, const char *tag, const uint8_t *data, unsigned length) {
    char line[8 + K1_REPORT_SIZE * 3];
    int used = snprintf(line, sizeof(line), "%s", tag);
    for (unsigned i = 0; i < length && i < K1_REPORT_SIZE && used + 3 < (int)sizeof(line); ++i)
        used += snprintf(line + used, sizeof(line) - (size_t)used, " %02X", data[i]);
    if (b->io->log) b->io->log(b->io->ctx, K1_LOG_TRACE, line);
}

void k1_bridge_init(k1_bridge *bridge, const k1_hid_io *io) {
    memset(bridge, 0, sizeof(*bridge));
    bridge->io = io;
}

static int send_raw(k1_bridge *b, const uint8_t *raw, unsigned length) {
    uint8_t report[K1_REPORT_SIZE] = {0};
    memcpy(report + 1, raw, length);
    trace(b, "TX", report, sizeof(report));
    if (b->io->write(b->io->ctx, report, sizeof(report)) < 0) {
        b->io_error = true;
        return fail(b, K1_EFAIL, "USB write to the keyboard failed");
    }
    return K1_OK;
}

/* >0 report length, 0 timeout, <0 device error. A remaining time that has
 * already expired is an ordinary timeout. */
static int read_report(k1_bridge *b, uint8_t report[K1_REPORT_SIZE], int64_t timeout) {
    if (timeout < 0) timeout = 0;
    memset(report, 0, K1_REPORT_SIZE);
    int n = b->io->read(b->io->ctx, report, K1_REPORT_SIZE, (int)timeout);
    if (n < 0) {
        b->io_error = true;
        fail(b, K1_EFAIL, "USB read from the keyboard failed");
        return -1;
    }
    // A 0x6D response may contain the flash UID, including on late replies.
    if (n >= 10 && report[1] == 3 && report[2] == 0xAA && report[3] == 0x57 && report[9] == 0x6D)
        note(b, K1_LOG_TRACE, "RX 0x6D (radio identity omitted)");
    else if (n > 0) trace(b, "RX", report, (unsigned)n);
    return n;
}

static int64_t remaining(k1_bridge *b, uint64_t start, unsigned timeout) {
    return (int64_t)timeout - (int64_t)(now_ms(b) - start);
}

/* Bridge request: AA 55/56 len ~len seq payload checksum16. */
static int command(k1_bridge *b, const uint8_t *payload, unsigned length, bool ack, bool retry) {
    if (length > 25) return fail(b, K1_EFAIL, "Command too large for raw HID");
    if (!retry && ++b->sequence == 0) b->sequence = 1;
    uint8_t raw[32] = {0xAA, (uint8_t)(ack ? 0x56 : 0x55), (uint8_t)(length + 2), (uint8_t)~(length + 2), b->sequence};
    unsigned sum = 0;
    memcpy(raw + 5, payload, length);
    for (unsigned i = 0; i < length; ++i) sum += payload[i];
    raw[5 + length] = (uint8_t)sum;
    raw[6 + length] = (uint8_t)(sum >> 8);
    return send_raw(b, raw, sizeof(raw));
}

static int reply(k1_bridge *b, uint8_t code, unsigned timeout, uint8_t out[K1_REPORT_SIZE]) {
    uint64_t start = now_ms(b);
    while (remaining(b, start, timeout) > 0) {
        uint8_t r[K1_REPORT_SIZE];
        int n = read_report(b, r, remaining(b, start, timeout));
        if (n < 0) return K1_EFAIL;
        if (n == 0) break;
        if (n == K1_REPORT_SIZE && r[0] == 0 && r[1] == 3 && r[2] == 0xAA && r[3] == 0x57 && r[4] == (uint8_t)~r[5] &&
            r[7] == 0xA3 && r[9] == code) {
            if (r[10] != 0) return fail(b, K1_EFAIL, "Radio command %02X status %02X", code, r[10]);
            memcpy(out, r, K1_REPORT_SIZE);
            return K1_OK;
        }
        note(b, K1_LOG_TRACE, "Ignoring unrelated report");
    }
    return fail(b, K1_ETIMEOUT, "No reply to radio command %02X", code);
}

static unsigned checksum(const uint8_t *data, unsigned first, unsigned last) {
    unsigned sum = 0;
    for (unsigned i = first; i <= last; ++i) sum += data[i];
    return sum;
}

/* Factory-test frame AB cmd ...; 16-bit sum of raw bytes 1..28 in 30/31. */
static int factory(k1_bridge *b, uint8_t raw[32]) {
    unsigned sum = checksum(raw, 1, 28);
    raw[30] = (uint8_t)sum;
    raw[31] = (uint8_t)(sum >> 8);
    return send_raw(b, raw, 32);
}

static bool factory_reply(const uint8_t *r, int n, uint8_t cmd) {
    if (n != K1_REPORT_SIZE || r[0] != 0 || r[1] != 0xAB || r[2] != cmd) return false;
    unsigned sum = checksum(r, 2, 29);
    return r[31] == (uint8_t)sum && r[32] == (uint8_t)(sum >> 8);
}

/* Older keyboards drop READY after 0x62; this factory CS setter lets a retry
 * hold the radio's select/wake line before clocking (see the C# updater). */
static int chip_select(k1_bridge *b, bool high) {
    uint8_t raw[32] = {0xAB, 4, 0xA2, (uint8_t)high};
    raw[30] = (uint8_t)(raw[1] + raw[2] + raw[3]);
    return send_raw(b, raw, sizeof(raw));
}

/* Idempotent preflight queries only: bounded retries with an explicit wake. */
static int exchange(k1_bridge *b, const uint8_t *payload, unsigned length, bool ack, uint8_t out[K1_REPORT_SIZE]) {
    for (int attempt = 0; attempt < 3; ++attempt) {
        int r;
        if (attempt > 0) {
            note(b, K1_LOG_DETAIL, "Pre-waking radio through keyboard CS for %02X", payload[0]);
            if ((r = chip_select(b, false))) { chip_select(b, true); return r; }
            pause_ms(b, 40);
        }
        r = command(b, payload, length, ack, false);
        if (r == K1_OK) r = reply(b, payload[0], 1800, out);
        if (attempt > 0) {
            char saved[sizeof(b->error)];
            memcpy(saved, b->error, sizeof(saved));
            int released = chip_select(b, true);
            if (r == K1_OK && released) return released;
            memcpy(b->error, saved, sizeof(saved));
        }
        if (r != K1_ETIMEOUT) return r;
        if (attempt == 2) return r;
        note(b, K1_LOG_DETAIL, "Preflight timed out; retrying %02X", payload[0]);
        pause_ms(b, 100);
    }
    return K1_EFAIL;
}

int k1_bridge_protocol(k1_bridge *b) {
    uint8_t raw[32] = {0xA0};
    int r = send_raw(b, raw, sizeof(raw));
    if (r) return r;
    uint64_t start = now_ms(b);
    while (remaining(b, start, 1200) > 0) {
        uint8_t report[K1_REPORT_SIZE];
        int n = read_report(b, report, remaining(b, start, 1200));
        if (n < 0) return K1_EFAIL;
        if (n == 0) break;
        if (report[1] != 0xA0) continue;
        return report[2] == 2 ? K1_OK : fail(b, K1_EFAIL, "Unsupported keyboard bridge protocol %u", report[2]);
    }
    return fail(b, K1_ETIMEOUT, "Keyboard bridge did not answer");
}

int k1_bridge_transport(k1_bridge *b, int *transport, bool *usb_power) {
    uint8_t raw[32] = {0xAB, 5};
    int r = factory(b, raw);
    if (r) return r;
    uint64_t start = now_ms(b);
    while (remaining(b, start, 1800) > 0) {
        uint8_t report[K1_REPORT_SIZE];
        int n = read_report(b, report, remaining(b, start, 1800));
        if (n < 0) return K1_EFAIL;
        if (n == 0) break;
        if (!factory_reply(report, n, 5)) continue;
        *transport = report[3];
        *usb_power = report[4] == 0; /* Sense pin is active low. */
        return K1_OK;
    }
    return fail(b, K1_ETIMEOUT, "Cannot confirm keyboard transport");
}

int k1_bridge_diag(k1_bridge *b, uint8_t op, const uint8_t *args, unsigned count, uint8_t out[K1_REPORT_SIZE]) {
    if (count > 25) return fail(b, K1_EFAIL, "Diagnostic arguments too long");
    uint8_t raw[32] = {0xAB, 10, op};
    if (count) memcpy(raw + 3, args, count);
    int r = factory(b, raw);
    if (r) return r;
    uint64_t start = now_ms(b);
    while (remaining(b, start, 1500) > 0) {
        uint8_t report[K1_REPORT_SIZE];
        int n = read_report(b, report, remaining(b, start, 1500));
        if (n < 0) return K1_EFAIL;
        if (n == 0) break;
        if (!factory_reply(report, n, 10) || report[3] != op) continue;
        memcpy(out, report, K1_REPORT_SIZE);
        return K1_OK;
    }
    return fail(b, K1_ETIMEOUT, "No radio diagnostic reply; keyboard firmware lacks diagnostic protocol");
}

static int diag_status(k1_bridge *b, uint8_t s[K1_REPORT_SIZE]) {
    int r = k1_bridge_diag(b, 0, NULL, 0, s);
    if (r) return r;
    if (s[4] < 1 || s[4] > 2) return fail(b, K1_EFAIL, "Unsupported radio diagnostic protocol %u", s[4]);
    note(b, K1_LOG_DETAIL, "Bridge: READY=%u phase=%u queued=%u INT=%u timeouts=%lu%s", s[5], s[6], s[8], s[10],
         (unsigned long)(s[22] | s[23] << 8 | (uint32_t)s[24] << 16 | (uint32_t)s[25] << 24),
         s[4] >= 2 ? (s[26] ? " maintenance" : "") : "");
    return K1_OK;
}

int k1_radio_version(k1_bridge *b, char version[8]) {
    uint8_t r[K1_REPORT_SIZE];
    static const uint8_t query[] = {0x60};
    int result = exchange(b, query, sizeof(query), false, r);
    if (result) return result;
    if (memcmp(r + 11, "KCH_KB1", 7)) return fail(b, K1_EFAIL, "Unexpected radio model");
    for (int i = 0; i < 5; ++i) version[i] = r[23 + i] >= 0x20 && r[23 + i] < 0x7F ? (char)r[23 + i] : '?';
    version[5] = 0;
    if (r[4] > 25) {
        uint8_t next[K1_REPORT_SIZE];
        int n = read_report(b, next, 1500);
        if (n != K1_REPORT_SIZE || next[0] != 0 || next[1] != 3) return fail(b, K1_EFAIL, "Missing version continuation");
    }
    note(b, K1_LOG_DETAIL, "Running radio version %s", version);
    return K1_OK;
}

int k1_bridge_probe(k1_bridge *b, bool read_radio, k1_probe *out) {
    memset(out, 0, sizeof(*out));
    int r = k1_bridge_protocol(b);
    if (r) return r;
    out->bridge = true;
    if ((r = k1_bridge_transport(b, &out->transport, &out->usb_power))) return r;
    uint8_t s[K1_REPORT_SIZE];
    r = k1_bridge_diag(b, 0, NULL, 0, s);
    if (r == K1_EFAIL) return r;
    out->diag_protocol = r == K1_OK ? s[4] : 0;
    if (out->diag_protocol == 2 && s[28]=='B' && (s[29]=='A' || s[29]=='B')) out->boot_slot = (char)s[29];
    out->updating = out->diag_protocol == 2 && (s[26] || s[27]);
    if (read_radio && out->transport == K1_TRANSPORT_BT) {
        out->radio_read = true;
        r = k1_radio_version(b, out->radio_version);
        out->radio_ok = r == K1_OK;
        if (b->io_error) return K1_EFAIL; /* Otherwise b->error explains the radio. */
    }
    return K1_OK;
}

int k1_bridge_check_ble(k1_bridge *b, const uint8_t expected[20]) {
    if (b->maintenance_owned || b->io_error) return fail(b, K1_EFAIL, "USB bridge unavailable for Bluetooth test");
    const uint8_t query = 0x6D;
    uint8_t r[K1_REPORT_SIZE];
    // No maintenance, restart or CS manipulation. The STM32 assigns its
    // own SPI sequence, so use the full fresh challenge to reject old data.
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        if (attempt) pause_ms(b, 60);
        if (command(b, &query, 1, false, false) != K1_OK) return K1_EFAIL;
        int status = reply(b, query, 600, r);
        if (status == K1_ETIMEOUT) continue;
        if (status != K1_OK) return status;
        if (r[4] != 24 || r[11] != 20) return fail(b, K1_EFAIL, "Invalid 0x6D radio reply length");
        if (!memcmp(r + 12, expected, 20)) return K1_OK;
    }
    return fail(b, K1_ETIMEOUT, "No matching 0x6D reply from keyboard");
}

static int check_dfu_protocol(k1_bridge *b) {
    static const uint8_t query[] = {0x61};
    for (int attempt = 0; attempt < 12; ++attempt) {
        uint8_t info[K1_REPORT_SIZE];
        int r = command(b, query, sizeof(query), false, false);
        if (r == K1_OK) r = reply(b, 0x61, 750, info);
        if (r == K1_OK) {
            if (info[11] != 1 || info[12] != 1 || info[13] != 1) return fail(b, K1_EFAIL, "Unsupported radio DFU protocol");
            return K1_OK;
        }
        if (r != K1_ETIMEOUT || attempt == 11) return r;
        note(b, K1_LOG_DETAIL, "Retrying read-only DFU protocol query");
        pause_ms(b, 50);
    }
    return K1_EFAIL;
}

static int require_bluetooth(k1_bridge *b) {
    int transport = 0;
    bool usb = false;
    int r = k1_bridge_transport(b, &transport, &usb);
    if (r == K1_ETIMEOUT) return fail(b, K1_EFAIL, "Cannot confirm keyboard transport; no radio update was started");
    if (r) return r;
    if (transport != K1_TRANSPORT_BT)
        return fail(b, K1_EFAIL, "Set the mode switch to BT and keep USB connected (current transport %d)", transport);
    if (!usb) return fail(b, K1_EFAIL, "The keyboard does not detect USB power");
    note(b, K1_LOG_DETAIL, "Confirmed Bluetooth mode with USB power");
    return K1_OK;
}

static int enter_maintenance(k1_bridge *b) {
    uint8_t s[K1_REPORT_SIZE];
    int r = diag_status(b, s);
    if (r) return r == K1_ETIMEOUT ? K1_EFAIL : r;
    if (s[4] != 2) return fail(b, K1_EFAIL, "Keyboard firmware lacks maintenance protocol 2; update the keyboard first");
    b->maintenance_owned = true; /* Cleanup also covers a lost entry acknowledgement. */
    if ((r = k1_bridge_diag(b, 4, (const uint8_t *)"UPDATE", 6, s))) return r == K1_ETIMEOUT ? K1_EFAIL : r;
    pause_ms(b, 1000);
    if ((r = diag_status(b, s))) return r == K1_ETIMEOUT ? K1_EFAIL : r;
    if (s[26] != 1 || s[5] != 0 || s[6] != 0 || s[8] != 0) return fail(b, K1_EFAIL, "Radio maintenance mode did not take ownership");
    note(b, K1_LOG_INFO, "Exclusive radio update mode active");
    return K1_OK;
}

static int exit_maintenance(k1_bridge *b) {
    uint8_t s[K1_REPORT_SIZE];
    int r = k1_bridge_diag(b, 5, (const uint8_t *)"RESUME", 6, s);
    if (r) return r;
    b->maintenance_owned = false;
    note(b, K1_LOG_INFO, "Radio update mode ended; normal operation resumes");
    return K1_OK;
}

/* The bridge can read the last ACK twice. Ignore only the exact previous
 * index and CRC; never advance for it or relax the current CRC check. */
static int accept_block(k1_bridge *b, const uint8_t *r, uint8_t index, uint32_t expected, uint32_t previous, size_t offset,
                        bool *accepted) {
    uint32_t remote = r[12] | (uint32_t)r[13] << 8 | (uint32_t)r[14] << 16 | (uint32_t)r[15] << 24;
    if (r[11] == index) {
        if (remote != expected)
            return fail(b, K1_EFAIL, "Running CRC differs at %lu: device %08lX, expected %08lX", (unsigned long)offset,
                        (unsigned long)remote, (unsigned long)expected);
        *accepted = true;
        return K1_OK;
    }
    if (offset > 0 && r[11] == (uint8_t)(index - 1) && remote == previous) {
        *accepted = false;
        return K1_OK;
    }
    return fail(b, K1_EFAIL, "Unexpected block index at %lu: device %u, expected %u", (unsigned long)offset, r[11], index);
}

static int block_reply(k1_bridge *b, uint8_t index, uint32_t expected, uint32_t previous, size_t offset) {
    uint64_t start = now_ms(b);
    while (remaining(b, start, 1800) > 0) {
        uint8_t r[K1_REPORT_SIZE];
        bool accepted = false;
        int result = reply(b, 0x64, (unsigned)remaining(b, start, 1800), r);
        if (result) return result;
        if ((result = accept_block(b, r, index, expected, previous, offset, &accepted))) return result;
        if (accepted) return K1_OK;
        note(b, K1_LOG_DETAIL, "Ignoring duplicate previous-block ACK at %lu", (unsigned long)offset);
    }
    return fail(b, K1_ETIMEOUT, "No current block ACK at %lu", (unsigned long)offset);
}

static int flash(k1_bridge *b, const uint8_t *fw, size_t length, const char *version) {
    const char *problem = k1_radio_image_check(fw, length, version);
    if (problem) return fail(b, K1_EFAIL, "%s", problem);
    uint8_t r[K1_REPORT_SIZE];
    static const uint8_t encryption[] = {0x62, 0}, start[] = {0x63, 1};
    int result = exchange(b, encryption, sizeof(encryption), false, r); /* Unencrypted image. */
    if (result == K1_OK) result = exchange(b, start, sizeof(start), true, r); /* Indexed transfers. */
    if (result) return result;
    note(b, K1_LOG_INFO, "Transferring %lu bytes", (unsigned long)length);
    uint32_t crc = 0xFFFFFFFFu;
    uint32_t blocks = (uint32_t)((length + 15) / 16), block = 0;
    for (size_t offset = 0; offset < length;) {
        unsigned n = length - offset < 16 ? (unsigned)(length - offset) : 16;
        uint8_t index = (uint8_t)(block + 1), payload[19] = {0x64, 0, index};
        memcpy(payload + 3, fw + offset, n);
        uint32_t expected = k1_crc32_update(crc, fw + offset, n);
        bool accepted = false;
        for (int attempt = 0; attempt < 8; ++attempt) {
            payload[1] = attempt == 0 ? 0 : 1;
            if ((result = command(b, payload, n + 3, true, attempt != 0))) return result;
            result = block_reply(b, index, expected, crc, offset);
            if (result == K1_OK) { accepted = true; break; }
            if (result != K1_ETIMEOUT) return result;
            note(b, K1_LOG_DETAIL, "Retrying block at %lu", (unsigned long)offset);
        }
        if (!accepted) return fail(b, K1_EFAIL, "Block not acknowledged at %lu; activation was not requested", (unsigned long)offset);
        crc = expected;
        offset += n;
        ++block;
        if (b->io->progress && (block % 16 == 0 || offset == length)) b->io->progress(b->io->ctx, block, blocks);
        if (block % 256 == 0 || offset == length)
            note(b, K1_LOG_DETAIL, "Verified %lu/%lu bytes; running CRC %08lX", (unsigned long)offset, (unsigned long)length,
                 (unsigned long)crc);
        /* Let the radio/USB bridge retire the acknowledged transaction. */
        pause_ms(b, 2);
    }
    static const uint8_t verify[9] = {0x65}; /* Unencrypted CRC including trailer is zero. */
    if ((result = command(b, verify, sizeof(verify), false, false)) || (result = reply(b, 0x65, 3000, r)))
        return result == K1_ETIMEOUT ? K1_EFAIL : result;
    if (r[11] != 0) return fail(b, K1_EFAIL, "Final verification rejected: %02X", r[11]);
    note(b, K1_LOG_INFO, "Radio accepted final CRC and image identity");
    static const uint8_t activate[] = {0x66};
    if ((result = command(b, activate, sizeof(activate), false, false)) || (result = reply(b, 0x66, 3000, r)))
        return result == K1_ETIMEOUT ? K1_EFAIL : result;
    note(b, K1_LOG_INFO, "Radio activated; checking running version after reboot");
    pause_ms(b, 3200);
    for (int attempt = 0; attempt < 3; ++attempt) {
        char running[8] = "";
        result = k1_radio_version(b, running);
        if (result == K1_EFAIL) return result;
        if (result == K1_ETIMEOUT) note(b, K1_LOG_DETAIL, "Radio not ready yet; retrying version query");
        if (result == K1_OK && !strcmp(running, version)) {
            note(b, K1_LOG_INFO, "Running radio reports %s", version);
            return K1_OK;
        }
        pause_ms(b, 3200);
    }
    return fail(b, K1_EFAIL, "Activation did not produce running version %s", version);
}

int k1_radio_update(k1_bridge *b, const uint8_t *image, size_t length, const char *version) {
    char running[8];
    int r = k1_bridge_protocol(b);
    if (r == K1_OK) r = require_bluetooth(b);
    if (r == K1_OK) r = enter_maintenance(b);
    if (r == K1_OK) r = k1_radio_version(b, running);
    if (r == K1_OK) r = check_dfu_protocol(b);
    if (r == K1_OK) r = flash(b, image, length, version);
    if (r == K1_OK) r = exit_maintenance(b);
    if (r != K1_OK && b->maintenance_owned) {
        char saved[sizeof(b->error)];
        memcpy(saved, b->error, sizeof(saved));
        if (exit_maintenance(b))
            note(b, K1_LOG_INFO, "Maintenance cleanup failed; the keyboard restores normal operation after 60 s idle or USB unplug");
        memcpy(b->error, saved, sizeof(saved));
    }
    return r == K1_OK ? K1_OK : (r == K1_ETIMEOUT ? K1_EFAIL : r);
}
