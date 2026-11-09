/* Copyright 2023 ~ 2025 @ lokher (https://www.keychron.com)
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
#include "wireless.h"
#include "report_buffer.h"
#include "lpm.h"
#include "battery.h"
#include "indicator.h"
#include "transport.h"
#include "rtc_timer.h"
#include "keychron_wireless_common.h"
#include "keychron_task.h"
#include "lkbt51.h"
#include "policy.h"

extern uint8_t         pairing_indication;
extern host_driver_t   chibios_driver;
extern report_buffer_t kb_rpt;
extern uint32_t        retry_time_buffer;
extern uint8_t         retry;

static uint8_t host_index = 0;
static uint8_t led_state  = 0;

extern wt_func_t  wireless_transport;
static wt_state_t wireless_state           = WT_RESET;
static bool       pincodeEntry             = false;
static bool       reconnect_requested;
static uint32_t   reconnect_time;
static uint32_t   reconnect_timeout;
uint8_t           wireless_report_protocol = true;

/* declarations */
uint8_t wreless_keyboard_leds(void);
void    wireless_send_keyboard(report_keyboard_t *report);
void    wireless_send_nkro(report_nkro_t *report);
void    wireless_send_mouse(report_mouse_t *report);
void    wireless_send_extra(report_extra_t *report);
bool    process_record_wireless(uint16_t keycode, keyrecord_t *record);
void    wireless_event_task(void);
static void wireless_exit_bluetooth_pin_code_entry(void);

/* host struct */
host_driver_t wireless_driver = {wreless_keyboard_leds, wireless_send_keyboard, wireless_send_nkro, wireless_send_mouse, wireless_send_extra};

#define WT_EVENT_QUEUE_SIZE 16
wireless_event_t wireless_event_queue[WT_EVENT_QUEUE_SIZE];
uint8_t          wireless_event_queue_head;
uint8_t          wireless_event_queue_tail;

void wireless_event_queue_init(void) {
    // Initialise the event queue
    memset(&wireless_event_queue, 0, sizeof(wireless_event_queue));
    wireless_event_queue_head = 0;
    wireless_event_queue_tail = 0;
}

bool wireless_event_enqueue(wireless_event_t event) {
    uint8_t next = (wireless_event_queue_head + 1) % WT_EVENT_QUEUE_SIZE;
    if (next == wireless_event_queue_tail) {
        /* Override the first report */
        wireless_event_queue_tail = (wireless_event_queue_tail + 1) % WT_EVENT_QUEUE_SIZE;
    }
    wireless_event_queue[wireless_event_queue_head] = event;
    wireless_event_queue_head                       = next;
    return true;
}

static inline bool wireless_event_dequeue(wireless_event_t *event) {
    if (wireless_event_queue_head == wireless_event_queue_tail) {
        return false;
    }
    *event                    = wireless_event_queue[wireless_event_queue_tail];
    wireless_event_queue_tail = (wireless_event_queue_tail + 1) % WT_EVENT_QUEUE_SIZE;
    return true;
}

/*
 * Bluetooth init.
 */
void wireless_init(void) {
    wireless_state = WT_INITIALIZED;
    pincodeEntry = false;
    reconnect_requested = false;

    wireless_event_queue_init();
#ifndef DISABLE_REPORT_BUFFER
    report_buffer_init();
#endif
    indicator_init();
#ifdef BLUETOOTH_INT_INPUT_PIN
    gpio_set_pin_input_high(BLUETOOTH_INT_INPUT_PIN);
#endif

    battery_init();
    lpm_init();
#if HAL_USE_RTC
    rtc_timer_init();
#endif
}

/*
 * Bluetooth trasponrt init. Bluetooth module driver shall use this function to register a callback
 * to its implementation.
 */
void wireless_set_transport(wt_func_t *transport) {
    if (transport) memcpy(&wireless_transport, transport, sizeof(wt_func_t));
}

/*
 * Enter pairing with current host index
 */
void wireless_pairing(void) {
    if (battery_is_critical_low()) return;

    wireless_pairing_ex(0, NULL);
    wireless_state = WT_PARING;
}

/*
 * Enter pairing with specified host index and param
 */
void wireless_pairing_ex(uint8_t host_idx, void *param) {
    kc_printf("wireless_pairing_ex %d\n\r", host_idx);
    if (battery_is_critical_low()) return;

    wireless_exit_bluetooth_pin_code_entry();
    report_buffer_init();
    if (wireless_transport.pairing_ex) wireless_transport.pairing_ex(host_idx, param);
    wireless_state = WT_PARING;

    host_index = host_idx;
}

