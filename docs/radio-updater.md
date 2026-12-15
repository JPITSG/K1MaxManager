# Radio updating and recovery

Radio [0.3.2 with Bluetooth RGB](bluetooth-link.md#phase-2-on-a-keyboard) keeps the [0.2.8 Caps/READY correction](caps-lock-recovery.md), the image-alignment correction described below and the ordinary suspend restored by [0.2.7](idle-recovery.md). The current keyboard and portable Windows updater also provide an exclusive maintenance mode for reliable transfers from a radio with the custom sleep protocol enabled. Physical installation of 0.3.2 is pending. See [Phase 6](wireless-radio.md) for the Bluetooth path. The USB procedure below remains available.

The 0.2.4 image had correct internal version strings and a valid CRC, but its layout was incompatible with the radio's SPI updater. It could finish transfer and verification while the running device remained on 0.2.3. This was a packaging error in the custom image, not a filename-only version bump.

## Cause and correction

The unencrypted vendor DFU path writes 16-byte data chunks and uses a final **four-byte** chunk to mark the image complete. In the pinned vendor 0.2.2 image:

- `0xAD4C`–`0xAD5A` distinguishes 16-byte data and four-byte trailer transfers.
- `0xAEC8`–`0xAEFA` writes the four-byte trailer and sets the completion flag at `0x849700`.
- `0xAB7A`–`0xAB88` requires both that flag and the successful-verification flag at `0x849701` before accepting activation command `0x66`.

The original image is 98,468 bytes and custom 0.2.3 is 98,500 bytes: both end with a separate four-byte transfer. Custom 0.2.4 was 99,200 bytes, exactly divisible by 16. Its trailer arrived inside a full data chunk, so the completion flag never became set. The Windows v1.02 updater does not check the result of its final activation request, explaining the misleading completion message.

Custom **0.2.5** inserts four `FF` padding bytes after the appended code and before the CRC. Its length is **99,204 bytes**, or `16*n + 4`. The header length, CRC and all three internal version fields are updated. Executable instructions, RAM layout, power policy, RGB support and 24-hour timeout are unchanged from the intended 0.2.4 implementation. The patcher now requires this alignment and tests reject CRC-valid files with incompatible lengths.

The 0.2.5 correction produced `dist/keychron_spi_tmode_fw0.2.5_idle24h.bin`, SHA-256:

```text
be2cbe01e2cea4c7a695de54747634728583605a5b0a88cffa04f344b9a0e35d
```

The rejected 0.2.4 artifact is excluded from the distribution. Fresh builds and GitHub CI now generate 0.3.2.

## Windows diagnostic updater

[`K1MaxManager.exe`](windows-updater.md) now carries this protocol, ported to C, together with keyboard DFU flashing and both images. The C# tool below remains the reference implementation and the route for `-Status`, `-Diagnostic` and `-ResetRadio`.

The repository includes a portable [PowerShell entry point](../scripts/radio-update.ps1) and [C# source](../scripts/KeychronRadioUpdate.cs). They use Windows' existing .NET Framework compiler and HID APIs; no SDK installation, network share, SSH host or personal path is required. Install the current keyboard firmware before using the flash command; it requires diagnostic/maintenance protocol 2. Run from a writable working directory. Close other keyboard updaters and VIA first, and pause typing on this keyboard during the transfer. **Set the keyboard's mode switch to BT while leaving USB connected.** Cable mode leaves the radio in its disconnected sleep policy and can time out during setup. The diagnostic now checks the actual transport before starting a flash and gives a direct instruction if the switch is wrong.

Read the installed radio version without flashing:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\radio-update.ps1
```

Flash the current, hash-locked 0.3.2 image:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\radio-update.ps1 -Firmware .\dist\keychron_spi_tmode_fw0.3.2_idle24h.bin
```

The tool targets exactly one K1 Max ANSI RGB raw HID interface, USB VID `3434`, PID `0A10`, interface `01`. It checks the radio model and DFU protocol, and accepts only the reviewed image hash. It does not target the separate USB receiver. Each transfer is checked against its block index and running CRC; failures abort before activation. It also checks the final verification response, activation acknowledgement, and the version queried after reboot. A timestamped `radio-update-*.log` in the working directory records transmitted and received HID reports. Keep logs private if they include device identifiers.

Before querying or transferring firmware, the flash command enters exclusive maintenance mode. The keyboard resets the radio through its reset pin, suppresses normal reports/configuration and sleep negotiation, and retains only the radio's required status acknowledgements and updater traffic. This keeps the existing vendor update path available even when the installed custom radio normally suspends between Bluetooth events. The radio remains on the vendor power policy for the whole update; no radio binary patch is needed for this recovery.

The updater explicitly exits maintenance on success or failure. The keyboard then resets the radio and resumes its normal configuration and sleep negotiation. It also exits after 60 seconds without a valid updater command or when USB power is removed. Entry/exit do not erase pairings or keyboard settings. The Bluetooth connection is interrupted during maintenance; normal operation resumes afterward. Repeated entry/exit requests are idempotent. A firmware-data transfer no longer generates a legacy 310 ms wake pulse every three seconds: the radio's OTA loop is already awake.

Control-query retries are bounded. The compatibility retry can assert CS before a 40 ms wait, with explicit release on exit; normal radio servicing can also release that line, so this is not a guaranteed continuous wake hold. Data uses up to eight same-index attempts and a short host-side pause after each accepted block. Activation is sent once, only after all blocks and final verification succeed. Post-reboot version polling allows time for startup.

A duplicate of the immediately previous block's ACK is ignored only when both its index and running CRC match that previous block. It never advances the transfer. The current block must still receive its own correct index and CRC; other mismatches abort. This covers an exact duplicate observed during a physical transfer, including the one-byte index wrapping from 255 to 0.

Device-free CRC and block-ACK checks are available with `-SelfTest`. Compilation happens in a fresh temporary directory, which the wrapper removes afterwards. The flash command is deliberately pinned to 0.3.2; later releases must update its reviewed identity and the accompanying test.

### Bridge diagnostics and radio reset

For a suspected hung radio, start with `-Status`. This reads only MCU diagnostic counters over USB; it sends no SPI queries, changes no negotiation state and does not reset either chip. It can distinguish a responsive keyboard bridge from a radio that no longer signals READY.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\radio-update.ps1 -Status
```

The keyboard provides factory command `AB 0A`, diagnostic/maintenance protocol version 2 (version 1 provided capture/reset only). `-Diagnostic` reports the negotiated READY state, pending controls, wake stage, INT level transfer/timeout counters, and maintenance/OTA state, then captures up to four SPI reads while attempting one read-only protocol query. It retrieves those snapshots over USB without performing extra SPI reads. Capture is explicitly armed, stops when full and is disabled by default. Logs are local; no settings or pairings are written.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\radio-update.ps1 -Diagnostic
```

`-ResetRadio` pulses the radio's physical reset pin through the keyboard, waits for startup and checks the running version. This is separate from the pairing-erasing factory reset. The keyboard requires USB power and an explicit `RESET` marker for this command. Use it to recover an unresponsive radio after an aborted update; it does not activate an incomplete image.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\radio-update.ps1 -ResetRadio
```

Older keyboard builds without diagnostics time out on these actions. The current keyboard build's size and identity are recorded in the generated manifest. Tests cover capture bounds, disarming, retained-frame integrity, invalid requests, reset/maintenance gating, isolated updater traffic, vendor status acknowledgements, no repeated OTA wake pulse, lease renewal and timer wrap, USB removal, idempotent cleanup, and restoration of normal power negotiation.

## Keyboard READY transition correction

The 0.2.6 installation investigation exposed a keyboard-side error in the earlier sleep integration. The inherited DFU enum labels were shifted: `0x62` selects encryption, `0x63` starts DFU, `0x64` transfers data, `0x65` verifies, and `0x66` activates/reboots. The keyboard cleared READY at `0x62`, before the radio's OTA busy guard was set. Keeping READY through verification is also incorrect: actual DFU start sets the flag at `0x8496FA`, and the main-loop branch at `0x1206` selects the dedicated OTA loop through `0x124E` to `0xC130`, bypassing the synthetic READY hooks at `0x11BE` and `0x1216`.

The corrected keyboard waits for READY when sending `0x62` and `0x63`, then clears its READY requirement immediately after successfully sending `0x63`. Later commands use the awake vendor OTA interface. A timed-out start remains queued with READY intact. Activation and factory reset also clear protocol state. This correction first shipped in the **97,732-byte** `k1max_ansi_rgb.bin` and remains in the current build; use its manifest hash to identify the exact image. That keyboard correction originally accompanied the unchanged **0.2.6** radio; current builds retain [the 0.2.8 Caps/READY correction](caps-lock-recovery.md). Sanitized tests exercise encryption selection, a queued start, and subsequent data, verification, aborted-transfer restart and activation with synthetic READY absent.

In the initial Windows reproduction, the radio reported 0.2.5 and the 0.2.6 file matched its published hash. Cable-mode setup timed out before any image data was sent. Switching to BT with USB attached allowed transfer, which exposed an exact duplicate ACK after 68,784 bytes; activation was not requested. The subsequent retry exposed the missing READY in the OTA loop. Further captures showed missing control replies at the SPI interface even after that handoff correction. The keyboard maintenance mode avoids negotiation and background traffic during updates. It is a transfer compatibility fix; ordinary-mode protocol queries can still lose replies, as a subsequent read-only `0x61` capture demonstrated. Use the repository updater, which enters maintenance automatically; the vendor GUI does not send that maintenance command. The exact instruction-level race in the normal READY path remains unproven; the captures do not establish a Windows HID parser failure.

## Physical evidence and limits

On 2026-09-08 the maintenance-capable **97,732-byte keyboard build** was installed while preserving a fresh read of the device's 16 KiB settings sector. The 0.2.6 radio then accepted **all 6,312 indexed blocks (100,980 bytes)** without data retries, ending with running CRC `00000000`. It acknowledged `0x65` verification and `0x66` activation. Two immediate version attempts timed out during startup; the next reported **0.2.6**. After maintenance cleanup reset the radio and normal READY negotiation resumed, a separate updater process again read **0.2.6**. Diagnostics confirmed maintenance off, OTA off, READY enabled and no queued controls. This verifies installation of the unchanged radio image, not the complete deep-retention/RF behavior.

On 2026-09-08 a USB-connected K1 Max initially reported **0.2.3**. The corrected 99,204-byte image passed every block/index/running-CRC check, finished with running CRC `00000000`, returned successful `0x65` verification and `0x66` activation responses, and subsequently reported **0.2.5** in fresh version queries. The first immediate post-reboot query timed out; later queries confirmed the running version. The packet traces were temporary diagnostic artifacts and were removed during cleanup; the results are recorded here.

This establishes installation and running-version verification. It is not a full flash readback or validation of RF reliability, battery savings, wake latency, or 24-hour connected retention. The 0.2.5 alignment-only correction did not require a keyboard reflash; the current maintenance-based updater does require the accompanying keyboard build.
