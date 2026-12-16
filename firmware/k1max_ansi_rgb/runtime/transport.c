/*/* Copyright 2022 ~ 2025 @ lokher (https://www.keychron.com)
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
#include "indicator.h"
#include "lpm.h"
#include "mousekey.h"
#if defined(PROTOCOL_CHIBIOS)
#    include <usb_main.h>
#endif
#include "transport.h"
#include "lkbt51.h"
#include "keychron_log.h"
#include "lighting.h"

#ifndef REINIT_LED_DRIVER
#    define REINIT_LED_DRIVER 0
#endif

#if defined(PROTOCOL_CHIBIOS)
extern host_driver_t chibios_driver;
#endif
extern host_driver_t   wireless_driver;
extern keymap_config_t keymap_config;
extern wt_func_t       wireless_transport;

static transport_t transport = TRANSPORT_NONE;

#ifdef NKRO_ENABLE
nkro_t nkro = {false, false};
#endif

static void transport_changed(void);

__attribute__((weak)) void bt_transport_enable(bool enable) {
    if (enable) {
        keychron_log("transport:bt enable");
        // if (host_get_driver() != &wireless_driver) {
        host_set_driver(&wireless_driver);

        /* Disconnect and reconnect to sync the wireless state
         * TODO: query wireless state to sync
         */
        wireless_disconnect();

        uint32_t t = timer_read32();
        while (timer_elapsed32(t) < 100) {
            wireless_transport.task();
            wait_ms(1);
        }
        // wireless_connect();
        wireless_connect_ex(30, 0);
        // TODO: Clear USB report
        //}
    } else {
        keychron_log("transport:bt disable");
        indicator_stop();
    }
}

__attribute__((weak)) void p24g_transport_enable(bool enable) {
    if (enable) {
        keychron_log("transport:2.4g enable");
        // if (host_get_driver() != &wireless_driver) {
        host_set_driver(&wireless_driver);

        /* Disconnect and reconnect to sync the wireless state
         * TODO: query bluetooth state to sync
         */
        wireless_disconnect();

        uint32_t t = timer_read32();
        while (timer_elapsed32(t) < 100) {
            wireless_transport.task();
            wait_ms(1);
        }
        wireless_connect_ex(P24G_INDEX, 0);
        // wireless_connect();
        //  TODO: Clear USB report
        //}
    } else {
        keychron_log("transport:2.4g disable");
        indicator_stop();
    }
}

__attribute__((weak)) void usb_power_connect(void) {}
__attribute__((weak)) void usb_power_disconnect(void) {}

__attribute__((weak)) void usb_transport_enable(bool enable) {
    if (enable) {
        keychron_log("transport:usb enable");
        if (host_get_driver() != &chibios_driver) {
// #if !defined(KEEP_USB_CONNECTION_IN_WIRELESS_MODE)
//             usb_power_connect();
//             usb_start(&USBD1);
// #endif
            host_set_driver(&chibios_driver);
        }
    } else {
        keychron_log("transport:usb disable");

#if !defined(KEEP_USB_CONNECTION_IN_WIRELESS_MODE)
        usbStop(&USBD1);
        usbDisconnectBus(&USBD1);
        usb_power_disconnect();
#endif
    }
}

static void release_old_transport(void) {
    if (transport == TRANSPORT_NONE) return;
    clear_keyboard();
    if (transport & TRANSPORT_WIRELESS) {
        if (wireless_get_state() == WT_CONNECTED) {
            wireless_release_all();
            if (!wireless_flush(500)) keychron_log("transport:release timeout");
        }
    } else if (transport == TRANSPORT_USB && USB_DRIVER.state == USB_ACTIVE) {
        report_keyboard_t keyboard = {0};
#ifdef KEYBOARD_SHARED_EP
        keyboard.report_id = REPORT_ID_KEYBOARD;
#endif
        report_mouse_t mouse = {0};
#ifdef MOUSE_SHARED_EP
        mouse.report_id = REPORT_ID_MOUSE;
#endif
        report_extra_t extra = {.report_id = REPORT_ID_SYSTEM};
        if (chibios_driver.send_keyboard) chibios_driver.send_keyboard(&keyboard);
#ifdef NKRO_ENABLE
        report_nkro_t nkro_report = {.report_id = REPORT_ID_NKRO};
        if (chibios_driver.send_nkro) chibios_driver.send_nkro(&nkro_report);
#endif
        if (chibios_driver.send_mouse) chibios_driver.send_mouse(&mouse);
        if (chibios_driver.send_extra) {
            chibios_driver.send_extra(&extra);
            extra.report_id = REPORT_ID_CONSUMER;
            chibios_driver.send_extra(&extra);
        }
    }
}

