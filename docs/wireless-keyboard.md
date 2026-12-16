# Phase 5 — wireless keyboard updates

**Historical 0.0.6 rollout.** The user confirmed the wireless upgrade to 0.0.6. The current [Phase 6 release](wireless-radio.md) updates both chips from the **Bluetooth** buttons in the Keyboard and Radio rows. Existing enrollment carries forward. A fresh setup now installs 0.0.7 in A.

This is the first hardware test of the Bluetooth installer for the **K1 Max ANSI RGB**. The Windows updater carries the USB setup image (0.0.5), the wireless keyboard image (0.0.6), wired recovery (0.0.6) and radio 0.3.0. The installed radio stays on 0.3.0.

## First update

1. Back up your VIA layout and macros. Keep the last working updater available. Use a charged keyboard and the same Windows account and PC throughout. Close VIA and other keyboard tools.
2. Enter physical DFU by holding the button under Space while connecting USB and releasing it after about two seconds. Leave **Keep settings** on. When the Keyboard row says **DFU ready**, choose **Set up via USB**. **Flash by USB** performs wired recovery.
3. Confirm setup. Leave power connected until verification and restart finish. With USB connected and the switch on BT, expect **0.0.5**, **Slot A** and radio **0.3.0**. The available 0.0.6 update is intentional.
4. Select the Bluetooth slot paired to this PC. Disconnect USB, wake the keyboard, check typing and allow a few seconds for the battery reading. Use at least 30% charge. The update also accepts USB power, and the transfer still uses Bluetooth.
5. Choose **Bluetooth** (or **Update**) in the Keyboard row and confirm. This replaces the Phase 3 test copy with the keyboard application. Stay on the same BT slot, avoid typing and allow several minutes. Expect two restarts while the new image is tested and confirmed. The updater waits for reconnection and checks the running version, slot and SHA-256 over Bluetooth.
6. Expect **Keyboard 0.0.6 verified in Slot B.** Check typing and **RGB off** and **RGB on**. Power-cycle normally after completion and reconnect USB with the switch still on BT. Check 0.0.6, Slot B, radio 0.3.0 and your settings. Choosing **Bluetooth** in the Keyboard row again on a current build reads the version and digest without reinstalling.

## Interruptions and recovery

- **Pause** is available during upload. Resume accepts verified whole pages. A torn page or commit can require a new transfer from the beginning. On closing and reopening the app, choose **Bluetooth** in the Keyboard row again. The keyboard reconstructs progress from flash.
- After activation starts, wait for the keyboard to reconnect. If the result is unconfirmed, check typing, wake the same BT slot and try **Bluetooth** in the Keyboard row again. If USB shows 0.0.6 in Slot B, the next check should verify that installation.
- If the loader reports a failed trial, it keeps Slot A running and refuses to retry the same failed candidate. Save the Activity log. Avoid deliberately interrupting power. For recovery, use physical DFU and **Flash by USB** to install the normal 0.0.6 wired image. This replaces the wireless enrollment. To enroll again, repeat **Set up via USB**. The two wired choices leave sector 5 intact.
- Windows keeps the signing key with the account used for setup. Changing PC or losing that key requires repeating USB setup. The app never sends a private key to the keyboard. Keep device identifiers in logs private. Do not send key files.
- **Stage test** remains a separate radio transfer diagnostic for available staging storage on A. It cannot run on B. The Radio row's **Flash by USB** still requires USB. Neither is needed here.

## Trust and storage