/*
 * Initiate connection request to paired host
 */
static uint32_t reconnect_clock(void) {
#if HAL_USE_RTC
    /* QMK's timer cannot measure time across MCU STOP: it is frozen through a
     * radio-only wake, and otherwise jumps ahead by a whole 32-bit tick wrap
     * (about 11.9 hours) when halInit() restarts TIM2 from zero. The radio's
     * attempt timer and this RTC keep running. */
    return rtc_timer_read32();
#else
    return timer_read32();
#endif
}

static void reconnect_begin(uint16_t timeout) {
    reconnect_requested = true;
    reconnect_time = reconnect_clock();
    reconnect_timeout = (uint32_t)(timeout ? timeout : K1_RECONNECT_SECONDS) * 1000 + K1_RECONNECT_GRACE_MS;
}

void wireless_connect_sent(void) {
    /* A deferred wake or queued SPI write must not consume the radio's
     * attempt window before CONNECT has actually reached the interface. */
    if (wireless_state == WT_RECONNECTING) reconnect_time = reconnect_clock();
}

void wireless_connect(void) {
    /*  Work around empty report after wakeup, which leads to reconneect/disconnected loop */
    if (battery_is_critical_low() || timer_read32() == 0) return;
    if (wireless_state == WT_RESET || wireless_state == WT_CONNECTED || wireless_state == WT_PARING) return;
    /* Do not retry an attempt whose wake, configuration or SPI write is still
     * pending. Initial requests may queue behind boot configuration as before. */
    if (wireless_state == WT_RECONNECTING && (lkbt51_connect_pending() || lkbt51_io_pending())) return;
    uint32_t wait = wireless_state == WT_RECONNECTING ? reconnect_timeout : 1000;
#if HAL_USE_RTC
    /* This board clocks RTC from uncalibrated LSI (up to 47 kHz), divided by
     * 32768. Allow 50% so even a fast RTC preserves the full radio window. */
    wait += wait / 2;
#endif
    if (reconnect_requested && (uint32_t)(reconnect_clock() - reconnect_time) < wait) return;
    reconnect_begin(0);
    wireless_exit_bluetooth_pin_code_entry();
    report_buffer_init();
    wireless_state = WT_RECONNECTING;
    if (wireless_transport.connect_ex) wireless_transport.connect_ex(0, 0);
}

/*
 * Initiate connection request to paired host with argument
 */
void wireless_connect_ex(uint8_t host_idx, uint16_t timeout) {
    kc_printf("wireless_connect_ex %d\n\r", host_idx);
    if (battery_is_critical_low()) return;

    if (host_idx != 0) {
        /* Do nothing when trying to connect to current connected host*/
        if (host_index == host_idx && wireless_state == WT_CONNECTED) return;

        host_index = host_idx;
        led_state  = 0;
    }
    wireless_exit_bluetooth_pin_code_entry();
    report_buffer_init();
    reconnect_begin(timeout);
    wireless_state = WT_RECONNECTING;
    if (wireless_transport.connect_ex) wireless_transport.connect_ex(host_idx, timeout);
}

/* Initiate a disconnection */
void wireless_disconnect(void) {
    kc_printf("wireless_disconnect\n\r");
    wireless_exit_bluetooth_pin_code_entry();
    report_buffer_init();
    if (wireless_transport.disconnect) wireless_transport.disconnect();
}

/* Called when the BT device is reset. */
static void wireless_enter_reset(uint8_t reason) {
    kc_printf("wireless_enter_reset\n\r");
    wireless_exit_bluetooth_pin_code_entry();
    wireless_state = WT_RESET;
    report_buffer_init();
    wireless_enter_reset_kb(reason);
}

/* Enters discoverable state. Upon entering this state we perform the following actions:
 *   - change state to WT_PARING
 *   - set pairing indication
 */
static void wireless_enter_discoverable(uint8_t host_idx) {
    kc_printf("wireless_enter_discoverable: %d\n\r", host_idx);
    wireless_exit_bluetooth_pin_code_entry();
    host_index = host_idx;
    report_buffer_init();

    wireless_state = WT_PARING;
    indicator_set(wireless_state, host_idx);
    wireless_enter_discoverable_kb(host_idx);
}

/*
 * Enters reconnecting state. Upon entering this state we perform the following actions:
 *   - change state to RECONNECTING
 *   - set reconnect indication
 */
