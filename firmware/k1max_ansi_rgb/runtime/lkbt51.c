/* Copyright 2023 ~ 2025 @ Keychron (https://www.keychron.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "quantum.h"
#include "lkbt51.h"
#include "packet.h"
#include "transport.h"
#include "lighting.h"
#include "radio_install.h"
#include "timeouts.h"
#include "lpm.h"
#include "wireless.h"
#include "wireless_event_type.h"
#include "battery.h"
#include "raw_hid.h"
#include "report_buffer.h"
#include "factory_test.h"

#ifndef RAW_EPSIZE
#    define RAW_EPSIZE 32
#endif

#ifndef SPI_SCK_PIN
#    define SPI_SCK_PIN A5
#endif
#ifndef SPI_MISO_PIN
#    define SPI_MISO_PIN A6
#endif
#ifndef SPI_MOSI_PIN
#    define SPI_MOSI_PIN A7
#endif

#ifndef SPI_CLK_PAL_MODE
#    define SPI_CLK_PAL_MODE 5
#endif
#ifndef SPI_MISO_PAL_MODE
#    define SPI_MISO_PAL_MODE 5
#endif
#ifndef SPI_MOSI_PAL_MODE
#    define SPI_MOSI_PAL_MODE 5
#endif

#ifndef LKBT51_INT_INPUT_PIN
#    error "LKBT51_INT_INPUT_PIN is not defined"
#endif

#ifndef LKBT51_TX_RETRY_COUNT
#    define LKBT51_TX_RETRY_COUNT 3
#endif

// clang-format off
enum {
    /* HID Report  */
    LKBT51_CMD_SEND_KB       = 0x11,
    LKBT51_CMD_SEND_KB_NKRO  = 0x12,
    LKBT51_CMD_SEND_CONSUMER = 0x13,
    LKBT51_CMD_SEND_SYSTEM   = 0x14,
    LKBT51_CMD_SEND_FN       = 0x15, // Not used currently
    LKBT51_CMD_SEND_MOUSE    = 0x16,
    LKBT51_CMD_SEND_BOOT_KB  = 0x17,
    /* Bluetooth connections */
    LKBT51_CMD_PAIRING        = 0x21,
    LKBT51_CMD_CONNECT        = 0x22,
    LKBT51_CMD_DISCONNECT     = 0x23,
    LKBT51_CMD_SWITCH_HOST    = 0x24,
    LKBT51_CMD_READ_STATE_REG = 0x25,
    /* Battery */
    LKBT51_CMD_BATTERY_MANAGE = 0x31,
    LKBT51_CMD_UPDATE_BAT_LVL = 0x32,
    LKBT51_CMD_UPDATE_BAT_STATE = 0x33,
    /* Set/get parameters */
    LKBT51_CMD_GET_MODULE_INFO = 0x40,
    LKBT51_CMD_SET_CONFIG      = 0x41,
    LKBT51_CMD_GET_CONFIG      = 0x42,
    LKBT51_CMD_SET_BDA         = 0x43,
    LKBT51_CMD_GET_BDA         = 0x44,
    LKBT51_CMD_SET_NAME        = 0x45,
    LKBT51_CMD_GET_NAME        = 0x46,
    LKBT51_CMD_WRTE_CSTM_DATA  = 0x49,
    LKBT51_CMD_SLEEP_PROTOCOL  = 0x4C, // Custom 0.2.4 capability negotiation.
    /* DFU */
    LKBT51_CMD_STAGE           = 0x4E, // Authenticated transfers and progress.
    LKBT51_CMD_RGB             = 0x4D, // Custom 0.2.9 Bluetooth RGB result.

    LKBT51_CMD_GET_DFU_VER      = 0x60,
    LKBT51_CMD_HAND_SHAKE_TOKEN = 0x61,
    LKBT51_CMD_SET_DFU_ENCRYPTION = 0x62,
    LKBT51_CMD_START_DFU        = 0x63,
    LKBT51_CMD_SEND_FW_DATA     = 0x64,
    LKBT51_CMD_VERIFY_CRC32     = 0x65,
    LKBT51_CMD_SWITCH_FW        = 0x66,
    /* Factory test */
    LKBT51_CMD_FACTORY_RESET = 0x71,
    LKBT51_CMD_IO_TEST       = 0x72,
    LKBT51_CMD_RADIO_TEST    = 0x73,
    /* Event */
    LKBT51_EVT_LKBT51_CMD_RECEIVED = 0xA1,
    LKBT51_EVT_OTA_RSP             = 0xA3,
    LKBT51_CONNECTION_EVT_ACK      = 0xA4,
};

enum {
    LKBT51_EVT_ACK           = 0xA1,
    LKBT51_EVT_QUERY_RSP     = 0xA2,
    LKBT51_EVT_RESET         = 0xB0,
    LKBT51_EVT_LE_CONNECTION = 0xB1,
    LKBT51_EVT_HOST_TYPE     = 0xB2,
    LKBT51_EVT_CONNECTION    = 0xB3,
    LKBT51_EVT_HID_EVENT     = 0xB4,
    LKBT51_EVT_BATTERY       = 0xB5,
};

enum {
    LKBT51_CONNECTED = 0x20,
    LKBT51_DISCOVERABLE = 0x21,
    LKBT51_RECONNECTING = 0x22,
    LKBT51_DISCONNECTED = 0x23,
    LKBT51_PINCODE_ENTRY = 0x24,
    LKBT51_EXIT_PINCODE_ENTRY = 0x25,
    LKBT51_SLEEP = 0x26
};

enum {
    ACK_SUCCESS = 0x00,
    ACK_CHECKSUM_ERROR,
    ACK_FIFO_HALF_WARNING,
    ACK_FIFO_FULL_ERROR,
};

