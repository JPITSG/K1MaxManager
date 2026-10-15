// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

/* Radio retention and MCU/RGB sleep are deliberately independent. */
#define K1_CONNECTION_SECONDS (24UL * 60UL * 60UL)
/* LKBT51 0.2.2 idle extension: reserved bytes 24 48 select two-second units.
 * Stock radio firmware ignores the marker and retains a 12-hour timeout.
 * See docs/radio-timeout.md; both firmware images are needed for 24 hours. */
#define K1_RADIO_IDLE_UNIT_SECONDS 2UL
#define K1_RADIO_IDLE_MARKER_1 0x24
#define K1_RADIO_IDLE_MARKER_2 0x48
#define K1_RADIO_IDLE_WIRE_VALUE (K1_CONNECTION_SECONDS / K1_RADIO_IDLE_UNIT_SECONDS)
#define K1_PAIRING_SECONDS 180
#define K1_RECONNECT_SECONDS 5
/* Allow the radio's attempt to finish and its final notification to arrive. */
#define K1_RECONNECT_GRACE_MS 1000UL
#define K1_PAIR_HOLD_MS 2000UL
#define K1_CONNECTED_RGB_IDLE_MS 60000UL
#define K1_DISCONNECTED_RGB_IDLE_MS 20000UL
#define K1_OVERLAY_IDLE_MS 30000UL
#define K1_WIRELESS_FRAME_MS 33
#define K1_USB_FRAME_MS 16
#define K1_LOG_CAPACITY 128

#if K1_CONNECTION_SECONDS != 86400UL
#    error "This firmware requires a 24-hour wireless connected idle timeout"
#endif
