# Bluetooth battery audit — 2026-09-08

The best opportunities are **allowing the radio CPU to suspend between Bluetooth events during typing**, and **stopping the STM32 from continuously executing the scan/task loop when there is no immediate work**. The radio's battery-query sleep guard and the STM32's long return-to-sleep delay amplify each other. These deserve attention before deeper radio retention or smaller battery notifications.

Implementation update: priority 1 is implemented in the custom **0.2.5** radio (the [0.2.4 package was corrected](radio-updater.md)) and its matching keyboard build; see [radio-sleep.md](radio-sleep.md) for changes, checks and hardware limits. Priority 2 now includes [Bluetooth STM32 CPU idle](cpu-idle.md) and [timer-assisted matrix scanning](matrix-scanner.md), implemented as separate keyboard changes. Priority 4's [STM32 background-wake handling](background-wake.md) is also implemented, preserving battery schedules and avoiding a fresh one-second grace after radio-only wakes. Priority 5's [0.2.6 retention extension](radio-retention.md) was withdrawn after reproducible connected-idle wake failures. The current [0.2.7 recovery build](idle-recovery.md) restores the earlier ordinary-suspend executable. Retention remains research work pending a proven wake path. Radio telemetry coalescing and a general per-task deadline scheduler remain future work. The artifact identities below record the pre-change baseline.

Subsequent correction: [radio 0.2.8 and its matching keyboard build](caps-lock-recovery.md) fix READY stalls and report loss after Caps feedback. The ordinary-suspend policy above is preserved; no battery improvement is claimed without measurement.

The following is the original audit and implementation proposal. No keyboard or radio firmware behavior was changed, built, or flashed for this audit. Current consumption, actual host-negotiated connection parameters, SPI wake timing, and input latency have not been measured on hardware. Estimates below are engineering targets, not measured improvements.

The intended use is Bluetooth, RGB normally off, approximately 5–6 hours of typing/work per day. Preserve the current port's behavior: optional RGB and its effects, brightness and frame timing; Fn/Caps/battery indications; all reports and held-key releases; VIA/macros; pairing and host switching; wired and 2.4 GHz operation; battery protection; and the 24-hour connected-idle timeout. Optimizations must also preserve input responsiveness. A slower scanner or extra first-key delay is not automatically acceptable just because every key eventually arrives.

## Evidence and scope

Reviewed the board's matrix configuration, QMK/ChibiOS scan and scheduling paths, STOP/wake implementation, LED shutdown/rendering, report queues/retries, radio SPI protocol, and battery tasks. In the radio image, traced the Bluetooth application loop, activity counters, power policy and callbacks, connection-parameter requests, battery ADC/notification path, and retention initialization. This is targeted reverse engineering of power-relevant paths, not a complete reconstruction or proof of the proprietary RF stack.

| Audited artifact | Bytes | SHA-256 |
|---|---:|---|
| `dist/k1max_ansi_rgb.bin` | 93,708 | `200e8a4ce31f05368c0866ed26d91bccbcfc6d800fb280a842d270b9408e4ce8` |
| `dist/keychron_spi_tmode_fw0.2.3_idle24h.bin` | 98,500 | `0f447e75f3bd8229eb91b3d77e8614661486edfb1a4454f521321f2f9fc53df0` |

The custom radio identifies TLSR8253F512 / Telink B85 and is based on vendor 0.2.2. Its existing edits are documented in [radio-timeout.md](radio-timeout.md). Addresses below are image/disassembly offsets; RAM addresses are explicitly labeled. These power-related routines are unchanged by the timeout/version patch.