enum{
    LK_EVT_MSK_CONNECTION = 0x01 << 0,
    LK_EVT_MSK_LED = 0x01 << 1,
    LK_EVT_MSK_BATT = 0x01 << 2,
    LK_EVT_MSK_RESET = 0x01 << 3,
    LK_EVT_MSK_RPT_INTERVAL = 0x01 << 4,
    LK_EVT_MSK_MD = 0x01 << 7,
};

// clang-format on

static uint8_t  payload[PACKET_MAX_LEN];
static uint8_t  expect_len          = 22;
static uint16_t connection_interval = 1;
static uint32_t wake_time;
static enum { WAKE_IDLE, WAKE_LOW, WAKE_SETTLING } wake_state;
static uint32_t wake_stage_time;
static bool connect_pending;
static uint8_t connect_payload[4];
static uint32_t factory_reset = 0;

/* Two-stage opt-in: first confirm READY support, then enable active suspend.
 * The flag survives STM32 STOP; a radio reset always clears it. */
static bool ready_handshake;
static uint8_t sleep_phase, sleep_sequence, sleep_attempts;
static uint32_t sleep_probe_time;
#define READY_WAIT_US 2000
#define CONTROL_QUEUE_SIZE 8
/* A full queue waits this long for a waking radio, then gives up. An
 * unresponsive radio must never stop key scanning, the mode switch or USB. */
#define CONTROL_BACKPRESSURE_MS 100
static struct {
    uint8_t data[PACKET_MAX_LEN - 11], len, sequence;
    bool ack;
} control_queue[CONTROL_QUEUE_SIZE];
static uint8_t control_head, control_count;
static uint8_t report_sequence;
static bool report_sent;

/* Explicitly armed USB diagnostics only: retain the next four SPI reads.
 * Nothing is captured during normal keyboard use or written to EEPROM. */
static bool diagnostic_capture;
static uint8_t diagnostic_count, diagnostic_lengths[4], diagnostic_frames[4][68];
static uint8_t diagnostic_last_command, diagnostic_last_sequence;
static uint32_t diagnostic_sends, diagnostic_reads, diagnostic_timeouts;

/* A USB updater can exclusively own the radio until it finishes or stops
 * sending for one minute. Reset on entry keeps the vendor power/SPI policy;
 * reset on exit restores normal configuration and negotiated power savings.
 * Neither reset is the pairing-erasing factory-reset command. */
static bool update_maintenance, dfu_started;
static uint32_t update_activity;
#define UPDATE_LEASE_MS 60000

static void sleep_protocol_reset(void) {
    stage_disconnect();
    ota_disconnect();
    solar_disconnect();
    ready_handshake = false;
    sleep_phase = sleep_attempts = 0;
    control_head = control_count = 0;
    report_sequence = 0;
    report_sent = false;
}

// clang-format off
wt_func_t wireless_transport = {
    lkbt51_init,
    lkbt51_connect,
    lkbt51_become_discoverable,
    lkbt51_disconnect,
    lkbt51_send_keyboard,
    lkbt51_send_nkro,
    lkbt51_send_consumer,
    lkbt51_send_system,
    lkbt51_send_mouse,
    lkbt51_update_bat_lvl,
    lkbt51_task
};
// clang-format on

#if defined(MCU_STM32)
/* Init SPI */
const SPIConfig spicfg = {
    .circular = false,
    .slave    = false,
    .data_cb  = NULL,
    .error_cb = NULL,
    .ssport   = PAL_PORT(LKBT51_INT_OUTPUT_PIN),
    .sspad    = PAL_PAD(LKBT51_INT_OUTPUT_PIN),
    .cr1      = SPI_CR1_MSTR | SPI_CR1_BR_1 | SPI_CR1_BR_0,
    .cr2      = 0U,
};
#endif

#if defined(WB32F3G71xx)
/* Init SPI */
const SPIConfig spicfg = {
    .ssport                = PAL_PORT(LKBT51_INT_OUTPUT_PIN),
    .sspad                 = PAL_PAD(LKBT51_INT_OUTPUT_PIN),
    .SPI_CPOL              = 0U,
    .SPI_CPHA              = 0U,
    .SPI_BaudRatePrescaler = 32U,
};
#endif

void lkbt51_init(bool wakeup_from_low_power_mode) {
    if (!wakeup_from_low_power_mode) {
        sleep_protocol_reset();
        dfu_started = false;
    }
#ifdef LKBT51_RESET_PIN
    if (!wakeup_from_low_power_mode) {
        gpio_set_pin_output_push_pull(LKBT51_RESET_PIN);
        gpio_write_pin_low(LKBT51_RESET_PIN);
        wait_ms(1);
        gpio_write_pin_high(LKBT51_RESET_PIN);
    }
#endif

#if (HAL_USE_SPI == TRUE)
    palSetLineMode(SPI_SCK_PIN, PAL_MODE_ALTERNATE(SPI_CLK_PAL_MODE));
    palSetLineMode(SPI_MISO_PIN, PAL_MODE_ALTERNATE(SPI_MISO_PAL_MODE));
    palSetLineMode(SPI_MOSI_PIN, PAL_MODE_ALTERNATE(SPI_MOSI_PAL_MODE));

    if (WT_DRIVER.state == SPI_UNINIT) {
        if (wakeup_from_low_power_mode) {
            spiInit();
            return;
        }

        spiInit();
    }
#endif

    gpio_set_pin_output_push_pull(LKBT51_INT_OUTPUT_PIN);
    gpio_write_pin_high(LKBT51_INT_OUTPUT_PIN);

    gpio_set_pin_input_high(LKBT51_INT_INPUT_PIN);
}

bool lkbt51_connect_pending(void) { return connect_pending; }
bool lkbt51_io_pending(void) { return rf_busy() || update_maintenance || control_count || sleep_phase; }
bool lkbt51_wake_pulse_active(void) { return wake_state == WAKE_LOW; }