Only a confirmed USB setup requests a [persistent user key from Windows CNG](https://learn.microsoft.com/en-us/windows/win32/api/ncrypt/nf-ncrypt-ncryptcreatepersistedkey). The updater requests a signing-only RSA-2048 key with [private export disabled](https://learn.microsoft.com/en-us/windows/win32/seccng/key-storage-property-identifiers). It reads the [public modulus and exponent](https://learn.microsoft.com/en-us/windows/win32/api/bcrypt/ns-bcrypt-bcrypt_rsakey_blob), checks the key using the firmware verifier, and personalizes a memory copy of the setup image. A key failure stops the job before the first sector erase.

The public modulus, Montgomery constants and inverse occupy 516 bytes at flash offset `0x3C00`. The loader descriptor records the owner flag and SHA-256 of the big-endian modulus. The updater recomputes the loader checksum and DFU CRC, validates the image again and verifies the personalized bytes over USB. Consequently the installed setup loader differs from the distributed template. Slot A's application stays identical. The unmodified recovery template has no owner enrolled.

The private key signs only inside the Windows provider through [NCryptSignHash](https://learn.microsoft.com/en-us/windows/win32/api/ncrypt/nf-ncrypt-ncryptsignhash). Protect the Windows account and use trusted executables. Other software running as that user may be able to request signatures. The key authenticates an owner's approval of the image. It provides no independent publisher verification. Physical DFU remains able to replace the entire policy. Version checks enforce the installed and wired version floors during a normal update. There is no hardware monotonic counter, independent device attestation or external security review.

## Transfer and boot protocol

The [Phase 3 transport](wireless-staging.md) already carries 20-byte writes from the paired PC via the radio's encrypted characteristic to the STM32, and eight-byte replies back to the PC. Radio 0.3.0 stays unchanged. The Phase 5 protocol uses its own block range starting at `0x4000`, controls at `0xFF00` and running-image digest reads at `0xFF20–0xFF2F`. Control messages contain a fresh four-byte request or session ID and the 12-byte domain `K1-UPDATE-V5`. Each reply carries the ID, a status and a 16-bit value. A write completion at the radio cannot advance the sender on its own.

The 3,712-byte metadata object contains the signed [boot ticket](recovery-loader.md#authorization-and-limits), up to 96 SHA-256 page digests with unused entries zeroed and a second signed header. This second header binds the `K1PAGE5` domain, target and versions to the digest of the signed ticket and page table. The STM32 checks both signatures, the model, address, length, versions and fallback image before allowing erase. The PC never specifies an erase address.

While executing A the receiver can replace sector 5 only. It uses [STM32F401 sector erase](https://www.st.com/resource/en/reference_manual/rm0368-stm32f401xbc-and-stm32f401xde-advanced-armbased-32bit-mcusstmicroelectronics.pdf#page=50), reads back the erased area, programs the ticket and checks each 1 KiB page before writing it. A matching partial transfer can skip complete verified pages. Final verification rechecks the signature, vectors and full image. Only the explicit activation command can write the four-byte commit. It also checks the fallback and power. The STM32 then schedules a restart after a short acknowledgement interval.

The [recovery loader](recovery-loader.md) checks the image again and tries it once under the watchdog. A startup confirmation after three seconds triggers another reset. The app rediscovers the same Windows device, rechecks its model and radio, rejects trial and rollback replies, then compares the SHA-256 of the running link against the bundle. This is a freshness and consistency check over the paired link. It cannot prove that a compromised device is reporting the truth.

For a later upgrade from B, the sender first presents the new signed metadata to B. The keyboard verifies A and marks the previous B retired at offset 326 before returning to A. From A the upload starts with a new session and both signatures are checked again. If that upgrade fails, the fallback is the original wired A. Sector 5 cannot keep two B images simultaneously.

## Reproduction and limits

Use the [normal build commands](../README.md#building). For 0.0.6 the default build also reproduces the 0.0.5 setup pair under `build/boot/setup/`. The builder checks the USB versions inside both links. Later versions normally use their own wired image for new enrollments. The build-time `--boot-public-key` option is for separately managed keys. A custom pre-enrolled image cannot be silently re-keyed with the Windows setup button.

The [tests](../tests/test_ota.py) use disposable OpenSSL signatures, the production sender and receiver and modeled peripherals. The [validation record](validation.md) describes the additional ARM and radio simulations. No test flashes hardware.