static void wireless_enter_reconnecting(uint8_t host_idx) {
    wireless_exit_bluetooth_pin_code_entry();
    host_index = host_idx;
    report_buffer_init();

    kc_printf("wireless_reconnecting %d\n\r", host_idx);
    /* A radio-initiated attempt gets a deadline too. Repeated status packets
     * for the same attempt must not postpone recovery indefinitely. */
    if (wireless_state != WT_RECONNECTING) reconnect_begin(0);
    wireless_state = WT_RECONNECTING;
    indicator_set(wireless_state, host_idx);
    wireless_enter_reconnecting_kb(host_idx);
}

/* Enters connected state. Upon entering this state we perform the following actions:
 *   - change state to CONNECTED
 *   - set connected indication
 *   - enable NKRO if it is support
 */
static void wireless_enter_connected(uint8_t host_idx) {
    kc_printf("wireless_connected %d\n\r", host_idx);
    wireless_exit_bluetooth_pin_code_entry();

    wireless_state = WT_CONNECTED;
    indicator_set(wireless_state, host_idx);
    host_index = host_idx;

    report_buffer_init();
    clear_keyboard();
    /* Explicitly release every report format even if QMK emits no change. */
    report_buffer_init();
    report_buffer_release_all();

    /* Enable NKRO since it may be disabled in pin code entry */
#if defined(NKRO_ENABLE) && !defined(WIRELESS_NKRO_ENABLE)
    keymap_config.nkro = false;
#endif

    wireless_enter_connected_kb(host_idx);
    if (battery_is_empty()) {
        indicator_battery_low_enable(true);
    }
    if (wireless_transport.update_bat_level) wireless_transport.update_bat_level(battery_get_percentage());
    lpm_timer_reset();
}

/* Enters disconnected state. Upon entering this state we perform the following actions:
 *   - change state to DISCONNECTED
 *   - set disconnected indication
 */
static void wireless_enter_disconnected(uint8_t host_idx, uint8_t reason) {
    kc_printf("wireless_disconnected %d, %d\n\r", host_idx, reason);
    wireless_exit_bluetooth_pin_code_entry();

    uint8_t previous_state = wireless_state;
    led_state              = 0;
    if (get_transport() & TRANSPORT_WIRELESS)
        led_update_kb((led_t)led_state);

    wireless_state = WT_DISCONNECTED;

    if (previous_state == WT_CONNECTED) {
        lpm_timer_reset();
        indicator_set(WT_SUSPEND, host_idx);
    } else {
        indicator_set(wireless_state, host_idx);
    }

#ifndef DISABLE_REPORT_BUFFER
    report_buffer_init();
#endif
    retry = 0;
    wireless_enter_disconnected_kb(host_idx, reason);

    indicator_battery_low_enable(false);
}

/* Enter pin code entry state. */
static void wireless_enter_bluetooth_pin_code_entry(void) {
    if (wireless_state != WT_PARING || pincodeEntry) return;
    report_buffer_init();
#if defined(NKRO_ENABLE)
    keymap_config.nkro = FALSE;
#endif
    pincodeEntry = true;
    wireless_enter_bluetooth_pin_code_entry_kb();
}

/* Exit pin code entry state. */
static void wireless_exit_bluetooth_pin_code_entry(void) {
    if (!pincodeEntry) return;
    /* PIN reports belong only to this pairing attempt, including retries. */
    pincodeEntry = false;
    report_buffer_init();
#if defined(NKRO_ENABLE) || defined(WIRELESS_NKRO_ENABLE)
    keymap_config.raw = eeconfig_read_keymap();
#endif
    wireless_exit_bluetooth_pin_code_entry_kb();
}

bool wireless_is_pincode_entry(void) {
    return wireless_state == WT_PARING && pincodeEntry;
}

/* Enters disconnected state. Upon entering this state we perform the following actions:
 *   - change state to DISCONNECTED
 *   - set disconnected indication
 */
static void wireless_enter_sleep(void) {
    kc_printf("wireless_enter_sleep %d\n\r", wireless_state);
    wireless_exit_bluetooth_pin_code_entry();

    led_state = 0;
    report_buffer_init();

    if (wireless_state == WT_CONNECTED || wireless_state == WT_PARING || wireless_state == WT_RECONNECTING) {
        wireless_state = WT_SUSPEND;
        kc_printf("WT_SUSPEND\n\r");
        lpm_timer_reset();

        wireless_enter_sleep_kb();
        indicator_set(wireless_state, 0);
        indicator_battery_low_enable(false);
    }
}