static void lkbt51_start_wake(void) {
    if (wake_state == WAKE_IDLE && timer_elapsed32(wake_time) > 3000) {
        wake_time = wake_stage_time = timer_read32();
        wake_state = WAKE_LOW;
        palWriteLine(LKBT51_INT_OUTPUT_PIN, 0);
    }
}

static bool lkbt51_wake_task(void) {
    if (wake_state == WAKE_LOW && timer_elapsed32(wake_stage_time) >= 10) {
        palWriteLine(LKBT51_INT_OUTPUT_PIN, 1);
        wake_stage_time = timer_read32();
        wake_state = WAKE_SETTLING;
    }
    if (wake_state == WAKE_SETTLING && timer_elapsed32(wake_stage_time) >= 300) wake_state = WAKE_IDLE;
    return wake_state == WAKE_IDLE;
}

void lkbt51_wait_for_wake_pulse(void) {
    /* One-time LED configuration cannot be retried as a PWM frame can. It
     * only needs the chip-select line released, not the 300 ms radio delay. */
    while (wake_state == WAKE_LOW) {
        lkbt51_wake_task();
        if (wake_state == WAKE_LOW) wait_ms(1);
    }
}

/* Explicit pairing/factory/DFU operations retain their synchronous sequencing.
 * Normal reconnects progress through lkbt51_task without blocking key scans. */
static void lkbt51_finish_wake(void) {
    while (!lkbt51_wake_task()) wait_ms(1);
}

static void lkbt51_wake(void) {
    connect_pending = false;
    lkbt51_start_wake();
    lkbt51_finish_wake();
}

/* Hold CS/wake LOW without clocking. The patched radio asserts INT/READY only
 * after it is awake, or already has a reply pending (which also blocks sleep).
 * No fixed delay is added when it is ready. A timeout leaves reports queued. */
static bool lkbt51_select_ready(void) {
    spiSelect(&WT_DRIVER);
    if (!ready_handshake) return true;
    for (uint16_t elapsed = 0; elapsed < READY_WAIT_US; elapsed += 10) {
        if (!gpio_read_pin(LKBT51_INT_INPUT_PIN)) return true;
        wait_us(10);
    }
    return !gpio_read_pin(LKBT51_INT_INPUT_PIN);
}

static bool lkbt51_send_frame(uint8_t* payload, uint8_t len, bool ack_enable, uint8_t sn) {
    if (!len || len > PACKET_MAX_LEN - 11) return false;
    /* A direct factory command must not clock SPI during the wake pulse. */
    lkbt51_finish_wake();
    uint8_t        i;
    uint8_t        pkt[PACKET_MAX_LEN] = {0};
    memset(pkt, 0, PACKET_MAX_LEN);

    uint16_t checksum = 0;
    for (i = 0; i < len; i++)
        checksum += payload[i];

    i        = 0;
    pkt[i++] = 0x84;
    pkt[i++] = 0x7e;
    pkt[i++] = 0x00;
    pkt[i++] = 0x00;
    pkt[i++] = 0xAA;
    pkt[i++] = ack_enable ? 0x56 : 0x55;
    pkt[i++] = len + 2;
    pkt[i++] = ~(len + 2) & 0xFF;
    pkt[i++] = sn;

    memcpy(pkt + i, payload, len);
    i += len;
    pkt[i++] = checksum & 0xFF;
    pkt[i++] = (checksum >> 8) & 0xFF;
#if HAL_USE_SPI
    if ((payload[0] & 0xF0) == 0x60)
        expect_len = 64;
    else
        expect_len = 64;

    spiStart(&WT_DRIVER, &spicfg);
    bool ready = lkbt51_select_ready();
    if (ready) spiSend(&WT_DRIVER, i, pkt);
    spiUnselect(&WT_DRIVER);
    spiStop(&WT_DRIVER);
    if (!ready) { ++diagnostic_timeouts; return false; }
#endif
    diagnostic_last_command = payload[0];
    diagnostic_last_sequence = sn;
    ++diagnostic_sends;
    if (payload[0] == LKBT51_CMD_CONNECT) wireless_connect_sent();
    /* 0x62 only selects encryption and must retain READY. Actual DFU start
     * (0x63) sets the OTA guard and selects the vendor's dedicated update loop,
     * which does not publish synthetic READY. Start itself still waits for
     * READY; subsequent DFU traffic uses the awake vendor interface. */
    if (payload[0] == LKBT51_CMD_START_DFU || payload[0] == LKBT51_CMD_SWITCH_FW || payload[0] == LKBT51_CMD_FACTORY_RESET) {
        ready_handshake = false;
        sleep_phase = 0;
    }
    if (payload[0] == LKBT51_CMD_START_DFU) dfu_started = true;
    if (payload[0] == LKBT51_CMD_SWITCH_FW) dfu_started = false;
    return true;
}

static uint8_t lkbt51_next_sequence(void) {
    static uint8_t sequence;
    if (++sequence == 0) ++sequence;
    return sequence;
}

static bool lkbt51_flush_control(void) {
    if (!control_count) return true;
    typeof(control_queue[0]) *command = &control_queue[control_head];
    if (!lkbt51_send_frame(command->data, command->len, command->ack, command->sequence)) return false;
    control_head = (control_head + 1) % CONTROL_QUEUE_SIZE;
    --control_count;
    return true;
}

