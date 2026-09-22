# Caps feedback and report delivery — custom radio 0.2.8

The reported sequence was Caps on **or** off followed immediately by three A taps: the top-right Caps LED changed promptly, but typing paused and only two taps appeared. Source analysis and instruction tests found two interacting faults in the radio READY handshake and STM32 acknowledgment handling. Both are corrected in this build. Physical confirmation of the reported symptom is still pending; these tests do not emulate the RF link or host operating system.

## Why the LED was immediate but typing stalled

1. The host changes its LED state and the radio publishes a status notification. The STM32 reads it, so the Caps indicator can change immediately.
2. The vendor read interrupt raises INT/READY again, but keeps the status and repeat counter for retransmission. A retained notification therefore does **not** mean that READY is still asserted.
3. The custom READY routine previously assumed that pending vendor status already held INT low. When the STM32 selected the radio to send the next letter, READY could stay high. The STM32's 2 ms attempt timed out, leaving the report queued.
4. The vendor status timer republishes the notification after more than 300 ms. Further status reads can repeat the same condition. This supplies a concrete source of noticeable delay, without assuming the user's initial one-second estimate was exact.

Radio 0.2.8 asserts READY when CS selects the radio even when genuine status remains pending. It preserves the real transmit buffer and leaves ownership with the vendor notification. With CS high it does not force the real interrupt to either state. Interrupt masking, the caller's register/stack state, synthetic READY cleanup and the final sleep-entry guards remain intact.

This path serves both Bluetooth and 2.4 GHz. It is independent of RGB enablement. No Caps delay was added in the key scanner, debounce, lighting or STOP timer; the one-second RUN grace controls eligibility for sleep, not acceptance of keys.

## Why a tap could disappear

The SPI read contains status followed by a framed response. Vendor status copying can leave a previous keyboard ACK in the framed-response area. The STM32 previously accepted an ACK matching the **report type** without checking which request it acknowledged. A repeated ACK for Caps could therefore retire a newer A report, including one whose READY attempt had never succeeded.

The STM32 now tracks the pending report's request sequence and whether it was actually transmitted. Only a matching request sequence and report type can acknowledge it. The outer response-frame sequence belongs to the radio and is not used for this comparison. Timeouts and lost ACKs retain the request identity, including across intervening battery/control commands, to avoid duplicating relative mouse movement on an ordinary retry.

An explicit FIFO-full response needs a different treatment. The vendor dispatcher records the request sequence even when enqueueing fails; resending that sequence gets a duplicate-success reply without retrying the enqueue. After a matching explicit rejection, the STM32 keeps the report queued but assigns its next attempt a fresh sequence. A delayed response for the rejected attempt cannot retire the replacement attempt.

## Evidence and regression coverage

The instruction tests execute these routines from the exact pinned vendor image plus the generated extension:

| Location | Observed behavior |
|---|---|
| `0xA6C4`, `0xA118` | Host LED notification stores status, sets two retransmissions and asserts INT. |
| `0xE90` | SPI-read interrupt releases INT while retaining status/retransmissions. |
| `0xA7E8` | Status retry becomes due after more than 4,800,000 ticks of the 16 MHz clock (300 ms). |
| `0xA1EC` | ACK payload starts with request sequence, command, status and host index. |
| `0xA2A4` | Dispatcher remembers a rejected request and acknowledges its duplicate without enqueueing again. |

The narrow instruction interpreter models peripheral registers and external boundaries; it does not boot the full radio. The dispatcher rejection test models the FIFO result while executing the actual duplicate/ACK decisions. The LED, read-cleanup and READY tests execute the actual respective instructions.

- [Vendor instruction tests](../tests/test_radio_vendor.py) reproduce both Caps states, immediate status reads, the 300 ms timer, cached ACK replay and rejected-ID handling. The selected-CS READY check failed before the fix.
- [READY tests](../tests/test_radio_sleep.py) cover retained status/repeat state with CS selected and unselected, preserving transmit bytes and genuine notification ownership. Existing tests retain coverage of negotiation, sleep-entry races, IRQ state and register restoration.
- [Integrated report tests](../tests/radio_reports.c) link the production wireless state machine, report queue and LKBT51 driver. They run Caps on/off plus three complete A press/release pairs, with and without READY timeouts and cached ACKs, repeatedly crossing transaction-number wrap. The original STM32 driver loses the pending A at the stale-ACK assertion; the correction delivers all three taps and releases in order. Both shared and separate HID endpoint configurations pass.
- [Driver tests](../tests/radio.c) exercise all five report types, wrong-type and old-sequence ACKs of every status, FIFO backoff and retry identity across control traffic.

All **43** test groups pass with `SANITIZE=1`; C harnesses use AddressSanitizer/UndefinedBehaviorSanitizer and warnings as errors. The STM32 build passes with pinned Arm GCC 13.2.1. Full-image checks verify length, CRC, version fields, output SHA-256, absence of retention entry points and reconstruction of the exact original vendor image by reversing the documented edits. The updater C# source compiles under local .NET 8 and passes its device-free CRC/block-ACK self-test; the Windows wrapper and physical transfer have not been rerun for this release.

## Images and power behavior

Both chips have a correction: updating only the STM32 protects reports from stale ACKs but leaves the old READY stall; updating only the radio leaves unsafe ACK matching in the keyboard. Use the paired current images and the [maintenance-capable updater](radio-updater.md). Hardware installation has not been performed for this change.

| Image | Bytes | SHA-256 |
|---|---:|---|
| `dist/k1max_ansi_rgb.bin` | 97,904 | `9bb12c55a37be4140239e202432d1ab722485d6c5e5fad5d6825f73b58133447` |
| `dist/keychron_spi_tmode_fw0.2.8_idle24h.bin` | 99,220 | `0133b4acdab3524d390be7a64fec42f20470a0bb211ebf7b37180abc3e774484` |

Ordinary radio suspend, connection parameters, scan rate, RGB timing, STM32 STOP policy and the 24-hour connected-idle request are unchanged. Deep retention remains disabled. The correction adds no periodic work or deliberate waiting; resolving READY promptly should reduce wasted retries during affected notifications. No battery-life improvement or exact on-device latency is claimed without measurement.

For physical acceptance, repeat Caps on/off followed by three quick A taps during active typing and after idle, with RGB off and on. Verify all taps and releases, immediate indicators and absence of a pause. Exercise NKRO/6KRO, held modifiers, mouse/media reports, macros, all Bluetooth slots, 2.4 GHz and USB switching. Repeat radio/MCU sleep-wake and maintenance recovery checks, and verify the running radio reports 0.2.8 after installation. USB uses a different report path and serves as a useful comparison.
