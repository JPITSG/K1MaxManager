# Timer-assisted matrix scanning

Radio release note: use [custom 0.2.5](radio-updater.md), which fixes installation of the 0.2.4 package referenced in this stage record.

This is the next STM32 optimization from [audit priority 2](bluetooth-power-audit.md). It complements [released-key CPU idle](cpu-idle.md): the CPU can now sleep during column recovery even while keys are held, debounce is running, or reports are queued. The separate radio remains **0.2.4**, and the 24-hour connection timeout is unchanged. Only the keyboard image needs updating for this step.

## Implementation

[runtime/matrix.c](../firmware/k1max_ansi_rgb/runtime/matrix.c) uses QMK's custom-matrix **lite** interface. QMK still owns raw/cooked state, its existing global deferred debounce, and keyboard/user matrix hooks. It receives a complete synchronous frame each time it calls the scanner; no frame-rate limiter, asynchronous backlog or new debounce interval is introduced.

The new sampling path precomputes column port/mode masks at initialization and reads three GPIO ports for the six rows. It changes only each selected column's direction and pull-up bits, preserving other pins with short atomic read/modify/write operations. The low output latch is written before enabling output. The original push-pull type, speed, high-impedance/input-pull-up unselected state and input sampling delay are retained. Every column is released before the next one is driven.

In connected Bluetooth operation without USB power, [app/scan_wait.c](../firmware/k1max_ansi_rgb/app/scan_wait.c) replaces each 10 µs recovery spin with a TIM11 compare event and Cortex-M4 `WFE`. Row-bit bookkeeping runs inside that recovery interval. The compare is set 481 ticks ahead at the board's 48 MHz timer clock, rounding upward so the required 10 µs is not shortened. Counter capture and compare programming share a short system lock to prevent interrupt preemption from placing the compare in the past. The lock ends before waiting.

`SEVONPEND` allows a newly pending timer request to wake `WFE` while its NVIC interrupt remains disabled. Thus there is **no per-column timer ISR or thread context switch**. Other interrupts remain serviceable during the recovery wait. A latched compare flag handles an interrupt that outlasts the interval; spurious events cause another check, not an early return. Pending state is cleared between intervals so each compare can create a fresh wake event. The event register also covers a compare arriving between the flag check and `WFE`.

This mechanism is documented in ST's [PM0214, sections 2.5.2 and 4.4.6](https://www.st.com/resource/en/programming_manual/DM00046982-.pdf), and Arm's [interrupt-latency guide](https://developer.arm.com/community/arm-community-blogs/b/architectures-and-processors-Blog/posts/beginner-guide-on-interrupt-latency-and-interrupt-latency-of-the-arm-cortex-m-processors) describes waking without executing an ISR using SEVONPEND.

TIM11 is enabled only for a synchronous frame and clock-gated afterward. Its register state is reset on acquisition, covering initialization after STOP/`halInit`. The previous SEVONPEND setting and unrelated SCR bits are preserved. The STM32 system timer remains TIM2; SPI1 retains DMA2 streams 0 and 3. No DMA stream or GPIO alternate-function pin is required. TIM11 shares its interrupt vector with TIM1 trigger/commutation, so compile guards reject HAL use of either timer, and runtime checks refuse an enabled/pending vector or an already enabled TIM11 clock.

USB, 2.4 GHz, USB-powered Bluetooth, pairing/reconnect, and unsuitable interrupt/clock ownership contexts use the normal polled recovery delay with the same optimized GPIO scanner. Unrelated interrupt/pending state is left alone. RGB processing, the radio protocol, report queues, battery sampling and both existing sleep policies are unchanged.

## Validation and expected benefit

The sanitized differential harness compiles the pinned original QMK scanner and the new production scanner against the same GPIO model. It compares all 102 matrix positions, all 5,151 pairs, held/repeated frames, releases, and 2,000 randomized NKRO patterns. The timer boundary model exercises early/spurious events, a compare before waiting or at the final-check/WFE boundary, counter wrap, a long interrupt, source/NVIC cleanup, preservation of unrelated GPIO/SCR changes, resource ownership fallbacks and initialization after a simulated STOP. Existing tests still exercise the production debounce, released-key idle, report/transport handling, RGB, radio and STOP paths.

There is no deliberately added scan interval; the 17 required recovery waits remain 10 µs each, rounded upward by at most one timer tick. GPIO mode work is reduced, and some row processing overlaps recovery. These checks establish the software paths and configured intervals, **not measured physical scan latency or current**. Compare full-frame time, input-to-report latency and current against the previous keyboard image on hardware, especially for held modifiers, same-row chords, rapid typing, radio traffic and RGB enabled.

Previously those recovery waits consumed at least 170 µs of CPU spinning per complete scan. Much of that interval is now eligible for shallow CPU sleep, less timer setup, row bookkeeping and unrelated interrupt work. This is a substantial active-duty opportunity, but it is not a measured 170 µs of sleep or a whole-device battery-life percentage. The audit's 2–6 mA MCU reduction remains a target for the combined scheduling/scanning work. Timer/peripheral current and actual typing duty must be included in any measured saving.