void lkbt51_send_cmd(uint8_t* payload, uint8_t len, bool ack_enable, bool retry) {
    static uint8_t sequence;
    if (!len || len > sizeof(control_queue[0].data)) return;
    if (update_maintenance && (payload[0] & 0xF0) != 0x60 && payload[0] != LKBT51_CONNECTION_EVT_ACK) return;
    if (!retry || !sequence) sequence = lkbt51_next_sequence();
    if (!control_count && lkbt51_send_frame(payload, len, ack_enable, sequence)) return;
    /* Preserve battery/configuration/host commands across a delayed wake too.
     * Backpressure only on a full queue; never overwrite a queued command.
     * The wait is bounded: if the radio still accepts nothing, this newest
     * command is dropped and the caller's own retry or deadline applies. */
    uint32_t started = timer_read32();
    while (control_count == CONTROL_QUEUE_SIZE && !lkbt51_flush_control()) {
        if (timer_elapsed32(started) >= CONTROL_BACKPRESSURE_MS) return;
        wait_ms(1);
    }
    typeof(control_queue[0]) *command = &control_queue[(control_head + control_count) % CONTROL_QUEUE_SIZE];
    memcpy(command->data, payload, len);
    command->len = len;
    command->sequence = sequence;
    command->ack = ack_enable;
    ++control_count;
}

static void sleep_protocol_task(void) {
    if (update_maintenance) return;
    if (!sleep_phase || control_count || (sleep_attempts && timer_elapsed32(sleep_probe_time) < 250)) return;
    if (sleep_attempts == 3) {
        sleep_phase = 0; // An unsupported radio remains on its original policy.
        return;
    }
    uint8_t request[] = {LKBT51_CMD_SLEEP_PROTOCOL, 'K', '1', 'P', 'M', sleep_phase};
    sleep_sequence = lkbt51_next_sequence();
    lkbt51_send_frame(request, sizeof(request), true, sleep_sequence);
    sleep_probe_time = timer_read32();
    ++sleep_attempts;
}

static void lkbt51_send_report(uint8_t *data, uint8_t len) {
    if (update_maintenance) return;
    /* Retrying a relative mouse report must not invent a new transaction.
     * Interleaved battery/control commands have their own sequence state. */
    if (!report_buffer_is_retry() || !report_sequence) {
        report_sequence = lkbt51_next_sequence();
        report_sent = false;
    }
    if (control_count) return; // Existing report queue retries after controls drain.
    if (lkbt51_send_frame(data, len, true, report_sequence)) report_sent = true;
}

/* The SPI preamble occupies four bytes in addition to the radio data.
 * Both TX and the caller's RX storage must include it. */
void lkbt51_read(uint8_t* payload, uint8_t len) {
    if (len > PACKET_MAX_LEN) return;
    uint8_t pkt[PACKET_MAX_LEN + 4] = {0x84, 0x7f, 0x00, 0x80};
    spiStart(&WT_DRIVER, &spicfg);
    if (lkbt51_select_ready()) spiExchange(&WT_DRIVER, len + 4, pkt, payload);
    else memset(payload, 0, len + 4);
    spiUnselect(&WT_DRIVER);
    spiStop(&WT_DRIVER);
    ++diagnostic_reads;
    if (diagnostic_capture && diagnostic_count < ARRAY_SIZE(diagnostic_frames)) {
        memcpy(diagnostic_frames[diagnostic_count], payload, len + 4);
        diagnostic_lengths[diagnostic_count++] = len + 4;
        if (diagnostic_count == ARRAY_SIZE(diagnostic_frames)) diagnostic_capture = false;
    }
}

void lkbt51_diagnostic_rx(const uint8_t *data) {
    if (rf_busy()) return;
    uint8_t reply[29] = {10, data[2]};
    switch (data[2]) {
        case 0: // Volatile state and counters, versioned independently of firmware.
            reply[2] = 2;
            reply[3] = ready_handshake;
            reply[4] = sleep_phase;
            reply[5] = sleep_attempts;
            reply[6] = control_count;
            reply[7] = wake_state;
            reply[8] = gpio_read_pin(LKBT51_INT_INPUT_PIN);
            reply[9] = diagnostic_last_command;
            reply[10] = diagnostic_last_sequence;
            reply[11] = diagnostic_count;
            memcpy(reply + 12, &diagnostic_sends, 4);
            memcpy(reply + 16, &diagnostic_reads, 4);
            memcpy(reply + 20, &diagnostic_timeouts, 4);
            reply[24] = update_maintenance;
            reply[25] = dfu_started;
            // The final two checksummed payload bytes were zero on older builds.
            reply[26] = 'B';
            reply[27] = k1_boot_slot();
            factory_test_send(reply, 28);
            return;
        case 1: // Arm/clear, or disarm. Capture never overwrites a retained frame.
            if (data[3] > 1) return;
            diagnostic_capture = data[3];
            if (diagnostic_capture) diagnostic_count = 0;
            reply[2] = diagnostic_capture;
            factory_test_send(reply, 3);
            return;
        case 2: { // Read up to 24 bytes of one retained frame, without touching SPI.
            uint8_t frame = data[3], offset = data[4];
            if (frame >= diagnostic_count || offset >= diagnostic_lengths[frame]) return;
            uint8_t length = diagnostic_lengths[frame] - offset;
            if (length > 24) length = 24;
            reply[2] = frame; reply[3] = offset; reply[4] = length;
            memcpy(reply + 5, diagnostic_frames[frame] + offset, length);
            factory_test_send(reply, 5 + length);
            return;
        }
        case 3: // Hardware reset only, never the pairing/settings factory reset.
            if (memcmp(data + 3, "RESET", 5) || gpio_read_pin(USB_POWER_SENSE_PIN)) return;
            update_maintenance = false;
            lkbt51_finish_wake();
            connect_pending = false;
            diagnostic_capture = false;
            lkbt51_init(false);
            factory_test_send(reply, 2);
            return;
        case 4: // Enter an exclusive updater session, with an explicit marker.
            if (memcmp(data + 3, "UPDATE", 6) || gpio_read_pin(USB_POWER_SENSE_PIN)) return;
            if (!update_maintenance) {
                lkbt51_finish_wake();
                connect_pending = false;
                diagnostic_capture = false;
                update_maintenance = true;
                expect_len = 64;
                lkbt51_init(false);
            }
            update_activity = timer_read32();
            factory_test_send(reply, 2);
            return;
        case 5: // Idempotent cleanup; a repeated request must not reset again.
            if (memcmp(data + 3, "RESUME", 6)) return;
            if (update_maintenance) {
                update_maintenance = false;
                lkbt51_init(false);
            }
            factory_test_send(reply, 2);
            return;
        default: return;
    }
}

