# Bluetooth STM32 CPU idle

Radio release note: use [custom 0.2.5](radio-updater.md), which fixes installation of the 0.2.4 package referenced in this stage record.

This records the first STM32 scheduling stage from [priority 2 of the battery audit](bluetooth-power-audit.md). With Bluetooth connected, USB power absent, and all keys released, the main thread can sleep between required task ticks. A row, radio INT, USB insertion, transport selector or OS selector interrupt makes it runnable immediately. The existing radio 0.2.4 image and 24-hour connected timeout are unchanged. Install the new **keyboard** image; this change needs no additional radio flash if 0.2.4 is already installed.

## Scheduling and wake behavior

[app/idle.c](../firmware/k1max_ansi_rgb/app/idle.c) runs after a complete QMK main-loop iteration, including housekeeping. At the start of that iteration it records the next boundary at which QMK's millisecond timer advances. It yields only the remaining time, accounting for work already performed. A long iteration does not get an extra delay. This is a conservative millisecond deadline ceiling for the current timed tasks, not yet a scheduler that combines every individual task's longer deadline.

The patched ChibiOS timer accessor uses the same offset and overflow normalization as `timer_read32()`, including restoration after STOP. It accounts for ChibiOS's round-up conversion from 100 kHz hardware ticks to milliseconds. ChibiOS's existing tickless timeout and WFI idle thread provide shallow CPU sleep; peripheral clocks and QMK time continue running. Actual dispatch also includes normal interrupt/scheduler and task execution time. No new hardware timer or periodic 100 kHz interrupt is introduced.

The entry gate rejects pending raw or debounced keys, unsettled debounce, queued or retrying reports, radio control/wake negotiation, diagnostics export, and RGB frames that are due or unfinished. These paths continue running without an inserted idle interval. Pairing, reconnect, wired mode, 2.4 GHz and USB-powered operation retain the normal loop. The standard global deferred debounce backend is explicitly selected in `rules.mk`; its timing and algorithm are unchanged.

For released-key detection, all 17 columns are temporarily driven low and row interrupts are enabled. Before sleeping, code checks the row/radio levels, switch changes, and a latched callback flag under the system lock. ChibiOS atomically publishes the main thread's wake reference and suspends it, so an edge after the final check can wake the thread. On return, the owned events are disabled, all columns return to their original input/pull-up mode, and the existing 10 µs row recovery delay runs once before scanning resumes. This does not alter the scanner's per-column settling delay.

The 11 wake inputs have distinct STM32 EXTI indices. An already enabled EXTI line prevents this idle attempt; the code does not take over its handler. The existing deeper STOP entry, wake restoration, activity timers and one-second STOP gate are independent of this path. RGB PWM, stored settings, effects and overlays remain available, and unfinished render chunks/flushes keep running until complete.

## Expected benefit and limits

This replaces repeated empty scans with sleep during the gaps between keys and during the first second of a pause before STOP. A normal empty scan already spends 170 µs in its column recovery waits, plus GPIO and task work. With one scan/task iteration per millisecond and interrupt wake on a new key, there is room to eliminate a substantial fraction of the former busy time. Event setup, teardown, other threads and active tasks reduce that opportunity.

For illustration, if scan/tasks plus wake bookkeeping take 0.3–0.5 ms per eligible millisecond, the main thread can be blocked for the remaining 50–70%. This is a duty-cycle calculation, **not a measured CPU duty or battery saving**. The audit's 2–6 mA MCU target covers the broader scheduling/scanner work; it should not be attributed to this first stage alone. Whole-day benefit depends especially on how often all keys are released. Held modifiers, overlapping keystrokes and report retries still prevent this between-iteration idle path. The subsequent timer-assisted scanner can sleep the CPU inside each recovery interval during those periods.

The subsequent [timer-assisted scanner](matrix-scanner.md) addresses held-key periods with the same settling/debounce policy and no added scan interval. This change does not reduce Bluetooth connection-event attendance or RF power, change battery sampling/reporting, or modify the radio's retention timeout.

## Validation

The sanitized host suite compiles the production idle implementation, patched QMK timer and actual selected debounce backend. Its ChibiOS/GPIO boundary model checks all 102 matrix positions; key/radio/USB/mode/OS events before arming, during setup, after the final level read and during suspension; a pulse whose interrupt was already serviced; EXTI ownership; column restoration; pending-work gates; consumed/short deadlines; timer offset, wrap and STOP restoration. The complete production RGB renderer harness checks its idle guard at due/start/render/flush/wait states. The existing report, transport, STOP, radio and application regressions also pass.

The pinned Arm build and generated source archive contain the six reproducible QMK patches and new runtime/tests. They depend on no local analysis directory or machine-specific installation path. Current artifact sizes and hashes are in [manifest.json](../dist/manifest.json) and [SHA256SUMS](../dist/SHA256SUMS).

Hardware current, interrupt-to-report latency and electrical settling have not been measured. Compare battery-supply current with the preceding 0.2.4 keyboard build using the same radio, host, RGB setting and typing workload. Exercise first presses after short pauses, held modifiers/chords, rapid repeats, macros, Fn/Caps/RGB, mode/OS switches, USB insertion and deeper STOP wake. Verify the existing 24-hour connected behavior separately. Host simulation does not establish those physical results.
