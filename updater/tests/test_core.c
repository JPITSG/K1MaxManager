// SPDX-License-Identifier: GPL-2.0-or-later
// Host tests for the updater core against simulated devices: an STM32 DfuSe
// system bootloader and the keyboard's raw HID bridge with an LKBT51 radio.
// The simulators follow the device behavior the firmware and the hardware-
// verified C# updater rely on; they are not physical validation.
#include "k1core.h"
#include "k1_ble.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t rng = 12345;
static uint8_t random_byte(void) { rng = rng * 1103515245u + 12345u; return (uint8_t)(rng >> 16); }
static void quiet_log(void *ctx, int level, const char *message) { (void)ctx; (void)level; (void)message; }

/* ---------------------------------------------------------------------- */
/* Images                                                                  */

static size_t make_keyboard_image(uint8_t *image, size_t body) {
    memset(image, 0, body);
    put32(image, 0x20010000u);
    put32(image + 4, 0x08008000u | 0x1C1);
    for (size_t i = 0x8000; i < body; ++i) image[i] = random_byte();
    static const uint8_t suffix[12] = {0xFF, 0xFF, 0x11, 0xDF, 0x83, 0x04, 0x00, 0x01, 'U', 'F', 'D', 0x10};
    memcpy(image + body, suffix, sizeof(suffix));
    put32(image + body + 12, k1_crc32_update(0xFFFFFFFFu, image, body + 12));
    return body + 16;
}

static size_t make_radio_image(uint8_t *image, size_t length, const char *version) {
    assert(length % 16 == 4);
    for (size_t i = 0; i < length; ++i) image[i] = random_byte();
    image[6] = 0x5D; image[7] = 0x02;
    memcpy(image + 8, "KNLT", 4);
    put32(image + 0x18, (uint32_t)length);
    const size_t offsets[] = {0x16BAC, 0x16E34, 0x16EF9};
    for (int i = 0; i < 3; ++i) memcpy(image + offsets[i], version, 5);
    put32(image + length - 4, k1_crc32_update(0xFFFFFFFFu, image, length - 4)); /* Raw register, as patch_radio.py. */
    return length;
}

