# Phase 3 — wireless staging test

**Historical test.** The [current Phase 6 diagnostic](wireless-radio.md) uses separate signed test authorization and compressed storage in both running slots. The original protocol below describes the earlier flash-only diagnostic.

**Stage test** sends the bundled 99,588-byte LKBT51 radio image over Bluetooth to reserved storage on the STM32 keyboard. The radio stays in normal Bluetooth mode. The test stops after verification. There is no operation to install the image, change the boot target, enter radio maintenance, erase a sector or reboot.

## First physical test

1. Check both installed versions. The user confirmed the final verification on keyboard **0.0.3** and radio **0.3.0**. The current build retains the diagnostic on Slot A with available storage. Updating over Bluetooth is a separate operation. Use the [wired updater](windows-updater.md) for missing updates. The wireless payload is a second copy of this same radio image.
2. Select this PC's BT slot. Make sure the keyboard is awake and charged to at least 30%. Unplug USB and confirm normal typing. USB power is also allowed, but the transfer always uses Bluetooth.
3. Choose **Stage test** and confirm. Allow several minutes. Avoid typing or changing slots. Radio traffic and flash programming can delay input.
4. After the first few percent, choose **Pause test**. Wait for **Transfer paused** and choose **Resume test**. The Activity log should report a nonzero count already verified. With an interrupted partial page, progress can go back by up to 1,023 bytes. Closing the app requests a pause. After restarting, **Stage test** discovers saved progress.
5. Expect **Signature and SHA-256 verified** at 100% and **Staged image verified. No firmware installed.** The keyboard should stay connected without rebooting. Check typing and both RGB buttons afterward. Save the Activity messages showing the resumed count and final result.

If disconnected, reconnect to the same keyboard and start the test again. A repeated test of an already complete slot rechecks it without rewriting it. For a power refusal, wake the keyboard, allow a few seconds for the battery reading, or connect power. For a capacity, storage, signature or hash error, stop and retain the log. Do not mass-erase the keyboard to clear staging. The USB flash buttons are separate operations.

## Storage boundary

The board linker script limits loadable application data to the first 128 KiB and asserts that staging begins at `0x08020000`. The build also checks the binary size. At runtime the backend checks the linker symbol and the STM32 flash size register, accepting 256, 384 or 512 KiB. Smaller or unknown capacities are refused. See [STM32F401 RM0368, flash organization and programming](https://www.st.com/resource/en/reference_manual/rm0368-stm32f401xbc-and-stm32f401xde-advanced-armbased-32bit-mcusstmicroelectronics.pdf#page=45).

| Region | Purpose |
|---|---|
| `0x08000000–0x08003FFF` | Phase 3 vectors, replaced by the recovery loader in Phase 4 |
| `0x08004000–0x08007FFF` | Existing QMK settings |
| `0x08008000–0x0801FFFF` | Existing application and initializers |
| `0x08020000–0x0803FFFF` | Sector 5, shared with the future alternate keyboard image |

The test writes a 320-byte signed ticket followed by exactly 99,588 image bytes. It programs only blank bytes of an authorized page. An exact prefix left by an interrupted write can be reused. A conflict or failed readback stops the test. The diagnostic has no erase path. The copy remains in flash even when power is removed. A signed [Phase 5 keyboard update](wireless-keyboard.md) can replace it.

The backend uses byte programming in short groups with the flash controller locked between groups. It resets the data cache before comparing programmed bytes. On battery, a recent measurement, at least 30% reported charge and absence of low-power latches are required. The initial full-voltage placeholder does not count as a measurement.

## Packet exchange

Radio 0.3.0 reuses the [encrypted Phase 2 characteristic](bluetooth-link.md#command-and-confirmation). The ATT callback separates eight-byte RGB commands from 20-byte stage writes. Its read value remains eight bytes. A stage write starts with `D3`, one session-tag byte, a little-endian 16-bit block number and 16 bytes of payload. Start (`FFFF`) and verify (`FFFE`) carry a fresh four-byte session ID and the first 12 bytes of the test domain. No flash address is supplied by the PC.

The radio forwards each accepted write to the STM32 as a checksummed `A2 00 4E 00` message when the shared SPI bus is free. The STM32 replies using command `4E`. Its eight-byte response contains `D4`, a status byte, the next expected block and the full session ID. The Windows worker rejects obsolete sessions, unexpected progress and premature success. It sends up to eight writes between reads, reduces to one on a stall and bounds retries. A successful Bluetooth write alone never advances progress.

The first 20 blocks carry the signed ticket, held in RAM until verified. The receiver reconstructs progress by hashing consecutive complete 1 KiB pages in flash. Duplicate or out-of-order blocks return the current cursor. Only a full page matching its compiled SHA-256 pin can be saved. The final short page excludes the transport padding. The final command verifies the ticket from flash and independently hashes the entire stored image. Only the matching final reply permits 100%.

## Test signing and verification

The 64-byte manifest binds the `K1-STAGE3-LKBT51` domain, USB VID/PID, radio version, image length and SHA-256. The 256-byte signature uses [RSA-2048, exponent 65537, PKCS#1 v1.5 with SHA-256](https://www.rfc-editor.org/rfc/rfc8017#section-8.2). The keyboard checks the exact pinned manifest and complete signature encoding before programming. The Windows build independently verifies the public signature and all page hashes.

The one-off [issuer](../scripts/phase3_ticket.py) generated a disposable test key in memory. Only the public key, signature and pins are checked in. Normal builds do not generate keys. Deliberately issuing a different test ticket changes the keyboard firmware and requires a new wired installation. The [recovery loader](recovery-loader.md) ignores this ticket and uses a separate policy for executable code. The stage-only receiver refuses access while running from Slot B.

[Host tests](../tests/stage.c) exercise the production sender and receiver with simulated flash and transport, including tampering, power refusal, interrupted writes, stale acknowledgements, resume and preservation of the active region. [Radio tests](../tests/test_radio_vendor.py) execute the actual ATT and SPI handlers. [Validation](validation.md) separates these results from physical acceptance.