__attribute__((weak)) void wireless_enter_reset_kb(uint8_t reason) {}
__attribute__((weak)) void wireless_enter_discoverable_kb(uint8_t host_idx) {}
__attribute__((weak)) void wireless_enter_reconnecting_kb(uint8_t host_idx) {}
__attribute__((weak)) void wireless_enter_connected_kb(uint8_t host_idx) {}
__attribute__((weak)) void wireless_enter_disconnected_kb(uint8_t host_idx, uint8_t reason) {}
__attribute__((weak)) void wireless_enter_bluetooth_pin_code_entry_kb(void) {}
__attribute__((weak)) void wireless_exit_bluetooth_pin_code_entry_kb(void) {}
__attribute__((weak)) void wireless_enter_sleep_kb(void) {}

/*  */
static void wireless_hid_set_protocol(bool report_protocol) {
    wireless_report_protocol = false;
}

uint8_t wreless_keyboard_leds(void) {
    if (wireless_state == WT_CONNECTED) {
        return led_state;
    }

    return 0;
}

extern keymap_config_t keymap_config;

static bool bytes_pressed(const uint8_t *data, size_t length) {
    for (size_t i = 0; i < length; i++) if (data[i]) return true;
    return false;
}

void wireless_send_keyboard(report_keyboard_t *report) {
    if (battery_is_critical_low()) return;

    if (wireless_state == WT_PARING && !pincodeEntry) return;

    if (wireless_state == WT_CONNECTED || (wireless_state == WT_PARING && pincodeEntry)) {
        if (wireless_transport.send_keyboard) {
#ifndef DISABLE_REPORT_BUFFER
            bool empty = report_buffer_is_empty();

            report_buffer_t report_buffer;
            report_buffer.type = REPORT_TYPE_KB;
            memcpy(&report_buffer.keyboard, report, sizeof(report_keyboard_t));
            report_buffer_enqueue(&report_buffer);

            if (empty)
                report_buffer_task();
#else
            wireless_transport.send_keyboard(&report->mods);
#endif
        }
    } else if (report->mods || bytes_pressed(report->keys, sizeof(report->keys))) {
        wireless_connect();
    }
}

void wireless_send_nkro(report_nkro_t *report) {
    if (battery_is_critical_low()) return;

    if (wireless_state == WT_PARING && !pincodeEntry) return;

    if (wireless_state == WT_CONNECTED || (wireless_state == WT_PARING && pincodeEntry)) {
        if (wireless_transport.send_nkro) {
#ifndef DISABLE_REPORT_BUFFER
            bool empty = report_buffer_is_empty();

            report_buffer_t report_buffer;
            report_buffer.type = REPORT_TYPE_NKRO;
            memcpy(&report_buffer.nkro, report, sizeof(report_nkro_t));
            report_buffer_enqueue(&report_buffer);

            if (empty)
                report_buffer_task();
#else
            wireless_transport.send_nkro(&report->mods);
#endif
        }
    } else if (report->mods || bytes_pressed(report->bits, sizeof(report->bits))) {
        wireless_connect();
    }
}

void wireless_send_mouse(report_mouse_t *report) {
    if (battery_is_critical_low()) return;
    if (wireless_state == WT_CONNECTED) {
        report_buffer_t queued = {.type = REPORT_TYPE_MOUSE, .mouse = *report};
        report_buffer_enqueue(&queued);
        report_buffer_task();
    } else if (report->buttons || report->x || report->y || report->v || report->h) {
        wireless_connect();
    }
}

void wireless_send_system(uint16_t data) {
    if (data && (data < 0x81 || data > 0x83)) return;
    if (wireless_state == WT_CONNECTED) {
        report_buffer_t queued = {.type = REPORT_TYPE_SYSTEM, .system = data};
        report_buffer_enqueue(&queued);
        report_buffer_task();
    } else if (data) {
        wireless_connect();
    }
}

void wireless_send_consumer(uint16_t data) {
    if (wireless_state == WT_CONNECTED) {
        report_buffer_t queued = {.type = REPORT_TYPE_CONSUMER, .consumer = data};
        report_buffer_enqueue(&queued);
        report_buffer_task();
    } else if (data) {
        wireless_connect();
    }
}