void lkbt51_send_keyboard(uint8_t* report) {
    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);

    payload[i++] = LKBT51_CMD_SEND_KB;
    memcpy(payload + i, report, 8);
    i += 8;

    lkbt51_send_report(payload, i);
}

void lkbt51_send_nkro(uint8_t* report) {
    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);

    payload[i++] = LKBT51_CMD_SEND_KB_NKRO;
    memcpy(payload + i, report, 20); // NKRO report lenght is limited to 20 bytes
    i += 20;

    lkbt51_send_report(payload, i);
}

void lkbt51_send_consumer(uint16_t report) {
    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);

    payload[i++] = LKBT51_CMD_SEND_CONSUMER;
    payload[i++] = report & 0xFF;
    payload[i++] = ((report) >> 8) & 0xFF;
    i += 4; // QMK doesn't send multiple consumer reports, just skip 2nd and 3rd consumer reports

    lkbt51_send_report(payload, i);
}

void lkbt51_send_system(uint16_t report) {
    uint8_t hid_usage = report & 0xFF;

    if (report && (report < 0x81 || report > 0x83)) return;

    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);

    payload[i++] = LKBT51_CMD_SEND_SYSTEM;
    payload[i++] = report ? 0x01 << (hid_usage - 0x81) : 0;

    lkbt51_send_report(payload, i);
}

void lkbt51_send_mouse(uint8_t* report) {
    const report_mouse_t *mouse = (const report_mouse_t *)report;
    uint16_t x = mouse->x, y = mouse->y;
    uint8_t data[] = {LKBT51_CMD_SEND_MOUSE, mouse->buttons, x & 0xff, x >> 8,
                      y & 0xff, y >> 8, mouse->v, mouse->h};
    lkbt51_send_report(data, sizeof(data));
}

/* Send ack to connection event, wireless module will retry 2 times if no ack received */
void lkbt51_send_conn_evt_ack(void) {
    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);

    payload[i++] = LKBT51_CONNECTION_EVT_ACK;

    lkbt51_send_cmd(payload, i, false, false);
}

void lkbt51_become_discoverable(uint8_t host_idx, void* param) {
    if (update_maintenance) return;
    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);

    pairing_param_t default_pairing_param = {0, 0, PAIRING_MODE_LESC_OR_SSP, BT_MODE_CLASSIC, 0, NULL};

    if (param == NULL) {
        param = &default_pairing_param;
    }
    pairing_param_t* p = (pairing_param_t*)param;

    payload[i++] = LKBT51_CMD_PAIRING; // Cmd type
    payload[i++] = host_idx;           // Host Index
    payload[i++] = p->timeout & 0xFF;  // Timeout
    payload[i++] = (p->timeout >> 8) & 0xFF;
    payload[i++] = p->pairingMode;
    payload[i++] = p->BRorLE;  // BR/LE
    payload[i++] = p->txPower; // LE TX POWER
    if (p->leName) {
        memcpy(&payload[i], p->leName, strlen(p->leName));
        i += strlen(p->leName);
    }

    lkbt51_wake();
    lkbt51_send_cmd(payload, i, true, false);
}

/* Timeout : 2 ~ 255 seconds */
void lkbt51_connect(uint8_t hostIndex, uint16_t timeout) {
    if (update_maintenance) return;
    /* Keep a private payload: other command builders share `payload`. A new
     * host selection replaces a connect that has not yet reached the radio. */
    connect_payload[0] = LKBT51_CMD_CONNECT;
    connect_payload[1] = hostIndex;
    connect_payload[2] = timeout & 0xFF;
    connect_payload[3] = timeout >> 8;
    connect_pending = true;
    lkbt51_start_wake();
    if (lkbt51_wake_task()) {
        connect_pending = false;
        lkbt51_send_cmd(connect_payload, sizeof(connect_payload), true, false);
    }
}

void lkbt51_disconnect(void) {
    if (update_maintenance) return;
    connect_pending = false;
    lkbt51_finish_wake();
    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);

    payload[i++] = LKBT51_CMD_DISCONNECT;
    payload[i++] = 0; // Sleep mode

    if (WT_DRIVER.state != SPI_READY)
        spiStart(&WT_DRIVER, &spicfg);
    spiSelect(&WT_DRIVER);
    wait_ms(30);
    // spiUnselect(&SPID1);
    wait_ms(70);

    lkbt51_send_cmd(payload, i, true, false);
    /* A command queued behind earlier controls has not been clocked yet, so
     * nothing has released the select line. The LED driver shares this bus. */
    if (WT_DRIVER.state == SPI_READY) {
        spiUnselect(&WT_DRIVER);
        spiStop(&WT_DRIVER);
    }
}

void lkbt51_read_state_reg(uint8_t reg, uint8_t len) {
    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);

    payload[i++] = LKBT51_CMD_READ_STATE_REG;
    payload[i++] = reg;
    payload[i++]              = len;

    // TODO
    lkbt51_send_cmd(payload, i, false, false);
}

void lkbt51_update_bat_lvl(uint8_t bat_lvl) {
    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);

    payload[i++] = LKBT51_CMD_UPDATE_BAT_LVL;
    payload[i++] = bat_lvl;
    lkbt51_send_cmd(payload, i, false, false);
}

