# Radio suspend during Bluetooth use — custom 0.2.5

This page records the 0.2.5 suspend implementation. The **0.2.7** recovery build restored those executable bytes after [0.2.6 idle wake failures](idle-recovery.md). **0.2.8** additionally corrects [READY handling after retained Caps status](caps-lock-recovery.md); deep retention stays disabled. Radio [0.3.0](bluetooth-link.md#phase-2-on-a-keyboard) retains these changes and supports Bluetooth RGB and [staging](wireless-staging.md). Use the current images and [update guide](radio-updater.md) for new installations. The image offsets, combinations and installation evidence below describe 0.2.5.

### Update traffic in 0.3.2

An encrypted 20-byte `D3` request on the connected Phase 2 link now refreshes a short active period even if SPI is busy. The same radio power routine selects manual latency zero for update traffic and keeps ordinary suspend enabled between required events. No HID reports are injected. RGB commands leave this timing alone. The inactivity counter and the 24-hour timeout are unchanged.

The last byte of the cleared alignment word at `0x849C7B` holds the high byte of the 16 MHz hardware tick with its low bit set. Zero is reserved for inactive. The policy compares the timestamp modulo 256, clears it on expiry and resumes the original idle selection. The quantized interval is approximately 4.2 to 6.3 seconds after the last update request. It costs no periodic wakeups. The [Windows startup sequence](windows-updater.md#starting-from-idle) also helps before that first packet arrives.

### Original suspend policy

This implements priority 1 of the [Bluetooth power audit](bluetooth-power-audit.md): allow the radio CPU to suspend between required Bluetooth events during typing. The old policy keeps it awake for more than five seconds after HID activity and imposes a further 3.5-second quiet period after SPI commands. The new policy uses actual pending-work checks for a connected Bluetooth link after the keyboard explicitly negotiates the new wake protocol.

The 24-hour timeout encoding and both timeout readers are unchanged. Connection interval requests, requested peripheral latency, supervision timeout, RF power, battery sampling/notifications, RGB features and the STM32 scan/STOP policy are unchanged. Active manual latency is explicitly zero; the existing idle flag selects manual latency 30. Deep retention remains disabled. A key activity flag clears manual latency and the suspend mask **before** the controller loop runs, so the previous idle setting cannot delay handling newly received input.

Custom 0.2.5 corrects the image alignment that prevented 0.2.4 from activating. A physical K1 Max accepted the full transfer, final CRC/identity check and activation command on 2026-09-08; fresh USB version queries returned 0.2.5. See [the updater diagnosis](radio-updater.md). This does not establish wake latency, RF reliability, current savings or 24-hour connected retention.

## Files and installation

Build with the existing public workflow:

```sh
python3 scripts/patch_radio.py --download
./build.sh --toolchain /path/to/arm-gnu-toolchain
SANITIZE=1 python3 scripts/manage.py test
python3 scripts/package.py
```

The radio patch uses Python's standard library and the exact public vendor 0.2.2 image identified in [radio-timeout.md](radio-timeout.md). It emits the reviewed instructions from [radio_sleep.py](../scripts/radio_sleep.py); no local SDK, decompiler or proprietary assembler is needed. The original hash, every overwritten instruction, resulting image length, CRC and output hash are checked. The manifest records entry points and edit offsets.

Install **both** `k1max_ansi_rgb.bin` and `keychron_spi_tmode_fw0.2.5_idle24h.bin` using their respective flashing procedures. The radio is a separate update, not part of the STM32 binary. After power cycling, the radio updater's **Get Version** should report **0.2.5**, incremented from custom 0.2.3. This is a custom build based on vendor 0.2.2.

| Combination | Behavior |
|---|---|
| New keyboard + custom radio 0.2.5 | Negotiates READY, then enables active Bluetooth suspend; retains 24 hours. |
| Previous keyboard + custom radio 0.2.5 | Original radio power policy; retains the timeout extension. |
| New keyboard + custom radio 0.2.3 | Three bounded capability probes; original power policy and 24-hour timeout. |
| New keyboard + stock radio 0.2.2 | Unsupported probes are ignored; original power policy and the existing 12-hour fallback. |

Protocol state is volatile. Radio reset clears it and the keyboard renegotiates after sending its normal configuration. STM32 STOP retains the keyboard's readiness state. The updater/reboot commands themselves use READY; after entering the vendor updater/reboot path, the keyboard returns to its existing SPI protocol. This transition and recovery require physical validation too.

## Negotiation and SPI wake

New command `0x4C` has the exact six-byte payload `4C 4B 31 50 4D phase` (`K1PM`). The existing query-response framing carries eight data bytes: request sequence, `4C`, status zero, `K1PM`, and phase.

1. Phase 1 arms READY support and replies. The radio retains its original suspend policy.
2. Only a matching sequence, exact length, magic and phase response makes the keyboard start waiting for READY. It then sends phase 2 using that handshake.
3. Phase 2 enables active Bluetooth suspend. The radio rejects phase 2 before phase 1. Repeated phase 1 cannot downgrade an already active phase 2; repeated phase 2 is safe if its response was lost. Phase 0 is an explicit disable command, reserved for maintenance.

There are at most three probes per phase, 250 ms apart. If phase 2 responses are lost, the keyboard retains READY handling even after its probes stop, since the radio may already have enabled suspend.

For normal SPI transfers, the keyboard selects the radio and holds CS/wake low without clocking data. An awake radio asserts its existing INT line as READY. An already pending real notification also means the radio is awake: the new sleep gate prohibits sleeping with that notification outstanding. The keyboard polls at 10 µs intervals, with a 2 ms deadline; it begins the transfer as soon as READY is low, with no fixed setup delay when readiness is already signaled.

A timeout sends no SPI data. Keyboard/NKRO/media/system/mouse reports remain in the existing retry buffer with their transaction identity. Control commands use an eight-entry FIFO, drained by the radio task in order; a full FIFO applies backpressure rather than overwriting commands. That wait is bounded to 100 ms: if the radio still accepts nothing, the newest command is dropped, so an unresponsive radio cannot stop key scanning, the mode switch or USB. Pending negotiation and control work prevent STM32 STOP; capability negotiation does not block report delivery, event processing or indications. A failed read returns an empty buffer.

READY does not consume or replace a genuine radio event. GPIO changes are serialized against interrupts, and a separate ownership byte records synthetic assertions. The SPI ISR releases a synthetic READY after the transfer, preserving genuine pending notifications. Before asserting synthetic READY, the patch clears the idle 64-byte SPI TX copy; this makes a read during the short interval between CS release and ISR handling empty, rather than replaying an old ACK. Authoritative vendor status and pending replies are preserved.

The 0.2.8 correction handles a missing case in that original implementation: the vendor read ISR can raise INT while status is still retained for retransmission. When selected, the updated routine asserts READY for that genuine pending status without clearing its TX copy or claiming synthetic ownership. The STM32 also checks the request sequence on report ACKs, since genuine status copying can replay a cached framed ACK. See [the Caps investigation](caps-lock-recovery.md) for the reproductions and paired fixes.

## Radio checks and exact edits

The original Bluetooth power routine still runs, maintaining activity counters, idle flags and other connection states. The extension overrides its mask only for negotiated phase 2 and connected Bluetooth state 5. It allows ordinary suspend, mask 3, only when:

- CS is high and the radio INT output is high;
- no SPI hardware interrupt is pending and all six receive slots are empty;
- the vendor transmit/status predicate reports no pending reply;
- OTA, pairing/procedure and link-settling guards are clear;
- the vendor 50 ms transition guard has expired, using unsigned elapsed time.

The sleep-entry callback arms **level-low CS/PAD wake for short windows too**. Immediately before calling the original CPU sleep function, the patch masks interrupts and checks SPI/CS/notification work again. Busy work aborts that sleep attempt. The caller's arguments, stack, preserved registers and previous interrupt state survive both paths. Since the keyboard holds CS low until readiness, a request arriving after the final check remains asserted as a PAD wake source. The existing radio wake/clock/RF restoration remains in place.

The SPI handshake applies to both radio operating modes, so readiness servicing also runs in the 2.4 GHz loop and its existing sleep entry uses the final pending-work gate. Its connected power policy is not replaced. The deep-disconnected sleep entry uses the same gate to avoid consuming an in-flight command at that boundary.

| Original image offset | Edit |
|---|---|
| `0x11BE`, `0x1216` | Wrap the existing activity getter to service READY in both loops; handle fresh activity before controller sleep. |
| `0x103C` | Wrap the existing SPI ISR to release synthetic READY without clearing genuine replies. |
| `0xA3E0` | Wrap the parameter-command dispatcher with the exact `K1PM` extension; delegate existing commands unchanged. |
| `0xD0D2` | Call the original Bluetooth power policy, then apply the negotiated connected suspend policy. |
| `0xC994` | Replace the suspend-entry callback pointer; retain its vendor path without negotiation. |
| `0x37CC`, `0x9368`, `0xC9BE` | Wrap the original CPU sleep calls with the final pending-work check. |
| `0x180C0`–`0x1837B` | Append 700 bytes of code and literals after the existing 32-byte timeout extension. |
| `0x1837C`–`0x1837F` | Four `FF` padding bytes so the CRC is a separate four-byte DFU transfer. |
| `0x18380` | New image CRC32; header length is 99,204 bytes. |

The existing version strings at `0x16BAC`, `0x16E34` and `0x16EF9` now report 0.2.5. All other edits from 0.2.3 are the existing timeout extension, length and CRC.

The new runtime state occupies two bytes of **existing BSS alignment padding**, `0x849C79` (phase) and `0x849C7A` (READY ownership). The startup BSS-end literal is `0x849C79`; its word clear loop clears the word at `0x849C78`, including these bytes. The final vendor object is accessed as a byte at `0x849C78`; existing next-symbol references start at `0x849C7C`. The patch does not relocate vendor state, reuse configuration fields, alter flash settings or add a heap allocation. This placement is specific to the pinned image and is checked against its bytes.

## Validation and expected benefit

The TC32 tests execute the actual emitted instructions with modeled vendor/peripheral boundaries. They cover opt-in phases and malformed commands, every receive slot and busy guard, active/idle latency, fresh activity before controller sleep, transition-timer rollover, synthetic versus real notifications, PAD wake arguments, abort/normal sleep paths, and register/stack/interrupt restoration. Complete-image tests reverse exactly the documented edits to recover the original vendor SHA-256. The existing exhaustive timeout and unsigned 24-hour boundary checks remain.

Sanitized C harnesses exercise delayed/instant readiness, no clocks on timeout, retries and transaction IDs, ordered control queuing, reset cleanup, unsupported radios, configuration compatibility, and updater protocol handoff. The rest of the keyboard regression suite covers its existing behavior.

The audit's **2–5 mA reduction in radio current during ordinary typing** remains a target, not a measurement. If achieved for six work hours, it represents roughly 12–30 mAh/day at the radio's supply, before translating through the board's power supply. It overlaps the maintenance-traffic saving and must not be added to that estimate again. Total keyboard runtime depends on MCU consumption, RF duty and connected-idle wakes.

Physical acceptance should compare this pair with the 0.2.3 baseline using battery-supply current and CS/SCK/INT traces. Verify first-key and release latency around sleep and RF anchors, rapid taps/chords, held modifiers, long macros/queue pressure, mouse/media reports, host LEDs, pairing/PIN and host/transport changes, RGB and battery indications, updater/factory reset, and repeated STOP/radio wake. Confirm no SPI clock precedes readiness and measure the worst observed readiness delay against the 2 ms bound. Retain the previous pair for comparison. Check connected idle through the 24-hour boundary before claiming that the new binary is hardware validated.