void wireless_send_extra(report_extra_t *report) {
    if (battery_is_critical_low()) return;

    if (report->report_id == REPORT_ID_SYSTEM) {
        wireless_send_system(report->usage);
    } else if (report->report_id == REPORT_ID_CONSUMER) {
        wireless_send_consumer(report->usage);
    }
}

void wireless_release_all(void) {
    if (wireless_state == WT_CONNECTED) report_buffer_release_all();
}

/* Explicit transport/power transitions may wait briefly for release ACKs.
 * Regular report sending remains asynchronous. A dead link cannot be forced
 * to acknowledge, so transitions still have a bounded completion time. */
bool wireless_flush(uint16_t timeout) {
    uint32_t started = timer_read32();
    while (wireless_state == WT_CONNECTED && (!report_buffer_is_empty() || report_buffer_get_retry())) {
        if (timer_elapsed32(started) >= timeout) return false;
        wireless_transport.task();
        wireless_event_task();
        report_buffer_task();
        wait_ms(1);
    }
    return report_buffer_is_empty() && !report_buffer_get_retry();
}

void wireless_low_battery_shutdown(void) {
    indicator_battery_low_enable(false);
    clear_keyboard();
    wireless_release_all();
    wireless_flush(500);
    wireless_disconnect();
}

void wireless_event_task(void) {
    wireless_event_t event;
    while (wireless_event_dequeue(&event)) {
        switch (event.evt_type) {
            case EVT_RESET:
                wireless_enter_reset(event.params.reason);
                break;
            case EVT_CONNECTED:
                wireless_enter_connected(event.params.hostIndex);
                break;
            case EVT_DISCOVERABLE:
                wireless_enter_discoverable(event.params.hostIndex);
                break;
            case EVT_RECONNECTING:
                wireless_enter_reconnecting(event.params.hostIndex);
                break;
            case EVT_DISCONNECTED:
                wireless_enter_disconnected(event.params.hostIndex, event.data);
                break;
            case EVT_BT_PINCODE_ENTRY:
                wireless_enter_bluetooth_pin_code_entry();
                break;
            case EVT_EXIT_BT_PINCODE_ENTRY:
                wireless_exit_bluetooth_pin_code_entry();
                break;
            case EVT_SLEEP:
                wireless_enter_sleep();
                break;
            case EVT_HID_INDICATOR:
                led_state = event.params.led;
                break;
            case EVT_HID_SET_PROTOCOL:
                wireless_hid_set_protocol(event.params.protocol);
                break;
            case EVT_CONECTION_INTERVAL:
                report_buffer_set_inverval(event.params.interval);
                break;
            default:
                break;
        }
    }
}

void wireless_task(void) {
    bool radio_pending = !gpio_read_pin(LKBT51_INT_INPUT_PIN);
    wireless_transport.task();
    /* Scan keys/housekeeping while the module wakes, but do not send battery
     * queries or enter MCU STOP before the deferred connect has been sent. */
    if (lkbt51_connect_pending()) {
        lpm_timer_reset();
        return;
    }
    wireless_event_task();
#ifndef DISABLE_REPORT_BUFFER
    report_buffer_task();
#endif
    indicator_task();
    keychron_wireless_common_task();
    battery_task();
    /* Negotiation must not delay key reports, events or indications. Only STOP
     * waits for capability probes and deferred control traffic to finish. */
    if (lkbt51_io_pending() || radio_pending) {
        /* Pending controls prevent STOP; completing them is not new user
         * activity and must not add a fresh one-second wake tail. A received
         * event also gets a complete following main-loop pass for host LEDs,
         * RGB, and other QMK tasks to observe the new state before STOP. */
        return;
    }
    lpm_task();
}

void send_string_task(void) {
    if ((get_transport() & TRANSPORT_WIRELESS) && wireless_get_state() == WT_CONNECTED) {
        wireless_transport.task();
#ifndef DISABLE_REPORT_BUFFER
        report_buffer_task();
#endif
    }
}
wt_state_t wireless_get_state(void) {
    return wireless_state;
};

bool process_record_wireless(uint16_t keycode, keyrecord_t *record) {
    if (get_transport() & TRANSPORT_WIRELESS) {
        lpm_timer_reset();

        if (battery_is_empty() && wireless_get_state() == WT_CONNECTED && record->event.pressed) {
            indicator_battery_low_enable(true);
        }
    }

    if (!process_record_keychron_wireless(keycode, record)) return false;

    return true;
}

uint8_t wireless_get_host_index(void) {
    return host_index;
}