void lkbt51_update_bat_state(uint8_t bat_state) {
    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);

    payload[i++] = LKBT51_CMD_UPDATE_BAT_STATE;
    payload[i++] = bat_state;
    lkbt51_send_cmd(payload, i, false, false);
}

void lkbt51_set_param(module_param_t* param) {
    if (update_maintenance) return;
    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);

    payload[i++] = LKBT51_CMD_SET_CONFIG;
    memcpy(payload + i, param, sizeof(module_param_t));
    i += sizeof(module_param_t);

    lkbt51_send_cmd(payload, i, false, false);
    if (!ready_handshake) {
        sleep_phase = 1;
        sleep_attempts = 0;
    }
}

void lkbt51_set_local_name(const char* name) {
    uint8_t i   = 0;
    uint8_t len = strlen(name);
    memset(payload, 0, PACKET_MAX_LEN);

    payload[i++] = LKBT51_CMD_SET_NAME;
    memcpy(payload + i, name, len);
    i += len;
    lkbt51_send_cmd(payload, i, false, false);
}

void lkbt51_factory_reset(uint8_t p2p4g_clr_msk) {
    if (update_maintenance) return;
    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);

    payload[i++] = LKBT51_CMD_FACTORY_RESET;
    payload[i++] = p2p4g_clr_msk;

    lkbt51_wake();
    lkbt51_send_cmd(payload, i, false, false);
    factory_reset = timer_read32();
}

void lkbt51_int_pin_test(bool enable) {
    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);
    payload[i++] = LKBT51_CMD_IO_TEST;
    payload[i++] = enable;

    lkbt51_send_cmd(payload, i, false, false);
}

void lkbt51_radio_test(uint8_t channel) {
    uint8_t i = 0;
    memset(payload, 0, PACKET_MAX_LEN);
    payload[i++] = LKBT51_CMD_RADIO_TEST;
    payload[i++] = channel;
    payload[i++] = 0;

    lkbt51_send_cmd(payload, i, false, false);
}

#ifdef RAW_ENABLE
void lkbt51_dfu_tx(uint8_t rsp, uint8_t* data, uint8_t len, uint8_t sn) {
    uint8_t buf[RAW_EPSIZE] = {0};
    uint8_t i               = 0;

    buf[i++] = 0x03;
    buf[i++] = 0xAA;
    buf[i++] = 0x57;
    buf[i++] = len;
    buf[i++] = ~len;
    buf[i++] = sn;
    buf[i++] = rsp;
    if (len > 56) return;
    uint8_t first = len > 25 ? 25 : len;
    memcpy(&buf[i], data, first);
    i += first;

    raw_hid_send(buf, RAW_EPSIZE);

    if (len > 25) {
        i = 0;
        memset(buf, 0, RAW_EPSIZE);
        buf[i++] = 0x03;
        memcpy(&buf[i], data + 25, len - 25);
        i = i + len - 25;
        raw_hid_send(buf, RAW_EPSIZE);
    }
}
#endif
void lkbt51_dfu_rx(uint8_t* data, uint8_t length) {
    if (rf_busy()) return;
    if (length != RAW_EPSIZE || (data[1] != 0x55 && data[1] != 0x56)) return;
    if (!k1_packet_valid(data, length, data[1])) return;
    uint8_t *command = data + PACKECT_HEADER_LEN;
    uint8_t command_len = data[2] - 2;
    static uint8_t sn;
    bool retry = sn == data[4];
    sn = data[4];
    if ((command[0] & 0xF0) == 0x60) {
        if (update_maintenance) update_activity = timer_read32();
        /* READY wakes a negotiated radio; the vendor OTA loop stays awake.
         * Repeating the legacy CS pulse mid-transfer only creates extra SPI
         * interrupts and stalls the MCU for 310 ms. */
        if (!ready_handshake && !dfu_started) lkbt51_wake();
        lkbt51_send_cmd(command, command_len, data[1] == 0x56, retry);
    }
}

static void ack_handler(uint8_t* data, uint8_t len) {
    if (len < 3) return;
    uint8_t type;
    switch (data[1]) {
        case LKBT51_CMD_SEND_KB: type = REPORT_TYPE_KB; break;
        case LKBT51_CMD_SEND_KB_NKRO: type = REPORT_TYPE_NKRO; break;
        case LKBT51_CMD_SEND_CONSUMER: type = REPORT_TYPE_CONSUMER; break;
        case LKBT51_CMD_SEND_SYSTEM: type = REPORT_TYPE_SYSTEM; break;
        case LKBT51_CMD_SEND_MOUSE: type = REPORT_TYPE_MOUSE; break;
        default: return;
    }
    /* A status notification can contain a cached ACK for an older report.
     * data[0] echoes the request ID; the outer frame ID belongs to the radio. */
    if (!report_sent || data[0] != report_sequence || report_buffer_pending_type() != type) return;
    switch (data[2]) {
        case ACK_SUCCESS:
            report_sequence = 0;
            report_sent = false;
            report_buffer_set_retry(0);
            report_buffer_set_inverval(connection_interval);
            break;
        case ACK_FIFO_HALF_WARNING:
            report_sequence = 0;
            report_sent = false;
            report_buffer_set_retry(0);
            report_buffer_set_inverval(connection_interval + 5);
            break;
        case ACK_FIFO_FULL_ERROR:
            /* Vendor dispatch remembers even a rejected request ID. Reusing
             * it gets a duplicate SUCCESS without ever enqueueing the data.
             * Only an explicit rejection permits a new ID; lost ACKs and
             * READY timeouts retain identity to avoid duplicate mouse motion. */
            report_sequence = 0;
            report_sent = false;
            report_buffer_set_inverval(connection_interval + 10);
            break;
        default:
            break;
    }
}