void set_transport(transport_t new_transport) {
    if (transport != new_transport) {
        if (new_transport == TRANSPORT_USB) {
            keychron_log("transport:set usb");
        } else if (new_transport == TRANSPORT_BLUETOOTH) {
            keychron_log("transport:set bt");
        } else if (new_transport == TRANSPORT_P2P4) {
            keychron_log("transport:set 2.4g");
        } else {
            keychron_log("transport:set none");
        }
        release_old_transport();

        transport = new_transport;

        switch (transport) {
            case TRANSPORT_USB:
                usb_transport_enable(true);
                bt_transport_enable(false);
                wait_ms(5);
                p24g_transport_enable(false);
                wireless_disconnect();
                lpm_timer_stop();
                break;

            case TRANSPORT_BLUETOOTH:
                p24g_transport_enable(false);
                wait_ms(1);
                bt_transport_enable(true);
                usb_transport_enable(false);
                lpm_timer_reset();
                break;

            case TRANSPORT_P2P4:
                bt_transport_enable(false);
                wait_ms(1);
                p24g_transport_enable(true);
                usb_transport_enable(false);
                lpm_timer_reset();
                break;

            default:
                break;
        }

        transport_changed();
    }
}

transport_t get_transport(void) {
    return transport;
}

#if (REINIT_LED_DRIVER)
/* Changing transport may cause bronw-out reset of led driver
 * withoug MCU reset, which lead backlight to not work,
 * reinit the led driver workgound this issue */
static void reinit_led_drvier(void) {
    /* Wait circuit to discharge for a while */
    wait_ms(100);

#    ifdef LED_MATRIX_ENABLE
    led_matrix_init();
#    endif
#    ifdef RGB_MATRIX_ENABLE
    k1_rgb_reinitialize_driver();
#    endif
}
#endif

void transport_changed(void) {
    keychron_log("transport:changed");
    indicator_init();

#if (REINIT_LED_DRIVER)
    /* QMK already initialized the driver before the first transport choice. */
    static bool transport_initialized;
    if (transport_initialized) reinit_led_drvier();
    transport_initialized = true;
#endif

#if defined(RGB_MATRIX_ENABLE) && defined(RGB_MATRIX_TIMEOUT)
#    if (RGB_MATRIX_TIMEOUT > 0)
    // The wireless state indication will select the connected timeout.
    // Until then the link may be silent, so never inherit USB's infinite one.
    k1_rgb_wait_for_key();
    rgb_matrix_disable_timeout_set(transport == TRANSPORT_USB ? RGB_MATRIX_TIMEOUT_INFINITE : K1_DISCONNECTED_RGB_IDLE_MS);
#    endif
#endif
#if defined(LED_MATRIX_ENABLE) && defined(LED_MATRIX_TIMEOUT)
#    if (LED_MATRIX_TIMEOUT > 0)
    led_matrix_disable_timeout_set(LED_MATRIX_TIMEOUT_INFINITE);
    led_matrix_disable_time_reset();
#    endif
#endif
}

void usb_remote_wakeup(void) {
    if (USB_DRIVER.state == USB_SUSPENDED) {
        keychron_log("transport:usb suspended");
        while (USB_DRIVER.state == USB_SUSPENDED) {
            wireless_pre_task();
            if (get_transport() != TRANSPORT_USB) {
                suspend_wakeup_init_quantum();
                return;
            }
            /* Do this in the suspended state */
            suspend_power_down(); // on AVR this deep sleeps for 15ms
            /* Remote wakeup */
            if (suspend_wakeup_condition()
#ifdef ENCODER_ENABLE
                //|| encoder_read()
#endif
                ) {
                usbWakeupHost(&USB_DRIVER);
                wait_ms(300);
#ifdef MOUSEKEY_ENABLE
                // Wiggle to wakeup
                mousekey_on(KC_MS_LEFT);
                mousekey_send();
                wait_ms(10);
                mousekey_on(KC_MS_RIGHT);
                mousekey_send();
                wait_ms(10);
                mousekey_off((KC_MS_RIGHT));
                mousekey_send();
#else
                set_mods(0x02);
                send_keyboard_report();
                wait_ms(10);
                del_mods(0x02);
                send_keyboard_report();
#endif
            }
        }
        /* Woken up */
        // variables has been already cleared by the wakeup hook
        send_keyboard_report();
#ifdef MOUSEKEY_ENABLE
        mousekey_send();
#endif /* MOUSEKEY_ENABLE */
        usb_event_queue_task();
    }
}