Library function names were recovered by matching instruction bodies against Telink's public `liblt_825x.a`, allowing for relocated literal addresses. The examined SDK tree is `78f5e28b85dc6dcdc37f1904364a1203c97b7dfc` in [Telink's single-connection SDK](https://github.com/telink-semi/tc_ble_single_sdk). This identifies particular matching functions; it does not establish that every part of that SDK matches the vendor build.

| Radio location | Recovered meaning / evidence |
|---|---|
| `0x11C68` | `bls_pm_setManualLatency`: body starts `01 0b 58 21 70 07`; stores a halfword at PM state +10. |
| `0x11C80` | `bls_pm_setSuspendMask`: body starts `01 0b 18 40 70 07`; stores a byte at PM state +0. Both setters reference RAM `0x8452AC`. |
| `0x12810` | `bls_l2cap_requestConnParamUpdate`: matching instruction body stores interval min/max, latency, and supervision timeout. |
| `0xCF2C` | Bluetooth application power policy; the connected path selects suspend mask 0 or 3. |
| `0xA514`–`0xA51E` | Every checksum-valid dispatched SPI frame refreshes the timestamp at RAM `0x844614`. |
| `0xCEBC` | Quiescence predicate; among other guards, rejects sleep for 3.5 seconds after that SPI timestamp. |
| `0xCD50`–`0xCD84`, `0xC30C` | Maintain/reset the connected inactivity counter at RAM `0x844618`. HID command activity reaches this path through `0xA31C`, `0xA968`, and `0xD0BC`. |
| `0xCA9C`, `0x1600` | Initial and subsequent connection-parameter requests. |
| `0xC924`–`0xC938` | Initialize PM and configure retention threshold, early wake, and retained SRAM size. |
| `0xBA30`, `0xB7A8`, `0xD48C` | Battery task, measurement/filtering, and ADC acquisition. |
| `0xC9FC` | Battery Level notification helper; attribute handle `0x16`. |
| `0xEF38` | RF power setter, matching `rf_set_power_level_index`. |

The current radio image's setter signatures, branch constants, quiet-time literal, and connection tables were checked directly against its bytes. Temporary analysis files and the downloaded SDK were removed after the investigation; reproducing the firmware does not depend on them.

## Ranked changes

Savings refer to the affected operating state and component. They overlap; do not add the percentages or count the same radio-awake time twice. Component supply currents must be translated to battery-supply current, including regulator behavior, before using them in a battery-life calculation.

| Priority | Change | Approximate opportunity | Confidence / difficulty |
|---|---|---|---|
| 1 | Radio suspend during active Bluetooth use, with reliable SPI wake | Target roughly **2–5 mA less radio draw** during ordinary typing, depending on event/work duty | High confidence in current blocker; substantial binary/handshake work |
| 2 | STM32 event/deadline scheduling and efficient matrix scanning | Target roughly **2–6 mA less MCU draw** during work; larger reductions during pauses | High confidence in busy paths; significant implementation work to preserve latency |
| 3 | Make maintenance SPI traffic compatible with radio sleep | Removes a **3.5-second radio-awake tail per isolated query**; repeated 3-second queries prevent this guard expiring | High confidence in the interaction; benefit overlaps #1 |
| 4 | Fast return to STOP after non-key radio events | Removes most of a **1-second MCU-awake tail per eligible wake**, plus query-induced radio tails | High confidence in the MCU path; total gain depends on event rate |
| 5 | Enable and validate radio deep retention | Approximately **60 µA reduction in the radio's sleep floor**, before wake overhead | Medium confidence in feasible integration; high validation burden |
| 6 | Sleep the MCU while static LEDs remain displayed | Potentially several mA while a static overlay/effect is visible | Good architectural opportunity; less important with RGB off and no overlay |
| 7 | Align ADC and maintenance work with necessary wakeups | Usually **single-digit to tens of µA** once larger blockers are fixed | Measurement-dependent refinement |
| 8 | Adaptive RF power / optional PHY optimization | Unquantified until RF duty, power setting, and link margin are measured | Exploratory; not needed for the first substantial improvement |

### 1. Radio: permit suspend without slowing the Bluetooth link

At `0xCF50`–`0xCF7A`, the connected power path refuses suspend while the inactivity counter is at most five seconds. Ordinary HID activity resets that counter. Once it exceeds five, the separate quiescence predicate must also pass. On success, the code sets manual latency 30 and suspend mask 3; otherwise it sets mask 0. The latency switches back to zero on activity after the idle state.

Thus frequent typing does not merely cause RF transmissions: it prevents the radio CPU from using the normal suspend path between events. The difference can be large. Telink gives B85/B87 working current as roughly 3–7 mA, suspend current as 60–70 µA, and retention current as 2–3 µA. These are chip operating-state figures, not measurements of this module or complete keyboard. [Telink power-management documentation](https://doc.telink-semi.cn/doc/en/software/res/sdk/ble/tc_ble_en/tc_ble_single_connection_en/#low-power-management)

An established alternative exists in [Telink's remote-control application](https://raw.githubusercontent.com/telink-semi/tc_ble_single_sdk/78f5e28b85dc6dcdc37f1904364a1203c97b7dfc/tc_ble_single_sdk/vendor/ble_remote/app.c): user work keeps normal suspend enabled while manual latency is restricted. That is a useful pattern to adapt to this module's external SPI interface.

Proposed behavior: service pending input immediately, retain the current connection interval, and permit normal suspend between required events when DMA, SPI replies, and controller work are complete. Initially retain manual latency zero during active use and the existing idle latency policy. This isolates CPU sleep savings from changes to host event attendance.

**This needs more than changing a zero to a three.** The suspend-entry callback at `0x15CC` only enables its PAD-wake path when the available sleep window exceeds approximately 5 ms. `0xA948` also disables the wake GPIO in the active path. The keyboard's SPI send path must not start clocking a command before the radio is ready. The current keyboard wake sequence asserts the shared radio CS/wake line during STM32 clock restoration, but active keyboard transfers do not necessarily have that lead time.

The implementation therefore needs a bounded wake/readiness sequence over the existing interface, correct wake arming for short windows, and preservation of SPI/DMA buffers and ACK sequencing. Keep the connected first-report path separate from the existing long reconnect wake procedure. Validate against the existing first-key latency, including presses just before an RF anchor. If normal suspend cannot meet that bound in a particular window, remain awake for that window.

The 2–5 mA target assumes suspend replaces most of the present CPU-busy time; unavoidable RF reception/transmission and packet processing remain. It is not an expectation that total module draw becomes 60 µA while typing.

### 2. STM32: keep the scanner responsive without continuous CPU execution

The current MCU clock is 48 MHz, derived from [mcuconf.h](../firmware/k1max_ansi_rgb/mcuconf.h). [QMK's pinned main loop](https://github.com/Keychron/qmk_firmware/blob/c8b2b237b4ef09765e48cbb5c1fdb0afd164289f/quantum/main.c) continually runs its tasks. On this ARM/ChibiOS build, [`wait_us()`](https://github.com/Keychron/qmk_firmware/blob/c8b2b237b4ef09765e48cbb5c1fdb0afd164289f/platforms/chibios/_wait.h) uses `chSysPolledDelayX`; it spins. Millisecond waits can yield, but that does not make the matrix's microsecond waits sleep.

The ROW2COL matrix has 17 columns. [config.h](../firmware/k1max_ansi_rgb/config.h) sets `MATRIX_IO_DELAY` to 10 µs. The pinned QMK `matrix_output_unselect_delay()` invokes it on every column: **170 µs of busy delay per complete scan**, in addition to selection, GPIO reads, debounce, and other tasks. The current loop repeatedly performs those scans even when they return the same matrix.

The STOP gate in [lpm.c](../firmware/k1max_ansi_rgb/runtime/lpm.c) additionally requires a full second of inactivity, empty raw and debounced matrices, no pending/retry report, and a shut-down LED driver. Any held key, including an unchanged modifier, prevents STOP. The existing WFI-enabled idle thread cannot help while a task remains continuously runnable. ChibiOS already has tickless scheduling here; its configured 100 kHz timer frequency does not imply 100,000 periodic wake interrupts per second.

Implement this in stages:

1. Add a deadline-aware idle opportunity covering scan/debounce, report pacing/retries, QMK timed actions, diagnostics, indicators and RGB. Sleep only until the next actual deadline or external event. Do not add an arbitrary delay to the main loop.
2. Use row interrupts when all keys are released and debounce is settled. Keep scheduled scanning for held keys/chords, since a held row can conceal another key on that row. Preserve the existing matrix sampling/response bound rather than importing another firmware's slower defaults.
3. Reduce the cost of each scan: precomputed GPIO masks, port reads, and, if necessary, timer/DMA-assisted column drive and sampling. A timer/DMA scan can retain settling time without spending those cycles in a CPU spin. Keep high-impedance/unselected-column behavior unless diode topology and electrical settling have been verified.
4. Shorten the released-key STOP delay once the wake path is fast enough; retain shallow sleep where STOP restoration would worsen latency. Preserve QMK time across STOP: the current tick timer stops there, so frequent STOP cannot simply freeze tap/hold, macro, animation, or retry deadlines.

Interrupt-based released-key scanning is established practice; [Zephyr's matrix driver](https://docs.zephyrproject.org/latest/services/input/gpio-kbd.html) uses this design and also documents port-wide access and settling constraints. This is a pattern to bring into the existing QMK port, not a recommendation to replace its feature stack.

[ST's F401 specifications](https://www.st.com/en/microcontrollers-microprocessors/stm32f401vb.html) give 128 µA/MHz with peripherals off and STOP down to 10 µA under specified conditions. They establish why active duty matters, but do not determine this board's current. A 2–6 mA reduction is a development target for the combined scheduling/scan changes, not for a one-line clock change. Lower CPU frequency alone may simply make the same work take longer.

### 3. Radio: separate maintenance traffic from the sleep guard

[battery.c](../firmware/k1max_ansi_rgb/runtime/battery.c) requests voltage with `lkbt51_read_state_reg(0x05, 0x02)` every three seconds while awake and connected; startup sampling can be faster. In the radio, every valid SPI frame refreshes RAM `0x844614`, and `0xCEBC` requires that timestamp to be older than `0x03567E00` ticks. At 16 MHz, that is **3.5 seconds**.

Consequently, three-second requests can continually prevent radio suspend even with no HID changes. With RGB off and the MCU actually in STOP, these polls stop; this is not proof of a permanent overnight poll. The interaction is especially relevant while the MCU remains awake for held keys, overlays, work, or repeated radio events.

Replace the broad seconds-long guard with transaction-completion and pending-work conditions. A cached voltage read should not extend a user-activity sleep delay after its response is safely completed. Keep protection around configuration changes, firmware update, incomplete DMA, queued responses, and real connection transitions. Do not remove the guard indiscriminately.

Retain present battery freshness and low-voltage detection initially. Simply changing the three-second poll to a minute would alter the wall-clock behavior of the existing sample-count thresholds. A later push/cached-battery protocol can avoid redundant queries while preserving fresh samples, charging transitions and threshold handling.

This is part of the radio sleep redesign in #1. Its savings are not an additional 2–5 mA on top of #1 during the same typing period.

### 4. Both chips: avoid amplifying a small radio event into seconds of work

Every completed STOP/wake cycle unconditionally calls `lpm_timer_reset()` at [lpm.c](../firmware/k1max_ansi_rgb/runtime/lpm.c)'s return path. It also reinitializes battery sampling, making a voltage query immediately due. This happens for radio-only wakes as well as key presses. Matrix/debounce initialization and other peripheral restoration also run.

A nonurgent radio event can therefore cause approximately one second of STM32 scanning, followed by the radio's query-induced quiet-time delay. The byte count of the original event badly understates its energy cost.

Introduce wake-reason handling: drain a battery/status event, update necessary state, and return to STOP promptly if no key, report, timed action, or visible indication requires work. Preserve the pre-existing user-activity timestamp. Use a lighter resume path for short sleeps instead of repeatedly rebuilding debounce state and all unrelated peripherals.

As a later coordinated improvement, let the radio retain ordinary battery telemetry until a necessary MCU wake, while continuing autonomous host battery reporting. Urgent low-voltage transitions, host LED output that changes visible Caps behavior, pairing/link changes, and user battery requests must still be serviced promptly. Delegating battery protection requires reproducing the current compensation and threshold timing, including when RGB is enabled; it is not safe to suppress all battery interrupts.

Illustration only: an excess MCU draw of 8 mA for one second, plus radio excess draw of 4 mA for 3.5 seconds, once per minute, costs **6.6 mAh over 18 hours**. The actual event rate is unknown and may be much lower. This example must not be added to a baseline idle measurement that already includes those events.

### 5. Radio: make retention work, then tune its wake margin

The normal connected policy uses mask `3`, enabling advertising/connection suspend without the retention bits defined in Telink's `ll_pm.h`. Retention is nevertheless configured at initialization: 150 ms thresholds, 1,300 µs early wake, and retained low 32 KiB. The inspected setter call sites do not enable the retention mask in the normal Bluetooth application path.

This makes retention a plausible subsequent binary modification. Before enabling it, trace the retention boot path and classify every state item that must survive or be reconstructed: link/security state, activity/24-hour counters, pending reports, SPI DMA descriptors, battery state, RF settings and callback pointers. Referenced RAM includes addresses above the low 32 KiB retention region. Those can be legitimate temporary buffers, but need a proven restoration path. Changing mask 3 to 15 without this analysis is insufficient.

The approximate reduction from ordinary suspend to retention is **60 µA of sleep-state current**, or about **1.08 mAh across 18 hours** before wake overhead. That is useful for long connected idle, but is smaller than saving several mA for six working hours.

After retention is reliable, investigate the 1,300 µs early-wake margin. Telink's example uses smaller margins on supported targets, but that does not prove this module can. For illustration, recovering 900 µs at 5 mA every 350 ms saves about 13 µA. Clock drift, supply, temperature, wake source and missed-event rate determine an acceptable margin. Preserve the current fallback where margin is insufficient.

## Connection parameters and the 24-hour requirement

The radio already requests peripheral latency **30**, not zero. Its interval tables at `0x16F54` and `0x16F64` request these min/max ranges in sequence:

| Table entry | Minimum | Maximum | Requested latency | Requested supervision timeout |
|---|---:|---:|---:|---:|
| 0 | 7.5 ms | 11.25 ms | 30 | 3 s |
| 1 | 11.25 ms | 15 ms | 30 | 3 s |
| 2 / 3 | 15 ms | 22.5 ms | 30 | 3 s |

These are requests, not evidence of the values accepted by a particular host. With latency 30 accepted, the radio can skip up to 30 connection events when appropriate; across these intervals that gives an idle attendance spacing up to approximately 232.5–697.5 ms. An incoming local key can require earlier attendance; that depends on waking the controller and clearing its manual latency restriction in time.

Peripheral latency and connection interval are different controls. The existing short interval should remain, as should existing host-output responsiveness. Increasing the interval or idle latency further can delay keys or host LED updates. The three-second supervision timeout is link-loss detection, and is unrelated to the application's 86,400-second idle-disconnect policy. [Bluetooth Link Layer specification](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-61/out/en/low-energy-controller/link-layer-specification.html)

All primary recommendations keep the existing timeout encoding, getter, counter width and 24-hour value. Keep periodic link maintenance handled by the Bluetooth controller without waking the STM32 for each empty RF event. Do not implement connection retention with synthetic keys, repeated reconnects, or MCU keepalive polling.

## Secondary opportunities and approaches to avoid

**Let static LEDs run autonomously.** The LED driver retains a displayed frame and generates PWM without continual CPU rendering. The current STOP policy requires driver shutdown and inactive overlays. A steady Caps/Fn overlay or static effect could remain visible while the MCU sleeps. Animated effects still need their existing frame deadlines. This preserves RGB function and brightness, but with RGB normally off, it matters primarily during overlays. The driver already uses its hardware shutdown pin for off; there is no unclaimed full-backlight-off saving to count again.

**Schedule ADC work efficiently.** The radio's battery task is paced at roughly one second. Its acquisition path takes eight samples with short timed waits, on the order of 0.7–1 ms in total. The routine disables the sampling buffer/DMA afterward; the examined code does not establish an ADC-left-on bug. At a few mA, that duty represents only several µA. Align work with already-required controller wakeups within existing measurement deadlines, and optimize interrupt consequences before reducing measurement frequency. Host battery notifications are already conditional and sparse; they are not a notification every three seconds.

**Keep CPU sleep possible while waiting for report ACKs.** The reliable queue is an intentional feature. Retry/dequeue deadlines can be serviced by scheduled wakeups; the CPU does not have to spin continuously while waiting. Preserve sequence reuse, ordering, macro capacity and releases. The current retry path backs off after exhaustion; an absent module can still keep the CPU busy because a pending report inhibits STOP. Shallow sleep until the same retry deadline can help without changing delivery policy.

**Adaptive RF power is an experiment, not the first fix.** The RF setter and configuration references are identifiable, but this audit did not establish the live calibrated TX setting or antenna/link margin. A measured strong-link policy with hysteresis and prompt full-power recovery might reduce TX energy; retransmissions can erase that gain. No defensible whole-keyboard percentage is available. Likewise, 2M PHY is worth exploring only if the actual chip/build and host negotiate it successfully with equivalent reliability. Short HID packets retain protocol and wake overhead, so halving PHY airtime does not halve radio power. These approaches must pass the unchanged range and responsiveness requirement.

**Further novel work:** give the two processors an explicit description of pending work and wake deadlines, replacing independent multi-second activity heuristics. Drain complete SPI exchanges before deciding whether either processor must remain awake; carry nonurgent telemetry on an already-required exchange; retain immediate paths for input and visible host changes. RF-anchor-aware scheduling could remove redundant wakeups, but should only move background work initially. Deliberately delaying a key to batch reports can miss an anchor and violate the latency constraint.

Do not prioritize shrinking the report queue, disabling NKRO/features, reducing RGB brightness/frame rate, disconnecting earlier, or forcing longer Bluetooth intervals. Less allocated RAM does not automatically turn off an STM32 SRAM power domain. Existing tickless support, LED frame caching, low-battery shutdown improvements, and removal of redundant boot reinitialization should not be counted as new gains. A whole radio-stack rewrite or moving the keyboard scanner to the radio is also a much larger compatibility/hardware project than these targeted changes require.

## What improvement is credible?

For this usage, I would target **roughly 1.5–2.5 times the current RGB-off battery life** from the combined active-state and wake-tail work. That is a plausible project target, not a forecast: it depends on how much measured energy belongs to the identified paths. Three times or more is a stretch outcome requiring a favorable baseline and successful aggressive MCU scheduling. If regulator/board leakage dominates, firmware gains will be smaller.

Use charge per day rather than adding component percentages:

```text
daily charge (mAh) = work hours × average work current (mA)
                  + connected-idle hours × average idle current (mA)
life multiplier   = original daily charge / improved daily charge
```

These deliberately illustrative scenarios use six working hours and 18 connected-idle hours. Work current includes that period's typing and pauses; idle current includes periodic wakes. None is a measurement or a promised final current.

| Scenario | Work current | Idle current | Charge/day | Life relative to example baseline |
|---|---:|---:|---:|---:|
| Example baseline | 16 mA | 0.30 mA | 101.40 mAh | 1.00× |
| Moderate improvement | 11 mA | 0.18 mA | 69.24 mAh | 1.46× |
| Strong improvement | 7 mA | 0.12 mA | 44.16 mAh | 2.30× |

For context, Keychron specifies a 2,000 mAh battery and around 95 hours of backlight-off wireless use under its lab conditions. Those conditions are not this port, this radio patch, or a six-hour daily workload; that figure should not be used as our measured baseline. [Keychron K1 Max specifications](https://www.keychron.com/products/keychron-k1-max-qmk-via-wireless-custom-mechanical-keyboard?variant=40779458904153)

## Implementation and measurement order

First obtain a battery-supply current trace, with USB power removed, covering quiet connected idle, representative typing, held modifiers/chords, a macro burst, Caps/Fn overlays, and RGB enabled. Correlate current with SPI CS/clock/INT and temporary MCU sleep markers. Capture the host's accepted connection interval and latency. A battery-percentage display is too coarse to distinguish these mechanisms.

Then implement the radio suspend/maintenance changes and the MCU wake-reason improvement as separately measurable changes. Follow with deadline-aware scanning and a faster safe wake path. Add retention after ordinary suspend and SPI wake are reliable; refine ADC/RF scheduling only after the new trace shows where the remaining energy goes. Keep the source overlay, dependency patches and hash-locked radio patch reproducible with the existing public build workflow, without machine paths or host-specific configuration requirements.

Each implementation must compare against the current firmware for first-key and ordinary press/release latency, including boundary timing around sleep/RF events. Exercise held modifiers plus another key on the same row, rapid taps, NKRO, media/system/mouse reports, macros, queue pressure and ACK loss; host LED updates; pairing/PIN entry; every host/transport switch; USB insertion; RGB effects and overlays; battery protection; and recovery from low voltage. Retention work also requires preserved bonds and state across repeated wakes.

Finally verify connected idle through the 24-hour boundary with an available host, and correct activity-counter behavior across MCU STOP, radio retention and timer rollover. Firmware checks and byte-level validation can support that work, but cannot substitute for those timing, RF and current measurements.
