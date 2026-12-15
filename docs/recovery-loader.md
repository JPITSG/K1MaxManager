# Phase 4 — recoverable keyboard startup

Keyboard **0.0.4** introduces a small loader that checks the keyboard application on every reset. The USB installation supplies a known primary application (Slot A). A future update can start a separately linked application (Slot B) directly, leaving A in place during the trial. A failed trial returns to A on reset. The [Phase 3 radio copy](wireless-staging.md) can remain on the device.

The loader, trial and rollback logic are implemented. The current updater can install the loader and A together over USB. There is no command to write or activate B in this phase. **Stage image** still tests radio delivery only.

## First physical test

1. Use a K1 Max ANSI RGB. Export important VIA mappings and macros. Keep the last working updater available. Use a reliable USB data cable and stable power.
2. Leave the existing radio **0.3.0** and the staged image alone. Use [physical DFU](windows-updater.md#keyboard-stm32-dfu) to install **keyboard 0.0.4** with **Keep settings** on. Hold the reset button under Space when connecting USB. Avoid Esc, which can reset settings. Select **Flash keyboard** and wait for verification and restart. Never interrupt a flash to test recovery.
3. With the mode switch on BT and USB connected, choose **Rescan** if needed. The installed keyboard should read **0.0.4**, the firmware line **Slot A · Maintenance v2**, and the installed radio **0.3.0**. The slot letter comes from the running keyboard's vector table address over the USB bridge.
4. After the update finishes, power-cycle normally. Check that the same slot and versions return, VIA settings survived, typing works and Bluetooth **RGB off** and **RGB on** still work on battery.
5. To check the independent USB recovery path, enter physical DFU again after normal operation has been verified. Confirm **DFU ready**. No second flash is needed. Leave DFU by powering off and reconnecting normally. Check Slot A again.

If the keyboard stays in DFU, fails to reappear or reports the wrong slot, save the Activity log. Re-enter physical DFU and use the known working wired image if necessary. A power cut during initial provisioning can require physical DFU, particularly while sector 0 is being replaced. The checks below simulate interruptions without risking a device.

## Flash layout

The two applications execute in place at different addresses. This follows the trial and revert pattern described in [MCUboot's direct-XIP design](https://docs.mcuboot.com/design.html#equal-slots-direct-xip). The K1 implementation uses its own format and selector. Sector boundaries and the flash programming sequence follow [ST RM0368, flash memory](https://www.st.com/resource/en/reference_manual/rm0368-stm32f401xbc-and-stm32f401xde-advanced-armbased-32bit-mcusstmicroelectronics.pdf#page=45).

| STM32 addresses | Use |
|---|---|
| `08000000–08003FFF` | Sector 0. Loader vectors, code, policy at offset `3F00` and SHA-256 at `3FE0`. |
| `08004000–08007FFF` | Sector 1. QMK settings, skipped by default during USB installation. |
| `08008000–0801FFFF` | Sectors 2–4. Slot A, including its vector table. |
| `08020000–080203FF` | Start of sector 5. Reserved for a future B header and trial markers. |
| `08020400–080383FF` | Slot B, including its vector table. The rest of sector 5 ends at `0803FFFF`. |

Both links are limited to 96 KiB each. The combined USB image stops before sector 5. The Phase 3 test object occupies part of the same sector reserved for B. It has a different format, and the loader ignores it. The staging receiver refuses access when B is running. Transitioning from the radio copy to a keyboard candidate requires a future erase and transfer protocol.

The updater reads sector 0 before erasing anything. It replaces the primary application and checks its contents before erasing a different loader. The loader body is programmed and checked before its first eight bytes, then the whole installation is read back. An identical loader stays in place. This ordering reduces the time without a complete loader. A wired install can still leave an incomplete application or loader.

## Reset and recovery

- The QMK reboot request at `0x2000FFFC` is checked and cleared before normal selection. The loader also enters STM32 system memory if its own checksum fails or neither application is usable. A damaged reset vector can prevent any of this code running. The physical boot path remains independent. See [ST AN2606, STM32F401 system bootloader](https://www.st.com/resource/en/application_note/an2606-.pdf#page=175).
- The selector checks each application's size, stack, Thumb entry address and SHA-256. It considers B only with a supported flash size and an approved header and commit word. Without an eligible B it selects a valid A.
- A new B requires a valid fallback A and two erased marker bytes. The loader programs and reads back the attempt byte, starts the independent watchdog and starts B. An interrupted or failed attempt with no confirmation falls back to A. Partially programmed markers never authorize a trial.
- The trial application confirms after its main loop completes the three-second startup interval. It writes one byte and requests a reset so normal operation can resume without the trial watchdog. This confirms startup only. It cannot prove successful typing, Bluetooth operation or long-term stability.
- A confirmed B still has to pass verification on every reset. It may start if A has since been damaged. A corrupted B falls back to a valid A. Neither the loader nor its confirmation path erases a sector.

## Authorization and limits

The wired build pins both application hashes in sector 0. The distributed build accepts only its exact same-version alternate link. It has **no enrolled owner key**. The Phase 3 test signature grants no authority to install keyboard code.

For a build with an owner key, pass `--boot-public-key /path/to/owner-public.pem` to `./build.sh`. This requires OpenSSL and an RSA-2048 public PEM with exponent 65537. Only the public key belongs in this build. The manifest records a SHA-256 fingerprint of the big-endian modulus. Enrolling or changing the key requires a wired installation. Signing and distribution of later firmware are outside this phase.

The candidate header is 64 bytes, little-endian, with the eight-byte tag `K1SLOT4\0`, VID/PID `3434:0A10`, link address, length, candidate version, wired base version, format 1 and SHA-256 of B. A different image needs an enrolled owner key and a 256-byte RSA PKCS#1 v1.5 SHA-256 signature over the header. The base must match and the candidate must be newer than the wired version. Versions use `100 × major + 10 × minor + patch`. This sets a floor at the wired build only. It does not enforce a monotonic counter between successive B releases.

The four-byte `K1GO` commit at offset 320 must be programmed last after readback. Attempt and confirmation are separate bytes at offsets 324 and 325. Each transitions from erased `FF` to `00`. The loader's self-check detects corruption if it can run. Physical DFU can replace the whole loader and policy. There is no hardware lock or independent security review.

## Reproduction

Run the normal keyboard and radio builds before the sanitized suite. For ARM instruction coverage install `unicorn==2.1.4` in the test Python environment. The build emits the loader ELF, map, sector 0 and a completed B fixture under `build/boot/`. These are development artifacts. Use only the combined `dist/k1max_ansi_rgb.bin` for wired keyboard installation.

The [validation record](validation.md) separates simulation from physical results. The tests execute the production selector, the actual Cortex-M4 reset code and the alternate application's confirmation function with modeled hardware. They do not measure real flash programming, watchdog timing, USB enumeration or battery behavior.
