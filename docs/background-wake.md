# Prompt return to STOP after background Bluetooth wakes

Radio release note: use [custom 0.2.5](radio-updater.md), which fixes installation of the 0.2.4 package referenced in this stage record.

This implements the STM32 part of priority 4 in the [battery audit](bluetooth-power-audit.md). A confirmed radio-only wake while Bluetooth is connected no longer starts a new one-second activity grace period. Once necessary work finishes, the MCU can return to STOP. A key, transport/USB change, OS-selector change, or unclassified wake retains the full wake path and ordinary grace period.

Install the new **keyboard** image. The custom radio remains **0.2.4**, byte-for-byte unchanged; it does not need another flash if already installed. The 86,400-second connected timeout, radio connection parameters, RGB settings/effects, report delivery, and input scan/debounce policy are unchanged.

## Wake and service behavior

[lpm.c](../firmware/k1max_ansi_rgb/runtime/lpm.c) installs callbacks atomically with its row/radio/USB/transport wake events. It retains serviced edges as well as checking raw/cooked matrix state, physical row/radio levels, and saved switch levels. A simultaneous or short key edge disqualifies a radio-only wake. Final interrupt-masked entry still aborts for pending work, including edges consumed during setup.

The OS selector keeps the vendor's STOP pull-down, avoiding pull-up current through a closed contact. Its normal pull-up is restored and settled before comparing the selected state on wake. As before, it is not an independent deep-STOP wake source; shallow CPU idle does support its interrupt.

For a radio-only wake, restore clocks, SPI and scanner pins while retaining matrix/debounce state and peripheral initialization. This avoids `halInit()` resetting TIM2 and avoids rebuilding the scanner's debounce state on each background event. Other wake types retain full restoration. This does not introduce a general wall-clock scheduler or change QMK's existing deep-STOP time policy; the one-second grace after user activity stays in place, and unsettled debounce and the timed Siri release explicitly prohibit STOP.

[wireless.c](../firmware/k1max_ansi_rgb/runtime/wireless.c) services events, reports, indications and battery work before considering sleep. Receiving radio data also defers STOP through a following main-loop pass, allowing host LED output, RGB and QMK tasks to observe the new state. Pending control traffic holds the MCU awake without resetting the user-activity timer. A still-low radio INT prevents repeated teardown before remaining frames are drained. Reports/retries, keys, visible overlays, diagnostics and an active LED driver continue to block STOP.

## Battery timing

STOP resume restores battery pins without discarding unread voltage or restarting polling. Query and protection ages survive short sleeps. The RTC is read at sleep entry and resume, never on ordinary task iterations; dates are included so a 24-hour sleep cannot look like zero elapsed time. A changed date or backwards clock conservatively makes a query due. No new periodic wake alarm is installed.

Polling keeps its three-second interval, with the existing faster startup sampling when indications allow. Fresh replies can be evaluated without waiting for another query. Protection has its own paced timestamp, so burst or unsolicited replies cannot repeatedly advance the low-voltage counters, and missing replies do not count. Healthy steady-state telemetry may wait in memory for another natural wake. Pending startup or low-voltage evaluation holds STOP until it is serviced. Thresholds, latches, voltage compensation and radio host-battery reporting are retained.

## Verification and expected benefit

All **30 test groups** pass with sanitized C harnesses. The new production STOP lifecycle harness covers radio-only wake in both OS-selector states, early serviced edges, simultaneous key pulses, USB/transport/OS changes, unknown wakes, 2.4 GHz/disconnected fallback, pending-work guards, callback cleanup, and the unchanged user grace. Battery tests cover repeated 100 ms sleeps, pending readings, burst/missing replies, tick wrap, midnight, a full-day sleep and clock correction. Wireless tests verify the following-loop service opportunity and that control traffic is not counted as activity.

The keyboard image is **96,724 bytes** (992 bytes more than the scanner build), using **18,568 bytes** of static RAM (28 more). Build identities are in `dist/manifest.json` and `dist/SHA256SUMS`.

The saving depends on background wake frequency and remaining service work. Removing 3 mA of excess draw for one second per minute would save about **0.9 mAh over 18 hours**; one such event every ten seconds would save **5.4 mAh**. These are illustrations, not measurements, and exclude radio savings already attributed to 0.2.4. No hardware was flashed. Current traces, first-key timing around background wakes, host LED/RGB behavior, and long connected-idle operation still need hardware validation.