static void query_rsp_handler(uint8_t* data, uint8_t len) {
    if (len < 3 || len > RAW_EPSIZE - 3) return;
    if (data[2]) return;

    switch (data[1]) {
        case LKBT51_CMD_SLEEP_PROTOCOL:
            if (len != 8 || !sleep_phase || !sleep_attempts || data[0] != sleep_sequence ||
                memcmp(data + 3, "K1PM", 4) || data[7] != sleep_phase) break;
            if (sleep_phase == 1) {
                ready_handshake = true; // Must precede the phase-two command.
                sleep_phase = 2;
                sleep_attempts = 0;
            } else {
                sleep_phase = 0;
            }
            break;
        case LKBT51_CMD_IO_TEST:
            factory_test_send(data, len);
            break;
        default:
            break;
    }
}

static void lkbt51_event_handler(uint8_t evt_type, uint8_t* data, uint8_t len, uint8_t sn) {
    if (!len) return;
    if (update_maintenance && evt_type != LKBT51_EVT_OTA_RSP) return;
    wireless_event_t event = {0};

    switch (evt_type) {
        case LKBT51_EVT_ACK:
            ack_handler(data, len);
            break;
        case LKBT51_EVT_RESET:
            sleep_protocol_reset();
            kc_printf("LKBT51_EVT_RESET\n");
            event.evt_type      = EVT_RESET;
            event.params.reason = data[0];
            break;
        case LKBT51_EVT_LE_CONNECTION:
            kc_printf("LKBT51_EVT_LE_CONNECTION\n");
            break;
        case LKBT51_EVT_HOST_TYPE:
            kc_printf("LKBT51_EVT_HOST_TYPE\n");
            break;
        case LKBT51_EVT_HID_EVENT:
            kc_printf("LKBT51_EVT_HID_EVENT\n");
            event.evt_type   = EVT_HID_INDICATOR;
            event.params.led = data[0];
            break;
        case LKBT51_EVT_QUERY_RSP:
            kc_printf("LKBT51_EVT_QUERY_RSP\n\r");
            query_rsp_handler(data, len);
            break;
        case LKBT51_EVT_OTA_RSP:
#ifdef RAW_ENABLE
            kc_printf("LKBT51_EVT_OTA_RSP\n");
            lkbt51_dfu_tx(LKBT51_EVT_OTA_RSP, data, len, sn);
#endif
            break;
        default:
            kc_printf("Unknown event!!!\n");
            break;
    }

    if (event.evt_type) wireless_event_enqueue(event);
}

// An unsolicited A2 query with request number zero carries the pending
// BLE lighting or staging request. Accept it only as a fresh message, never from
// cached bytes behind a retained LED, battery or connection notification.
static void bluetooth_request(const uint8_t *data, uint8_t len) {
    if (len < 3 || data[0] || data[2]) return;
    if (update_maintenance || dfu_started || !ready_handshake || control_count || connect_pending ||
        wake_state != WAKE_IDLE || get_transport() != TRANSPORT_BLUETOOTH || wireless_get_state() != WT_CONNECTED)
        return;

    uint8_t result[9] = {data[1]};
    if (data[1] == LKBT51_CMD_STAGE) {
        if (len != 23 || ota_restarting()) return;
        uint16_t index = stage_index(data+3);
        if (solar_index(index) || timeout_index(index)) {
            ota_device dev=ota_board();
            bool writable=dev.slot && (!dev.alternate || dev.slot[K1_CONFIRM]==0) &&
                          !rf_busy() && !battery_is_empty() && !battery_is_critical_low();
            if (!solar_receive(data+3,result+1,timer_read32(),writable)) return;
            // Keep a deferred SET_CONFIG ahead of the reply. The sender
            // retries the same save after the control queue drains.
            if (control_count) return;
        } else if (ota_index(index)) {
            if (index == OTA_BEGIN || index == RF_BEGIN) {
                solar_disconnect();
                stage_disconnect();
            }
            ota_device dev = ota_board();
            if (!ota_receive(&dev, data+3, result+1)) return;
        } else {
            if (index == STAGE_START) { solar_disconnect(); ota_disconnect(); }
            if (!stage_receive(data+3, result+1)) return;
        }
        if (index!=SOLAR_AUTO) lpm_timer_reset();
    } else {
        if (len != 11 || memcmp(data + 3, "K1P", 3) || data[6] > 1) return;
        memcpy(result + 1, data + 3, 8);
        result[3] = k1_remote_rgb(data[6]) ? 'A' : 'N';
    }
    // No queueing across host changes. If READY times out the PC retries the
    // same explicit state. This must not replace the HID report retry ID.
    lkbt51_send_frame(result, sizeof(result), false, lkbt51_next_sequence());
}

// Exclusive local update. As with the USB bridge, retire status interrupts
// but never enqueue connection work or negotiate sleep during radio DFU.
static void local_begin(void) {
    lkbt51_finish_wake();
    connect_pending=false;
    diagnostic_capture=false;
    update_maintenance=true;
    expect_len=64;
    lkbt51_init(false);
}
static void local_end(void) {
    update_maintenance=false;
    lkbt51_init(false);
    k1_radio_update_ended();
    lpm_timer_reset();
}
static bool local_send(uint8_t *data,uint8_t len,bool ack,uint8_t sn) {
    if (!dfu_started) lkbt51_wake();
    return lkbt51_send_frame(data,len,ack,sn);
}
static unsigned local_receive(uint8_t *out) {
    if (gpio_read_pin(LKBT51_INT_INPUT_PIN)) return 0;
    uint8_t buf[68]={0};
    lkbt51_read(buf,64);
    if (buf[4]!=0xAA) return 0;
    if (buf[5]&LK_EVT_MSK_CONNECTION) lkbt51_send_conn_evt_ack();
    const uint8_t *frame=buf+14;
    if (!(buf[5]&LK_EVT_MSK_MD) || !k1_packet_valid(frame,54,0x57) || frame[5]!=LKBT51_EVT_OTA_RSP) return 0;
    unsigned n=frame[2]-3;
    memcpy(out,frame+6,n);
    return n;
}
static void local_wait(uint16_t ms) { wait_ms(ms); }

