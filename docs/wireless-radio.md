# Phase 6 — wireless radio installation

For **Keychron K1 Max ANSI RGB** only. The current release upgrades an enrolled keyboard to 0.0.9 and radio 0.3.0 or 0.3.1 to 0.3.2. The existing Windows enrollment carries over. [Starting from idle](windows-updater.md#starting-from-idle) covers wake requests, progress and diagnostics.

## First physical test

1. Use the same PC and Windows account as Phase 5. Keep a working updater and USB data cable available. Back up important VIA settings. Use a well-charged keyboard (at least **60%**) or stable USB power. The update buttons below use Bluetooth with either power source.
2. Select the Bluetooth slot paired to this PC and confirm typing. Choose **Bluetooth** (or **Update**) in the Keyboard row. Wait for **Keyboard 0.0.9 verified in Slot B.** The previous B retires, the wired Slot A takes over temporarily, and the keyboard restarts again to test and confirm the new B. If this step reports a different outcome, stop and save the log.
3. For the first test, choose **Stage test**. Wait for **Staged image verified. No firmware installed.** This exercises the signed transfer, memory layout, decompression, SHA-256 and CRC. It cannot issue a radio install. If it fails, stop and save the log. A successful test can shorten the next transfer.
4. Choose **Bluetooth** (or **Update**) in the Radio row and confirm. Do not type, switch modes, unplug power or restart either device. Bluetooth will go offline and the keyboard will be temporarily unavailable while it updates the radio locally. Allow several minutes. The app cannot display live SPI progress during this interval.
5. Expect **Radio 0.3.2 verified over Bluetooth.** Confirm typing, RGB off and on, Caps feedback and ordinary reconnect. After completion, connect USB in BT mode and use **Rescan** to independently check **keyboard 0.0.9 / Slot B** and **radio 0.3.2**. Confirm these versions again after a normal power cycle.

**No new USB enrollment is needed for a working Phase 5 installation.** For a new PC, missing signing key or older keyboard, use [Set up via USB](windows-updater.md#keyboard-stm32-dfu) once. This release installs 0.0.9 directly in Slot A when using that path. The radio update can also run from A. **Flash by USB** in the Keyboard row performs wired recovery and replaces enrollment. **Flash by USB** in the Radio row uses the wired updater.

## Failure handling

- During the upload, **Pause** stops sending data. Resume rechecks complete pages. A power cycle loses the RAM portion. Repeating the test with the same package reuses matching data. Do not mass-erase sector 5 to fix a conflict.
- Once local installation starts, leave power connected and the mode switch on BT. The keyboard no longer depends on the PC. Closing the app or losing a Bluetooth acknowledgement cannot safely cancel an installation. The app waits and attempts to reconnect to the original paired device.
- If the result is unconfirmed, save the Activity log. Wait for the maintenance and reconnect window to finish. Check the installed version using USB and **Rescan** in BT mode before deciding whether to retry. An already current radio only needs verification.
- If the old radio is still responsive, [wired radio recovery](radio-updater.md) remains available. The [keyboard recovery loader](recovery-loader.md) protects the STM32 applications. It cannot restore a failed LKBT51. A power interruption during radio programming or activation could leave Bluetooth and 2.4 GHz unavailable. Recovery from an unresponsive radio has not been demonstrated.

## Storage and authorization

The [STM32F401 sector map](https://www.st.com/resource/en/reference_manual/rm0368-stm32f401xbc-and-stm32f401xde-advanced-armbased-32bit-mcusstmicroelectronics.pdf#page=45) leaves no room beside B for an uncompressed copy of this radio. The updater contains both the wired image and a 69,015-byte transfer package. The packer splits the reviewed file into independent 4 KiB records with two-byte lengths. Each record is stored raw or as a single [fixed-code DEFLATE block](https://www.rfc-editor.org/rfc/rfc1951.html#section-3.2.6). Decompression uses one 4 KiB window.

| Region | Purpose |
|---|---|
| `0x08000000–0x0801FFFF` | Loader, settings and fallback A stay untouched during radio installation. |
| `0x08020000–0x080343FF` | B header and application. The linker and runtime check that B ends before the cache. |
| `0x08034400–0x0803FFFF` | Last 47 KiB of sector 5, 48,128 bytes of verified packed data. |
| SRAM | Remaining 20,887 bytes in a 21 KiB buffer. No new flash sector is required. |

The storage writer programs blank or already matching bytes only. B never erases sector 5. A can clear a recognized Phase 3 test copy after validating signed metadata. The separate keyboard update erases the entire sector from A before installing a different B.

The [Phase 5 sender](wireless-keyboard.md) signs a radio-specific header and page table with the enrolled Windows key. The radio ticket uses a zero address, a fixed source and target generation and a separate domain for installation (`K1RAD6I`) or testing (`K1RAD6T`). Both require matching board IDs, signatures, power, a verified fallback and page hashes. The receiver checks the packed hash and recomputes the original radio CRC and SHA-256 during decompression. It pins the raw image digest independently of the owner signature. The old diagnostic signing key grants no installation authority.

Only an install ticket followed by a matching verification and explicit apply request can schedule local maintenance. There is no Bluetooth command for arbitrary SPI, erase addresses or radio reset. The image is checked again before the keyboard takes the radio offline.

## Local installation and verification

The keyboard pauses normal traffic and resets the radio into the same maintenance policy used by the [wired updater](radio-updater.md). It checks the KCH_KB1 model, signed source version (0.3.0 or 0.3.1) and protocol, then requests indexed transfers. It decompresses the image again and sends 6,228 full 16-byte blocks and a four-byte trailer. Each acknowledged index must match the running CRC. A timeout uses the same transaction sequence for up to eight total attempts. Only a matching previous-block duplicate can be ignored. The transfer deadline is 180 seconds, with a separate wait for activation and restart.

Activation is requested once only after the local CRC reaches zero and the radio accepts final verification. The keyboard polls the running version, exits maintenance on every path and reconnects to its remembered host. A late reset has its own reconnect request even when the ordinary boot interval has elapsed. The installer keeps a volatile result, block count and transfer ID on the STM32.

Windows reopens the same paired device, reads the radio's uncached revision and queries the keyboard's result and session ID. It requires the complete block count, successful SPI outcome, 0.3.2 over Bluetooth, and the original keyboard slot, version and running digest. A missing result remains unconfirmed. This is a version and transfer check, with no full post-install readback of radio flash.

See the [validation record](validation.md) for what has been tested. The user confirmed the original Phase 6 installations. The new idle-start behavior still needs hardware verification.