static void image_tests(const char *dist_keyboard, const char *dist_radio, const char *radio_version) {
    static const uint8_t abc[] = "abc";
    uint8_t digest[32];
    char hex[65];
    k1_sha256(abc, 3, digest); k1_hex(digest, 32, hex);
    assert(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    k1_sha256(abc, 0, digest); k1_hex(digest, 32, hex);
    assert(!strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    static const char two_blocks[] = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    k1_sha256((const uint8_t *)two_blocks, strlen(two_blocks), digest); k1_hex(digest, 32, hex);
    assert(!strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    uint8_t *million = malloc(1000000); assert(million); memset(million, 'a', 1000000);
    k1_sha256(million, 1000000, digest); k1_hex(digest, 32, hex); free(million);
    assert(!strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    static const uint8_t check[] = "123456789";
    assert((k1_crc32_update(0xFFFFFFFFu, check, 9) ^ 0xFFFFFFFFu) == 0xCBF43926u);

    k1_version v, w;
    char text[12];
    assert(k1_version_parse("0.0.1", &v) && v.major == 0 && v.minor == 0 && v.patch == 1);
    assert(k1_version_parse("v12.3.4", &v) && v.major == 12 && v.minor == 3 && v.patch == 4);
    assert(!k1_version_parse("1.2", &v) && !k1_version_parse("1.2.3.4", &v) && !k1_version_parse("100.0.0", &v));
    assert(!k1_version_parse("1..2", &v) && !k1_version_parse("", &v) && !k1_version_parse(NULL, &v));
    assert(k1_version_from_bcd(0x0001, &v) && v.major == 0 && v.minor == 0 && v.patch == 1);
    assert(k1_version_from_bcd(0x0100, &v) && v.major == 1 && v.minor == 0 && v.patch == 0);
    assert(k1_version_from_bcd(0x1234, &v) && v.major == 12 && v.minor == 3 && v.patch == 4);
    assert(!k1_version_from_bcd(0x00A0, &v));
    k1_version_parse("0.2.8", &v); k1_version_parse("0.2.10", &w);
    assert(k1_version_compare(v, w) < 0 && k1_version_compare(w, v) > 0 && k1_version_compare(v, v) == 0);
    k1_version_format(w, text); assert(!strcmp(text, "0.2.10"));

    static uint8_t image[200000];
    size_t length = make_keyboard_image(image, 98172), body = 0;
    assert(!k1_keyboard_image_check(image, length, &body) && body == 98172);
    image[5000] ^= 1; assert(k1_keyboard_image_check(image, length, NULL)); image[5000] ^= 1;
    image[length - 12] = 0x84; assert(k1_keyboard_image_check(image, length, NULL)); /* Wrong suffix vendor. */
    length = make_radio_image(image, 0x18394, "0.2.8");
    assert(!k1_radio_image_check(image, length, "0.2.8") && k1_radio_image_check(image, length, "0.2.7"));
    image[100] ^= 1; assert(k1_radio_image_check(image, length, "0.2.8")); image[100] ^= 1;
    assert(k1_radio_image_check(image, length - 16, "0.2.8"));

    /* The actual build products, when they have been built. */
    FILE *file = dist_keyboard ? fopen(dist_keyboard, "rb") : NULL;
    if (file) {
        length = fread(image, 1, sizeof(image), file); fclose(file);
        assert(!k1_keyboard_image_check(image, length, &body) && body == length - 16);
        k1_dfu_target target = {.descriptor = {0, 4, 2048, 0x011A}};
        assert(k1_dfuse_parse_layout("@Internal Flash  /0x08000000/04*016Kg,01*064Kg,01*128Kg", &target.layout));
        assert(!k1_dfuse_plan_check(&target, image, body, true)); /* No code in the settings sector. */
        assert(!memcmp(image+0x3F00, "K1BOOT4", 8));
        // Repair the outer CRC after each mutation to exercise both inner hashes.
        const unsigned positions[] = {64, 0x3F20, 0x3FE0, 0x8004, 0x8800};
        for (unsigned i=0;i<sizeof(positions)/sizeof(positions[0]);++i) {
            unsigned off=positions[i];
            image[off]^=1;
            put32(image+length-4,k1_crc32_update(UINT32_MAX,image,length-4));
            assert(k1_keyboard_image_check(image,length,NULL));
            image[off]^=1;
        }
    }
    file = dist_radio ? fopen(dist_radio, "rb") : NULL;
    if (file) {
        length = fread(image, 1, sizeof(image), file); fclose(file);
        assert(!k1_radio_image_check(image, length, radio_version));
    }
    puts("images: SHA-256/CRC vectors, versions/BCD, keyboard suffix and radio header checks: PASS");
}

/* ---------------------------------------------------------------------- */
/* STM32 DfuSe system bootloader simulator                                 */

#define FLASH_SIZE (256 * 1024)
enum { S_IDLE = 2, S_DNSYNC = 3, S_DNBUSY = 4, S_DNIDLE = 5, S_MANIFEST_SYNC = 6, S_MANIFEST = 7, S_UPIDLE = 9, S_ERROR = 10 };
enum { OP_NONE, OP_ADDRESS, OP_ERASE, OP_WRITE };

typedef struct {
    uint8_t flash[FLASH_SIZE];
    uint8_t state, status;
    uint32_t pointer;
    int op;
    uint32_t op_address;
    uint8_t op_data[2048];
    uint16_t op_length;
    bool reset;
    unsigned erases, writes, sleeps, status_failures, fail_write_at, corrupt_after;
    unsigned last_stage_done[3], last_stage_total[3];
    k1_dfuse_layout layout;
} dfu_sim;

static int sector_of(dfu_sim *d, uint32_t address) {
    for (unsigned i = 0; i < d->layout.count; ++i)
        if (address >= d->layout.sectors[i].start && address - d->layout.sectors[i].start < d->layout.sectors[i].size) return (int)i;
    return -1;
}

static void sim_error(dfu_sim *d, uint8_t status) { d->state = S_ERROR; d->status = status; }

static void execute(dfu_sim *d) {
    uint32_t offset = d->op_address - 0x08000000u;
    switch (d->op) {
        case OP_ADDRESS:
            if (sector_of(d, d->op_address) < 0) { sim_error(d, 8); return; }
            d->pointer = d->op_address;
            break;
        case OP_ERASE: {
            int s = sector_of(d, d->op_address);
            if (s < 0) { sim_error(d, 8); return; }
            memset(d->flash + (d->layout.sectors[s].start - 0x08000000u), 0xFF, d->layout.sectors[s].size);
            ++d->erases;
            break;
        }
        case OP_WRITE:
            if (offset + d->op_length > FLASH_SIZE) { sim_error(d, 8); return; }
            if (++d->writes == d->fail_write_at) { sim_error(d, 3); return; }
            for (unsigned i = 0; i < d->op_length; ++i) {
                if (d->flash[offset + i] != 0xFF) { sim_error(d, 6); return; } /* errPROG: not erased. */
                d->flash[offset + i] = d->op_data[i];
            }
            if (d->writes == d->corrupt_after) d->flash[offset] ^= 0x40;
            break;
    }
    d->op = OP_NONE;
}

static int dfu_control(void *ctx, uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint8_t *data, uint16_t length) {
    dfu_sim *d = ctx;
    assert(index == 0);
    if (d->reset) return -1; /* The bootloader has left; the device is gone. */
    switch (request) {
        case 3: /* GETSTATUS */
            assert(type == 0xA1 && length == 6);
            if (d->status_failures) { --d->status_failures; return -1; }
            if (d->state == S_DNSYNC) { d->state = S_DNBUSY; execute(d); }
            else if (d->state == S_DNBUSY) d->state = S_DNIDLE;
            else if (d->state == S_MANIFEST_SYNC) { d->state = S_MANIFEST; d->reset = true; }
            data[0] = d->status;
            data[1] = d->state == S_DNBUSY ? 25 : 0; data[2] = 0; data[3] = 0;
            data[4] = d->state; data[5] = 0;
            return 6;
        case 1: /* DNLOAD */
            assert(type == 0x21);
            if (d->state != S_IDLE && d->state != S_DNIDLE) { sim_error(d, 15); return -1; }
            if (value == 0) {
                if (length == 5 && (data[0] == 0x21 || data[0] == 0x41)) {
                    d->op = data[0] == 0x21 ? OP_ADDRESS : OP_ERASE;
                    d->op_address = le32(data + 1);
                } else { sim_error(d, 15); return -1; }
            } else if (value >= 2) {
                if (!length) { d->state = S_MANIFEST_SYNC; return 0; }
                assert(length <= 2048);
                d->op = OP_WRITE;
                d->op_address = d->pointer + (uint32_t)(value - 2) * 2048;
                memcpy(d->op_data, data, length);
                d->op_length = length;
            } else { sim_error(d, 15); return -1; }
            d->state = S_DNSYNC;
            return length;
        case 2: { /* UPLOAD */
            assert(type == 0xA1 && value >= 2 && length <= 2048);
            if (d->state != S_IDLE && d->state != S_UPIDLE) { sim_error(d, 15); return -1; }
            uint32_t address = d->pointer + (uint32_t)(value - 2) * 2048 - 0x08000000u;
            assert(address + length <= FLASH_SIZE);
            memcpy(data, d->flash + address, length);
            d->state = S_UPIDLE;
            return length;
        }
        case 4: /* CLRSTATUS */
            if (d->state == S_ERROR) { d->state = S_IDLE; d->status = 0; }
            return 0;
        case 6: /* ABORT */
            if (d->state == S_DNIDLE || d->state == S_UPIDLE || d->state == S_IDLE) d->state = S_IDLE;
            return 0;
    }
    assert(!"unexpected DFU request");
    return -1;
}

static void dfu_sleep(void *ctx, unsigned ms) { ((dfu_sim *)ctx)->sleeps += ms; }
static void dfu_progress(void *ctx, int stage, uint32_t done, uint32_t total) {
    dfu_sim *d = ctx;
    assert(stage >= 0 && stage < 3 && done <= total);
    d->last_stage_done[stage] = done;
    d->last_stage_total[stage] = total;
}

static const char *F401_LAYOUT = "@Internal Flash  /0x08000000/04*016Kg,01*064Kg,01*128Kg";

static void dfu_reset(dfu_sim *d) {
    memset(d, 0, sizeof(*d));
    for (size_t i = 0; i < FLASH_SIZE; ++i) d->flash[i] = (uint8_t)(0x5A ^ (i >> 9));
    memset(d->flash + 0x4000, 0xC3, 0x4000); /* Existing settings. */
    d->state = S_IDLE;
    assert(k1_dfuse_parse_layout(F401_LAYOUT, &d->layout));
}

static int dfu_run(dfu_sim *d, const uint8_t *image, size_t length, bool keep, char *error) {
    k1_dfu_io io = {d, dfu_control, dfu_sleep, quiet_log, dfu_progress};
    k1_dfu_target target = {{0, 4, 2048, 0x011A}, d->layout};
    return k1_dfuse_flash(&io, &target, image, length, keep, error, 200);
}

static void dfu_tests(void) {
    static dfu_sim d;
    static uint8_t image[200000];
    char error[200];
    size_t body = make_keyboard_image(image, 98172) - 16;

    /* Layout and descriptor parsing. */
    k1_dfuse_layout layout;
    assert(k1_dfuse_parse_layout(F401_LAYOUT, &layout) && !strcmp(layout.name, "Internal Flash"));
    assert(layout.count == 6 && layout.sectors[1].start == 0x08004000u && layout.sectors[1].size == 0x4000 &&
           layout.sectors[4].start == 0x08010000u && layout.sectors[5].size == 0x20000 && layout.sectors[5].flags == 7);
    assert(k1_dfuse_parse_layout("@Option Bytes  /0x1FFFC000/01*016 e", &layout) && layout.count == 1 &&
           layout.sectors[0].size == 16 && layout.sectors[0].flags == 5);
    assert(!k1_dfuse_parse_layout("Internal Flash/0x08000000/04*016Kg", &layout));
    assert(!k1_dfuse_parse_layout("@Internal Flash/08000000/04*016Kg", &layout));
    assert(!k1_dfuse_parse_layout("@Internal Flash/0x08000000/04*016Kz", &layout));
    assert(!k1_dfuse_parse_layout("@Internal Flash/0x08000000/99*128Kg", &layout));
    /* STM32F401 system bootloader: four alternates, functional descriptor last. */
    static const uint8_t config[] = {
        9, 2, 54, 0, 1, 1, 0, 0xC0, 0x32,
        9, 4, 0, 0, 0, 0xFE, 1, 2, 4,
        9, 4, 0, 1, 0, 0xFE, 1, 2, 5,
        9, 4, 0, 2, 0, 0xFE, 1, 2, 6,
        9, 4, 0, 3, 0, 0xFE, 1, 2, 7,
        9, 0x21, 0x0B, 0xFF, 0, 0x00, 0x08, 0x1A, 0x01,
    };
    k1_dfu_descriptor descriptor;
    assert(k1_dfu_parse_config(config, sizeof(config), &descriptor));
    assert(descriptor.interface_number == 0 && descriptor.string_index == 4 && descriptor.transfer_size == 2048 &&
           descriptor.dfu_version == 0x011A);
    uint8_t runtime[sizeof(config)];
    memcpy(runtime, config, sizeof(config));
    for (int i = 0; i < 4; ++i) runtime[9 + i * 9 + 7] = 1; /* Runtime protocol, not DFU mode. */
    assert(!k1_dfu_parse_config(runtime, sizeof(runtime), &descriptor));
    assert(!k1_dfu_parse_config(config, sizeof(config) - 9, &descriptor)); /* No functional descriptor. */
    uint8_t broken[sizeof(config)];
    memcpy(broken, config, sizeof(config)); broken[9] = 60; /* Overruns the buffer. */
    assert(!k1_dfu_parse_config(broken, sizeof(broken), &descriptor));

    /* Settings kept: sector 1 untouched; everything written is read back. */
    dfu_reset(&d);
    uint8_t before_tail[0x20000];
    memcpy(before_tail, d.flash + 0x20000, sizeof(before_tail));
    assert(dfu_run(&d, image, body, true, error) == K1_OK);
    assert(d.reset && d.erases == 4);
    assert(!memcmp(d.flash, image, 0x4000) && !memcmp(d.flash + 0x8000, image + 0x8000, body - 0x8000));
    for (size_t i = 0x4000; i < 0x8000; ++i) assert(d.flash[i] == 0xC3);
    for (size_t i = body; i < 0x20000; ++i) assert(d.flash[i] == 0xFF); /* Rest of the last erased sector. */
    assert(!memcmp(d.flash + 0x20000, before_tail, sizeof(before_tail))); /* Unused 128 KiB sector. */
    assert(d.last_stage_done[0] == 3 && d.last_stage_done[1] == body - 0x4000 && d.last_stage_done[2] == body - 0x4000);
    assert(d.last_stage_total[1] == d.last_stage_done[1] && d.last_stage_total[2] == d.last_stage_done[2]);
    assert(d.sleeps > 0);

    // A repeat installation must leave an identical loader intact.
    dfu_reset(&d);
    memcpy(d.flash, image, 0x4000);
    assert(dfu_run(&d, image, body, true, error)==K1_OK && d.erases==3);
    assert(d.last_stage_done[1]==body-0x8000 && d.last_stage_done[2]==body-0x4000);
    assert(!memcmp(d.flash,image,0x4000));
    /* Settings reset: sector 1 erased and verified blank, never written. */
    dfu_reset(&d);
    assert(dfu_run(&d, image, body, false, error) == K1_OK && d.erases == 5);
    for (size_t i = 0x4000; i < 0x8000; ++i) assert(d.flash[i] == 0xFF);
    assert(d.last_stage_done[2] == body - 0x4000 + 0x4000);

    /* Recovery from a left-over error state and transient status failures. */
    dfu_reset(&d); d.state = S_ERROR; d.status = 10;
    assert(dfu_run(&d, image, body, true, error) == K1_OK);
    dfu_reset(&d); d.status_failures = 3;
    assert(dfu_run(&d, image, body, true, error) == K1_OK);

    /* A programming error stops before verify/leave and reports the address. */
    dfu_reset(&d); d.fail_write_at = 1; /* Application must come first. */
    assert(dfu_run(&d, image, body, true, error) == K1_EFAIL && !d.reset);
    assert(strstr(error, "Write 0x08008000 failed: errWRITE"));
    /* A bad cell is caught by read-back. */
    dfu_reset(&d); d.corrupt_after = 12;
    assert(dfu_run(&d, image, body, true, error) == K1_EFAIL && !d.reset && strstr(error, "Verify mismatch at 0x"));

    assert(d.erases == 3 && d.flash[0] == 0x5A);
    /* Any interrupted chunk in the loader must leave the reset vector blank.
     * Earlier interruptions keep the previous first sector byte-for-byte. */
    unsigned app_chunks = (body - 0x8000 + 2047)/2048;
    for (unsigned cut = 1; cut <= app_chunks+9; ++cut) {
        dfu_reset(&d); d.fail_write_at = cut;
        assert(dfu_run(&d, image, body, true, error) == K1_EFAIL && !d.reset);
        for (unsigned i=0; i<(cut <= app_chunks ? 0x4000u : 8u); ++i)
            assert(d.flash[i] == (cut <= app_chunks ? (uint8_t)(0x5A ^ (i>>9)) : 0xFF));
        for (unsigned i=0x4000; i<0x8000; ++i) assert(d.flash[i]==0xC3);
        assert(!memcmp(d.flash+0x20000, before_tail, sizeof(before_tail)));
    }
    dfu_reset(&d); d.corrupt_after = app_chunks+1;
    assert(dfu_run(&d, image, body, true, error)==K1_EFAIL && !d.reset);
    for (unsigned i=0;i<8;++i) assert(d.flash[i]==0xFF);

    /* Plan refusals never touch the device. */
    k1_dfu_target target = {.descriptor = {0, 4, 2048, 0x011A}};
    assert(k1_dfuse_parse_layout(F401_LAYOUT, &target.layout) && !k1_dfuse_plan_check(&target, image, body, true));
    target.descriptor.dfu_version = 0x0110;
    assert(strstr(k1_dfuse_plan_check(&target, image, body, true), "DfuSe"));
    target.descriptor.dfu_version = 0x011A;
    assert(k1_dfuse_parse_layout("@Internal Flash  /0x08008000/04*016Kg,01*064Kg,01*128Kg", &target.layout));
    assert(k1_dfuse_plan_check(&target, image, body, true));
    assert(k1_dfuse_parse_layout("@Internal Flash  /0x08000000/02*032Kg,01*064Kg", &target.layout));
    assert(strstr(k1_dfuse_plan_check(&target, image, body, true), "settings sector"));
    assert(k1_dfuse_parse_layout("@Internal Flash  /0x08000000/04*016Kg,01*016Kg", &target.layout));
    assert(strstr(k1_dfuse_plan_check(&target, image, body, true), "larger"));
    assert(k1_dfuse_parse_layout("@Internal Flash  /0x08000000/01*016Ka,03*016Kg,01*064Kg,01*128Kg", &target.layout));
    assert(strstr(k1_dfuse_plan_check(&target, image, body, true), "read-only"));
    assert(k1_dfuse_parse_layout(F401_LAYOUT, &target.layout));
    image[0x5000] = 1;
    assert(strstr(k1_dfuse_plan_check(&target, image, body, true), "settings sector"));
    dfu_reset(&d);
    assert(dfu_run(&d, image, body, true, error) == K1_EFAIL && d.erases == 0 && d.writes == 0);
    image[0x5000] = 0;
    puts("DfuSe: layout/descriptor parsing, kept/erased settings, read-back, error recovery and refusals: PASS");
}

/* ---------------------------------------------------------------------- */
/* Keyboard raw HID bridge and LKBT51 radio simulator                      */

typedef struct {
    uint64_t now;
    uint8_t queue[64][K1_REPORT_SIZE];
    unsigned head, count;
    /* Keyboard MCU. */
    int transport, usb_pin, diag_protocol;
    char boot_slot;
    bool diag_supported, maintenance, cs_high;
    unsigned resumes, updates, cs_lows, maintenance_ready_errors;
    /* Radio. */
    char version[6];
    bool dfu, verified;
    uint8_t expected, last_sequence;
    uint32_t crc;
    uint8_t received[0x20000];
    size_t received_length, image_length;
    uint64_t rebooting_until;
    unsigned drop_query_60, drop_block_reply, drop_block_once_at, duplicate_at, dead_after_block, retries_same_sequence;
    unsigned blocks_seen;
    int last_index;
    uint8_t mailbox[20];
    unsigned observed, observation_fault;
} radio_sim;

static void push(radio_sim *r, const uint8_t *report) {
    assert(r->count < 64);
    memcpy(r->queue[(r->head + r->count++) % 64], report, K1_REPORT_SIZE);
}

static void factory_send(radio_sim *r, const uint8_t *payload, unsigned length) {
    /* Firmware factory_test_send(): AB payload ... sum(1..28) in 30/31. */
    uint8_t report[K1_REPORT_SIZE] = {0, 0xAB};
    memcpy(report + 2, payload, length);
    unsigned sum = 0;
    for (int i = 2; i <= 29; ++i) sum += report[i];
    report[31] = (uint8_t)sum; report[32] = (uint8_t)(sum >> 8);
    push(r, report);
}

static void ota_send(radio_sim *r, uint8_t sequence, const uint8_t *data, uint8_t length) {
    /* Firmware lkbt51_dfu_tx(): 03 AA 57 len ~len sn A3 data[0..24], then 03 data[25..]. */
    uint8_t report[K1_REPORT_SIZE] = {0, 0x03, 0xAA, 0x57, length, (uint8_t)~length, sequence, 0xA3};
    memcpy(report + 8, data, length > 25 ? 25 : length);
    push(r, report);
    if (length > 25) {
        uint8_t next[K1_REPORT_SIZE] = {0, 0x03};
        memcpy(next + 2, data + 25, (size_t)(length - 25));
        push(r, next);
    }
}

static uint8_t first_bridge_frame[32];
static bool capture_bridge_frame;

static void radio_command(radio_sim *r, const uint8_t *raw) {
    if (capture_bridge_frame) { memcpy(first_bridge_frame, raw, 32); capture_bridge_frame = false; }
    assert(raw[1] == 0x55 || raw[1] == 0x56);
    uint8_t length = (uint8_t)(raw[2] - 2), sequence = raw[4];
    assert(raw[3] == (uint8_t)~raw[2] && length >= 1 && length <= 25);
    const uint8_t *payload = raw + 5;
    unsigned sum = 0;
    for (unsigned i = 0; i < length; ++i) sum += payload[i];
    assert(raw[5 + length] == (uint8_t)sum && raw[6 + length] == (uint8_t)(sum >> 8));
    if (r->now < r->rebooting_until) return;
    uint8_t data[40] = {sequence, payload[0], 0};
    switch (payload[0]) {
        case 0x6D:
            assert(length == 1 && raw[1] == 0x55 && !r->maintenance);
            for (int i=8; i<32; ++i) assert(!raw[i]); // No BLE data in outgoing USB traffic.
            ++r->observed;
            if (r->observation_fault == 1) return;
            data[0] = 217; // SPI request ID belongs to the keyboard.
            data[3] = 20;
            memcpy(data+4, r->mailbox, 20);
            if (r->observation_fault == 2 || (r->observation_fault == 4 && r->observed == 1)) data[23] ^= 1;
            ota_send(r, 33, data, r->observation_fault == 3 ? 23 : 24);
            return;
        case 0x60:
            if (r->drop_query_60) { --r->drop_query_60; return; }
            memcpy(data + 3, "KCH_KB1", 7);
            memcpy(data + 15, r->version, 5);
            ota_send(r, sequence, data, 40);
            return;
        case 0x61: data[3] = data[4] = data[5] = 1; ota_send(r, sequence, data, 6); return;
        case 0x62: assert(length == 2 && payload[1] == 0); ota_send(r, sequence, data, 3); return;
        case 0x63:
            assert(length == 2 && payload[1] == 1 && raw[1] == 0x56);
            r->dfu = true; r->expected = 1; r->crc = 0xFFFFFFFFu; r->received_length = 0; r->last_index = -1;
            ota_send(r, sequence, data, 3);
            return;
        case 0x64: {
            assert(r->dfu && raw[1] == 0x56 && length >= 4);
            uint8_t index = payload[2];
            unsigned n = length - 3u;
            if (payload[1]) { /* Retries keep their transaction identity. */
                assert(index == r->last_index && sequence == r->last_sequence);
                ++r->retries_same_sequence;
            } else {
                assert(index != r->last_index);
            }
            r->last_index = index;
            r->last_sequence = sequence;
            if (r->dead_after_block && r->blocks_seen >= r->dead_after_block) return;
            if (index == r->expected) {
                uint32_t previous = r->crc;
                memcpy(r->received + r->received_length, payload + 3, n);
                r->received_length += n;
                r->crc = k1_crc32_update(r->crc, payload + 3, n);
                ++r->expected;
                ++r->blocks_seen;
                if (r->drop_block_once_at && r->blocks_seen == r->drop_block_once_at) { r->drop_block_reply = 1; }
                if (r->duplicate_at && r->blocks_seen == r->duplicate_at) {
                    uint8_t old[8] = {sequence, 0x64, 0, (uint8_t)(index - 1)};
                    put32(old + 4, previous);
                    ota_send(r, sequence, old, 8);
                }
            } else {
                assert(index == (uint8_t)(r->expected - 1)); /* Retry of an acknowledged block. */
            }
            if (r->drop_block_reply) { --r->drop_block_reply; return; }
            data[3] = index;
            put32(data + 4, r->crc);
            ota_send(r, sequence, data, 8);
            return;
        }
        case 0x65:
            r->verified = r->crc == 0 && r->received_length == r->image_length;
            data[3] = r->verified ? 0 : 1;
            ota_send(r, sequence, data, 4);
            return;
        case 0x66:
            ota_send(r, sequence, data, 3);
            if (r->verified) memcpy(r->version, r->received + 0x16E34, 5);
            r->dfu = false;
            r->rebooting_until = r->now + 4000;
            return;
    }
    assert(!"unexpected radio command");
}

static int sim_write(void *ctx, const uint8_t *report, unsigned length) {
    radio_sim *r = ctx;
    assert(length == K1_REPORT_SIZE && report[0] == 0);
    const uint8_t *raw = report + 1;
    if (raw[0] == 0xA0) {
        uint8_t reply[K1_REPORT_SIZE];
        memcpy(reply, report, sizeof(reply));
        reply[2] = 2;
        push(r, reply);
    } else if (raw[0] == 0xAB) {
        unsigned sum = 0;
        for (int i = 1; i <= 28; ++i) sum += raw[i];
        assert(raw[30] == (uint8_t)sum && raw[31] == (uint8_t)(sum >> 8));
        if (raw[1] == 4) {
            assert(raw[2] == 0xA2 && raw[3] <= 1);
            r->cs_high = raw[3];
            if (!raw[3]) ++r->cs_lows;
        } else if (raw[1] == 5) {
            uint8_t payload[3] = {5, (uint8_t)r->transport, (uint8_t)r->usb_pin};
            factory_send(r, payload, 3);
        } else if (raw[1] == 10 && r->diag_supported) {
            uint8_t reply[29] = {10, raw[2]};
            if (raw[2] == 0) {
                reply[2] = (uint8_t)r->diag_protocol;
                reply[3] = !r->maintenance; /* READY negotiated outside maintenance. */
                reply[6] = r->maintenance && r->maintenance_ready_errors ? 1 : 0;
                reply[24] = r->maintenance;
                if (r->boot_slot) { reply[26]='B'; reply[27]=(uint8_t)r->boot_slot; }
                factory_send(r, reply, 28);
            } else if (raw[2] == 4) {
                assert(!memcmp(raw + 3, "UPDATE", 6));
                r->maintenance = true; ++r->updates;
                factory_send(r, reply, 2);
            } else if (raw[2] == 5) {
                assert(!memcmp(raw + 3, "RESUME", 6));
                r->maintenance = false; ++r->resumes;
                factory_send(r, reply, 2);
            }
        }
    } else if (raw[0] == 0xAA) {
        radio_command(r, raw);
    } else {
        assert(!"unexpected raw HID request");
    }
    return K1_REPORT_SIZE;
}

static int sim_read(void *ctx, uint8_t *report, unsigned capacity, int timeout) {
    radio_sim *r = ctx;
    assert(capacity == K1_REPORT_SIZE && timeout >= 0);
    if (!r->count) {
        r->now += (unsigned)timeout;
        return 0;
    }
    memcpy(report, r->queue[r->head], K1_REPORT_SIZE);
    r->head = (r->head + 1) % 64;
    --r->count;
    r->now += 1;
    return K1_REPORT_SIZE;
}

static void sim_sleep(void *ctx, unsigned ms) { ((radio_sim *)ctx)->now += ms; }
static uint64_t sim_now(void *ctx) { return ((radio_sim *)ctx)->now; }
static uint32_t last_done, last_total;
static void sim_progress(void *ctx, uint32_t done, uint32_t total) { (void)ctx; last_done = done; last_total = total; }

static radio_sim *radio_reset(void) {
    static radio_sim r;
    memset(&r, 0, sizeof(r));
    r.now = 1000; r.transport = 2; r.usb_pin = 0; r.diag_protocol = 2; r.diag_supported = true; r.cs_high = true;
    memcpy(r.version, "0.2.7", 6);
    return &r;
}

typedef struct {
    radio_sim *radio;
    k1_bridge bridge;
    int writes, reads;
    int lose_write, fail_write, disconnect, short_read, conflict;
    uint8_t captured[3][20];
    unsigned sizes[3];
} ble_sim;

static int ble_read(void *ctx, uint8_t *out) {
    ble_sim *s = ctx;
    int n = ++s->reads;
    if (s->disconnect && n >= s->disconnect) return -1;
    if (s->conflict == n) s->radio->mailbox[19] ^= 0x80;
    memcpy(out, s->radio->mailbox, 20);
    return s->short_read == n ? 19 : 20;
}

static bool ble_write(void *ctx, const uint8_t *frame, unsigned length) {
    ble_sim *s = ctx;
    assert(s->writes < 3 && (length == 4 || length == 20));
    s->sizes[s->writes] = length;
    memcpy(s->captured[s->writes++], frame, length);
    if (s->lose_write != s->writes) memcpy(s->radio->mailbox, frame, length);
    return s->writes != s->fail_write;
}

static void ble_sleep(void *ctx, unsigned ms) { ((ble_sim *)ctx)->radio->now += ms; }
static bool ble_observe(void *ctx, const uint8_t *expected) {
    return k1_bridge_check_ble(&((ble_sim *)ctx)->bridge, expected) == K1_OK;
}

static void ble_log(void *ctx, int level, const char *message) {
    (void)ctx; (void)level;
    assert(!strstr(message, "00 01 02 03 04 05 06 07"));
    assert(!strstr(message, "RX 00 03 AA 57"));
}

static k1_ble_result ble_run(ble_sim *s, bool usb) {
    const uint8_t nonce[K1_BLE_NONCE] = {0, 0xAA, 0xFF, 3, 5, 6, 9, 0x57, 0, 0xB2};
    k1_hid_io hid = {s->radio, sim_write, sim_read, sim_sleep, sim_now, ble_log, sim_progress};
    k1_bridge_init(&s->bridge, &hid);
    k1_ble_io io = {s, ble_read, ble_write, ble_sleep, ble_log, usb ? ble_observe : NULL};
    k1_ble_result out = k1_ble_test(&io, nonce);
    assert(!s->radio->updates && !s->radio->dfu && !s->radio->resumes && !s->radio->cs_lows);
    assert(!s->radio->blocks_seen && !s->radio->maintenance && !s->radio->verified);
    return out;
}

static void ble_tests(void) {
    const uint8_t id[] = {2,0x34,0x34,0x10,0x0A,2,2}, model[] = "Keychron K1 Max", rev[] = "0.2.8";
    assert(k1_ble_identity(id,7,model,15,rev,5) && k1_ble_identity(id,7,model,16,rev,5));
    assert(!k1_ble_identity(id,6,model,15,rev,5) && !k1_ble_identity(id,7,model,14,rev,5));
    assert(k1_ble_identity(id,7,model,16,(const uint8_t *)"0.2.9",5));
    assert(k1_ble_identity(id,7,model,16,(const uint8_t *)"0.3.0",5));
    assert(k1_ble_identity(id,7,model,16,(const uint8_t *)"0.3.1",5));
    assert(k1_ble_identity(id,7,model,16,(const uint8_t *)"0.3.2",5));
    assert(!k1_ble_identity(id,7,model,16,(const uint8_t *)"0.3.3",5));
    for (int i=0; i<5; ++i) {
        uint8_t wrong[7]; memcpy(wrong,id,7); wrong[i] ^= 1;
        assert(!k1_ble_identity(wrong,7,model,15,rev,5));
    }

    // Cold boot populates handle 30 with a flash model and a 16-byte UID.
    uint8_t initial[20] = {0x5E, 0x32, 0x14, 0};
    for (unsigned i=4; i<20; ++i) initial[i] = (uint8_t)(i-4);
    ble_sim s = {.radio=radio_reset()};
    k1_ble_result out;
    const uint32_t ids[] = {0x13325E,0x14325E,0x1060C8,0x1360C8,0x1460C8,0x11460C8,0x134051,0x136085,0x1360EB};
    for (unsigned i=0; i<sizeof(ids)/sizeof(ids[0]); ++i) {
        put32(initial,ids[i]);
        for (int usb=0; usb<=1; ++usb) {
            s=(ble_sim){.radio=radio_reset()};
            memcpy(s.radio->mailbox,initial,20);
            out=ble_run(&s,usb);
            assert(!out.error && out.rounds==2 && out.restored && out.observations==(usb ? 2u : 0u));
            assert(s.writes==3 && s.sizes[0]==4 && s.sizes[1]==4 && s.sizes[2]==4);
            assert(memcmp(s.captured[0],s.captured[1],4) && !memcmp(s.captured[2],initial,4));
            assert(!memcmp(s.radio->mailbox,initial,20));
        }
    }
    // A changed identity or a short recheck must stop before any writes.
    s=(ble_sim){.radio=radio_reset(),.conflict=2};
    memcpy(s.radio->mailbox,initial,20);
    out=ble_run(&s,true);
    assert(out.error && !s.writes && !s.radio->observed);
    s=(ble_sim){.radio=radio_reset(),.short_read=2};
    memcpy(s.radio->mailbox,initial,20);
    out=ble_run(&s,false);
    assert(out.error && !s.writes);
    // Changed tail during a test belongs to another writer. No cleanup write.
    s=(ble_sim){.radio=radio_reset(),.conflict=3};
    memcpy(s.radio->mailbox,initial,20);
    out=ble_run(&s,true);
    assert(out.error && !out.restored && s.writes==1 && s.sizes[0]==4);
    s=(ble_sim){.radio=radio_reset(),.fail_write=2};
    memcpy(s.radio->mailbox,initial,20);
    out=ble_run(&s,true);
    assert(out.error && out.restored && s.writes==3 && s.sizes[2]==4 && !memcmp(s.radio->mailbox,initial,20));
    s=(ble_sim){.radio=radio_reset()};
    memcpy(s.radio->mailbox,initial,20);
    s.radio->mailbox[0]^=1; // Unlisted flash model.
    out=ble_run(&s,true);
    assert(out.error && !out.write_attempted && !s.writes);

    s=(ble_sim){.radio=radio_reset()};
    out = ble_run(&s, true);
    assert(!out.error && out.rounds==2 && out.restored && out.observations==2);
    assert(s.writes==3 && s.radio->observed==2 && memcmp(s.captured[0],s.captured[1],20));
    assert(!memcmp(s.captured[2], (uint8_t[20]){0},20));
    for (int i=0; i<2; ++i) {
        uint8_t *frame=s.captured[i];
        assert(!memcmp(frame, "K1\x01\x01",4) && frame[4]==i+1 && !frame[5]);
        assert(le32(frame+16)==~k1_crc32_update(UINT32_MAX,frame,16));
    }
    // A previous interrupted run is recognized, but cannot count as a new reply.
    uint8_t saved[20]; memcpy(saved,s.captured[0],20);
    s=(ble_sim){.radio=radio_reset()};
    memcpy(s.radio->mailbox,saved,20);
    out=ble_run(&s,false);
    assert(!out.error && out.rounds==2 && !out.observations && !s.radio->observed);
    assert(memcmp(s.captured[0],saved,20) && !memcmp(s.radio->mailbox,saved,20));
    s.radio->mailbox[17]^=1;
    out=ble_run(&s,false);
    assert(out.error && !out.write_attempted && s.writes==3);
    s=(ble_sim){.radio=radio_reset(),.short_read=1};
    out=ble_run(&s,true);
    assert(out.error && !s.writes);
    s=(ble_sim){.radio=radio_reset(),.lose_write=2};
    out=ble_run(&s,true);
    assert(out.error && out.rounds==1 && out.restored && s.reads<=10);
    s=(ble_sim){.radio=radio_reset(),.fail_write=1};
    out=ble_run(&s,true);
    assert(out.error && !out.rounds && out.restored && s.writes==2);
    s=(ble_sim){.radio=radio_reset(),.disconnect=3};
    out=ble_run(&s,true);
    assert(out.error && !out.restored && out.rounds==1);
    s=(ble_sim){.radio=radio_reset(),.lose_write=3};
    out=ble_run(&s,true);
    assert(out.error && !out.restored && out.rounds==2);
    s=(ble_sim){.radio=radio_reset(),.conflict=2};
    out=ble_run(&s,true);
    assert(out.error && !out.restored && s.writes==1 && !out.rounds);
    for (unsigned kind=1;kind<=4;++kind) {
        s=(ble_sim){.radio=radio_reset()};
        s.radio->observation_fault=kind;
        out=ble_run(&s,true);
        assert(!out.error && out.restored && out.rounds==2);
        if (kind==4) assert(out.observations==2 && s.radio->observed==3);
        else assert(!out.observations && s.radio->observed<=6);
    }
    puts("Bluetooth: identity, fresh reads, conflicts, restoration, independent USB observation and failure isolation: PASS");
}

typedef enum { RGB_OK, RGB_RETRY, RGB_DECLINE, RGB_DROP, RGB_ECHO, RGB_STALE, RGB_BAD_TARGET, RGB_BAD_TAG, RGB_SHORT } rgb_case;
typedef struct {
    rgb_case scenario;
    uint8_t prior[8], pending[8], write[8];
    unsigned reads, requests, waits;
} rgb_peer;

static int rgb_read(void *ctx, uint8_t *out) {
    rgb_peer *s=ctx;
    ++s->reads;
    if (s->scenario==RGB_SHORT) return 1;
    if (!s->requests || s->scenario==RGB_STALE || (s->scenario==RGB_RETRY && s->requests==1)) {
        memcpy(out,s->prior,8);
        return 8;
    }
    memcpy(out,s->pending,8);
    if (s->scenario==RGB_ECHO) out[2]='L';
    else if (s->scenario==RGB_DECLINE) out[2]='N';
    else if (s->scenario!=RGB_DROP && s->reads>=3) {
        out[2]='A';
        if (s->scenario==RGB_BAD_TARGET) out[3]^=1;
        if (s->scenario==RGB_BAD_TAG) out[6]^=1;
    }
    return 8;
}

static bool rgb_write(void *ctx, const uint8_t *in, unsigned length) {
    rgb_peer *s=ctx;
    assert(length==8 && !memcmp(in,"K1L",3) && in[3]<=1);
    assert(memcmp(s->prior+4,in+4,4)); // Even a nonce collision cannot reuse the previous ACK.
    if (s->requests++) assert(!memcmp(s->write,in,8));
    memcpy(s->write,in,8);
    memcpy(s->pending,in,8);
    s->pending[2]='P';
    return true;
}

static void rgb_wait(void *ctx, unsigned ms) { ((rgb_peer *)ctx)->waits+=ms; }

static void rgb_tests(void) {
    const uint8_t nonce[4]={0x80,0,0x2B,0xFF};
    for (unsigned on=0;on<=1;++on) {
        for (rgb_case c=RGB_OK;c<=RGB_SHORT;++c) {
            rgb_peer s={.scenario=c,.prior={'K','1','A',(uint8_t)on,0x80,0,0x2B,0xFF}};
            k1_ble_io io={&s,rgb_read,rgb_write,rgb_wait,quiet_log,NULL};
            assert(k1_ble_set_rgb(&io,"0.2.8",on,nonce) && !s.requests && !s.reads);
            const char *why=k1_ble_set_rgb(&io,"0.2.9",on,nonce);
            assert((why==NULL)==(c==RGB_OK || c==RGB_RETRY));
            if (c==RGB_DROP) assert(why && !strstr(why,"0.0.2"));
            if (c==RGB_SHORT) { assert(!s.requests); continue; }
            assert(s.write[3]==on && s.waits<=2240 && s.reads<=17);
            if (c==RGB_RETRY) assert(s.requests==2);
            else if (c==RGB_STALE || c==RGB_DROP) assert(s.requests==4);
            else assert(s.requests==1);
        }
    }
    puts("Bluetooth RGB: explicit states, correlated keyboard ACK, stale/echo rejection and bounded retry: PASS");
}

static void radio_tests(void) {
    static uint8_t image[0x20000];
    size_t length = make_radio_image(image, 0x18394, "0.2.8");
    k1_bridge bridge;
    k1_probe probe;
    radio_sim *r = radio_reset();
    k1_hid_io io = {r, sim_write, sim_read, sim_sleep, sim_now, quiet_log, sim_progress};

    /* Probe: MCU queries, then the radio version only in BT mode. */
    k1_bridge_init(&bridge, &io);
    assert(k1_bridge_probe(&bridge, true, &probe) == K1_OK && probe.bridge && probe.transport == 2 && probe.usb_power);
    assert(probe.diag_protocol == 2 && probe.radio_read && probe.radio_ok && !strcmp(probe.radio_version, "0.2.7"));
    assert(!probe.boot_slot && r->count == 0); /* Legacy status, version continuation consumed. */
    for (char slot='A'; slot<='C'; ++slot) {
        r->boot_slot=slot;
        assert(k1_bridge_probe(&bridge, false, &probe)==K1_OK && probe.boot_slot==(slot=='C' ? 0 : slot));
    }
    r = radio_reset(); io.ctx = r; r->transport = 1; r->drop_query_60 = 9;
    k1_bridge_init(&bridge, &io);
    assert(k1_bridge_probe(&bridge, true, &probe) == K1_OK && probe.transport == 1 && !probe.radio_read);
    r = radio_reset(); io.ctx = r; r->diag_supported = false; r->usb_pin = 1;
    k1_bridge_init(&bridge, &io);
    assert(k1_bridge_probe(&bridge, false, &probe) == K1_OK && probe.diag_protocol == 0 && !probe.usb_power);
    /* A lost version reply is retried with an explicit CS wake, then released. */
    r = radio_reset(); io.ctx = r; r->drop_query_60 = 1;
    k1_bridge_init(&bridge, &io);
    char version[8];
    assert(k1_radio_version(&bridge, version) == K1_OK && !strcmp(version, "0.2.7") && r->cs_lows == 1 && r->cs_high);
    r = radio_reset(); io.ctx = r; r->drop_query_60 = 3;
    k1_bridge_init(&bridge, &io);
    assert(k1_radio_version(&bridge, version) == K1_ETIMEOUT && r->cs_high);

    /* Exact request framing, as in the C# updater: AA 55 03 FC seq 60 60 00. */
    r = radio_reset(); io.ctx = r;
    k1_bridge_init(&bridge, &io);
    bridge.sequence = 41;
    capture_bridge_frame = true;
    assert(k1_radio_version(&bridge, version) == K1_OK && bridge.sequence == 42);
    static const uint8_t frame[32] = {0xAA, 0x55, 0x03, 0xFC, 42, 0x60, 0x60, 0x00};
    assert(!memcmp(first_bridge_frame, frame, sizeof(frame)));
    bridge.sequence = 255; /* Sequence zero is skipped. */
    capture_bridge_frame = true;
    assert(k1_radio_version(&bridge, version) == K1_OK && first_bridge_frame[4] == 1);

    /* Complete update with lost ACKs, a duplicated previous ACK and reboot. */
    r = radio_reset(); io.ctx = r;
    r->image_length = length; r->drop_block_once_at = 5; r->duplicate_at = 300;
    k1_bridge_init(&bridge, &io);
    int result = k1_radio_update(&bridge, image, length, "0.2.8");
    if (result) fprintf(stderr, "%s\n", bridge.error);
    assert(result == K1_OK && r->updates == 1 && r->resumes == 1 && !r->maintenance);
    assert(!strcmp(r->version, "0.2.8") && r->received_length == length && !memcmp(r->received, image, length));
    assert(r->retries_same_sequence == 1 && last_done == last_total && last_total == (length + 15) / 16);

    /* Refusals: wrong mode, old keyboard firmware, wrong image version. */
    r = radio_reset(); io.ctx = r; r->transport = 1;
    k1_bridge_init(&bridge, &io);
    assert(k1_radio_update(&bridge, image, length, "0.2.8") == K1_EFAIL && strstr(bridge.error, "BT") && !r->updates);
    r = radio_reset(); io.ctx = r; r->usb_pin = 1;
    k1_bridge_init(&bridge, &io);
    assert(k1_radio_update(&bridge, image, length, "0.2.8") == K1_EFAIL && strstr(bridge.error, "USB power"));
    r = radio_reset(); io.ctx = r; r->diag_protocol = 1;
    k1_bridge_init(&bridge, &io);
    assert(k1_radio_update(&bridge, image, length, "0.2.8") == K1_EFAIL && strstr(bridge.error, "protocol 2") && !r->updates);
    r = radio_reset(); io.ctx = r; r->image_length = length;
    k1_bridge_init(&bridge, &io);
    assert(k1_radio_update(&bridge, image, length, "0.2.9") == K1_EFAIL && r->updates == 1 && r->resumes == 1);
    assert(!r->dfu); /* Image refused before DFU start; maintenance still cleaned up. */

    /* The radio stops answering mid-transfer: no activation, cleanup runs. */
    r = radio_reset(); io.ctx = r; r->image_length = length; r->dead_after_block = 1000;
    k1_bridge_init(&bridge, &io);
    assert(k1_radio_update(&bridge, image, length, "0.2.8") == K1_EFAIL && strstr(bridge.error, "not acknowledged"));
    assert(r->resumes == 1 && !r->maintenance && !strcmp(r->version, "0.2.7"));
    /* Maintenance not taking ownership is reported and cleaned up. */
    r = radio_reset(); io.ctx = r; r->maintenance_ready_errors = 1;
    k1_bridge_init(&bridge, &io);
    assert(k1_radio_update(&bridge, image, length, "0.2.8") == K1_EFAIL && strstr(bridge.error, "ownership") && r->resumes == 1);
    puts("radio bridge: probe, CS-wake retries, maintenance update with lost/duplicate ACKs, refusals and cleanup: PASS");
}

int main(int argc, char **argv) {
    image_tests(argc > 1 ? argv[1] : NULL, argc > 2 ? argv[2] : NULL, argc > 3 ? argv[3] : "0.2.8");
    dfu_tests();
    radio_tests();
    ble_tests();
    rgb_tests();
    return 0;
}