void lkbt51_task(void) {
    if (rf_busy()) {
        static const rf_io io={timer_read32,local_wait,local_begin,local_end,lkbt51_next_sequence,local_send,local_receive};
        rf_task(&io);
        return;
    }
#define VALID_DATA_START_INDEX 4
#define BUFFER_SIZE (PACKET_MAX_LEN + 4)

    if (update_maintenance && (gpio_read_pin(USB_POWER_SENSE_PIN) || timer_elapsed32(update_activity) >= UPDATE_LEASE_MS)) {
        update_maintenance = false;
        lkbt51_init(false);
    }

    if (connect_pending) {
        if (!lkbt51_wake_task()) return;
        connect_pending = false;
        lkbt51_send_cmd(connect_payload, sizeof(connect_payload), true, false);
    }

    if (gpio_read_pin(LKBT51_INT_INPUT_PIN) == 0) {
        uint8_t buf[BUFFER_SIZE] = {0};
        lkbt51_read(buf, expect_len);

        uint8_t* pbuf = buf + VALID_DATA_START_INDEX;

        if (pbuf[0] == 0xAA && pbuf[1] == 0x54 && pbuf[4] == (uint8_t)(~0x54) && pbuf[5] == (uint8_t)(~0xAA)) {
            uint16_t protol_ver = pbuf[3] << 8 | pbuf[2];
            kc_printf("protol_ver: %x\n\r", protol_ver);
            (void)protol_ver;
        } else if (pbuf[0] == 0xAA && update_maintenance) {
            /* Vendor status remains asserted until acknowledged. Retire it
             * without starting normal connection/configuration work. */
            if (pbuf[1] & LK_EVT_MSK_CONNECTION) lkbt51_send_conn_evt_ack();
        } else if (pbuf[0] == 0xAA) {
            wireless_event_t event    = {0};
            uint8_t          evt_mask = pbuf[1];

            if (evt_mask & LK_EVT_MSK_RESET) {
                sleep_protocol_reset();
                event.evt_type      = EVT_RESET;
                event.params.reason = pbuf[2];
                wireless_event_enqueue(event);
            }

            if (evt_mask & LK_EVT_MSK_CONNECTION) {
                stage_disconnect();
                ota_disconnect();
                solar_disconnect();
                memset(&event, 0, sizeof(event));
                lkbt51_send_conn_evt_ack();
                switch (pbuf[2]) {
                    case LKBT51_CONNECTED:
                        event.evt_type = EVT_CONNECTED;
                        break;
                    case LKBT51_DISCOVERABLE:
                        event.evt_type = EVT_DISCOVERABLE;
                        break;
                    case LKBT51_RECONNECTING:
                        event.evt_type = EVT_RECONNECTING;
                        break;
                    case LKBT51_DISCONNECTED:
                        event.evt_type = EVT_DISCONNECTED;
                        if (factory_reset && timer_elapsed32(factory_reset) < 3000) {
                            factory_reset = 0;
                            event.data = 1;
                        }
                        break;
                    case LKBT51_PINCODE_ENTRY:
                        event.evt_type = EVT_BT_PINCODE_ENTRY;
                        break;
                    case LKBT51_EXIT_PINCODE_ENTRY:
                        event.evt_type = EVT_EXIT_BT_PINCODE_ENTRY;
                        break;
                    case LKBT51_SLEEP:
                        event.evt_type = EVT_SLEEP;
                        break;
                }
                event.params.hostIndex = pbuf[3];

                if (event.evt_type) wireless_event_enqueue(event);
            }

            if (evt_mask & LK_EVT_MSK_LED) {
                memset(&event, 0, sizeof(event));
                event.evt_type   = EVT_HID_INDICATOR;
                event.params.led = pbuf[4];
                wireless_event_enqueue(event);
            }

            if (evt_mask & LK_EVT_MSK_RPT_INTERVAL) {
                uint32_t interval;
                if (pbuf[8] & 0x80) {
                    interval = (pbuf[8] & 0x7F) * 1250;
                } else {
                    interval = (pbuf[8] & 0x7F) * 125;
                }

                connection_interval = interval / 1000;
                if (connection_interval > 7) connection_interval /= 3;

                memset(&event, 0, sizeof(event));
                event.evt_type        = EVT_CONECTION_INTERVAL;
                event.params.interval = connection_interval;
                wireless_event_enqueue(event);
            }

            if (evt_mask & LK_EVT_MSK_BATT) {
                battery_calculate_voltage(true, pbuf[6] << 8 | pbuf[5]);
            }
        }

        /* The valid payload size depends on the header's actual position,
         * not the total SPI buffer capacity. Reject truncated/malformed frames. */
        size_t received = expect_len + VALID_DATA_START_INDEX;
        for (size_t i = 10; i + 8 <= received; ++i) {
            if (k1_packet_valid(buf + i, received - i, 0x57)) {
                if (buf[i + 5] == LKBT51_EVT_QUERY_RSP && buf[i + 2] >= 6 &&
                    (buf[i + 7] == LKBT51_CMD_RGB || buf[i + 7] == LKBT51_CMD_STAGE)) {
                    if (i == VALID_DATA_START_INDEX + 10 && pbuf[0] == 0xAA && pbuf[1] == LK_EVT_MSK_MD)
                        bluetooth_request(buf + i + 6, buf[i + 2] - 3);
                } else {
                    lkbt51_event_handler(buf[i + 5], buf + i + 6, buf[i + 2] - 3, buf[i + 4]);
                }
                break;
            }
        }
    }
    if (!update_maintenance && lkbt51_wake_task()) {
        lkbt51_flush_control();
        sleep_protocol_task();
    }
}
