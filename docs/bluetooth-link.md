# Bluetooth link test and wireless roadmap

## Six phases

| Phase | Goal | Acceptance |
|---|---|---|
| 1 | Verify a two-way Bluetooth link | Windows reads back two fresh values over Bluetooth, the STM32 can retrieve them independently, and the original radio value is restored. |
| 2 | Control RGB | The keyboard applies explicit on/off requests and confirms the applied state over Bluetooth while preserving normal sleep and local controls. |
| 3 | Transfer an image without installing it | Stage a complete image, interrupt and resume delivery, verify the target, signature and contents, and leave the running image untouched. |
| 4 | Build a recoverable keyboard bootloader | Exercise interrupted installation and recovery, preserving settings and physical USB recovery. |
| 5 | Update the keyboard wirelessly | Install a verified staged image, reboot, reconnect and verify the running version. |
| 6 | Update the radio from the keyboard | The STM32 installs a staged radio image over SPI while Bluetooth is down, then verifies activation and reconnection. |

Only Phase 1 is implemented. The user [reported 2/2 for both Bluetooth runs](validation.md) on a physical K1 Max, including the cable-free test. The separate USB bridge count was not reported.

The 256 KiB linker map leaves a potential 128 KiB staging sector. Later phases need to confirm the chip capacity and explicitly reserve flash. No space is reserved and no image data is transferred by the Bluetooth test.

## Phase 1 on a keyboard

Follow the [two runs in the updater guide](windows-updater.md#bluetooth-link-test). Run the first with the USB data cable attached and the mode switch on BT, then repeat with the cable removed. Keep the keyboard awake and avoid changing slots during the test. Leave both flash buttons alone. Check that typing still works after each run.

| Result | Meaning |
|---|---|
| Bluetooth passed 2/2 | The paired radio returned both fresh test values over Bluetooth, and the original value was verified afterward. |
| USB bridge passed 2/2 | The keyboard retrieved both 20-byte values from the radio via SPI and returned them over USB. The PC never sends the expected data over USB. |
| USB bridge not tested | No keyboard USB interface was found at the start. This is expected in the cable-free run. |
| USB bridge unconfirmed | The BLE check passed, but the optional wired check was unavailable or did not match twice. Check the log for which step failed. |
| Bluetooth failure | Check pairing, the active slot and the Activity panel. If restoration could not be verified, a test value may remain in volatile memory. Power-cycle the keyboard before retrying. |

The Bluetooth reply comes from the radio's GATT storage. It does not show that the STM32 can push an unsolicited reply over BLE. The USB observation tests a separate path. Phase 2 needs command delivery and an application-level acknowledgement. The link test neither subscribes to notifications nor changes their configuration.

## Protocol and limits

The Windows app starts a test only on request. It selects a single paired, connected **Keychron K1 Max**, discovers services and characteristics without the Windows cache, and reads Device Information. The model must match, the USB-IF PnP ID must be `3434:0A10` and the radio revision must be 0.2.2, 0.2.7 or 0.2.8. Those are the three images checked here. These are compatibility checks, not cryptographic device authentication.

The vendor service UUID is `00010203-0405-0607-0809-0a0b0c0d1912`. The app uses only `00010203-0405-0607-0809-0a0b0c0d2b15` within it. These are full 128-bit UUIDs. The app requires read, write without response and notify properties and requests encryption before accessing the 20-byte value. The [Windows GATT client](https://learn.microsoft.com/en-us/windows/apps/develop/devices-sensors/gatt-client) starts the device open on the UI thread for consent. The worker bounds each asynchronous wait to ten seconds.

### Initial value and test writes

On cold boot the vendor routine at `0x1162` passes `0x844120` and `0x844124` to `0xDBA0`. That routine reads the flash model (command `9F`, with an optional `5A` check), stores it as a four-byte word and checks the nine entries at `0x8490D4`. For a supported model it reads the 16-byte unique identifier (command `4B`) into the rest of the same RAM value. The original emulator fixture missed this initialization.

For those nine models, the updater requires two identical uncached reads 100 ms apart. Each challenge replaces only the first four bytes in RAM, with 30 fresh random bits and a two-bit round tag. The vendor write handler copies only the length sent. The remaining 16 bytes must still match on each Bluetooth read and USB observation. Cleanup writes only the original four-byte model and verifies all 20 bytes. The test never writes to the flash chip, sends the unique identifier back or logs raw `6D` replies. If the test is interrupted, power-cycle the keyboard to reload its RAM copy.

An all-zero initial value or a complete previous test frame with a valid CRC uses the original full-length format below. Other initial values stop the test before a write.

| Bytes | Contents |
|---|---|
| 0–1 | ASCII `K1` |
| 2–3 | Protocol version 1, link test 1 |
| 4–5 | Round number 1 or 2, little-endian |
| 6–15 | Fresh 80-bit random value for this run |
| 16–19 | CRC-32 of bytes 0–15, little-endian |

### Verification

Each write requires a matching [uncached read](https://learn.microsoft.com/en-us/uwp/api/windows.devices.bluetooth.bluetoothcachemode) of all 20 bytes. Only the previous value warrants another read, bounded to five attempts. A successful write call alone cannot pass. After a write attempt the app checks ownership, restores the exact original bytes if the current data still matches its test and verifies restoration. Disconnection can prevent cleanup. This is a shared volatile value, so concurrent use by other software is unsupported.

The optional cross-check requires an idle protocol-2 keyboard in BT mode with USB power and a previously read matching radio revision. It uses the normal USB bridge to send only the one-byte radio query `6D` for each observation, with up to three attempts. The response is a 24-byte `A3` payload containing request sequence, command, status, count and the 20 bytes. SPI sequence numbers belong to the keyboard. An old reply cannot pass by matching a command ID alone. There is no maintenance entry, reset or activation during the test.

## Evidence

The [vendor instruction tests](../tests/test_radio_vendor.py) use the radio image's own attribute table, model and PnP setters, ATT dispatcher and SPI dispatcher. The ATT write command and read request at handle 30 use RAM at `0x844120`. This is consistent with the default write behavior described in the [Telink B85m handbook](https://wiki.telink-semi.cn/doc/an/AN-21112300-E_Telink%20B85m%20BLE%20Single%20Connection%20SDK%20Developer%20Handbook.pdf#page=129). The app discovers handles by UUID. The [STM32 tests](../tests/radio.c) cover actual command forwarding, checked SPI framing and USB delivery. The [updater tests](../updater/tests/test_core.c) model dropped writes, stale or short replies, conflicting data, disconnection, cleanup failure and missing USB observations. The tests do not emulate the RF link or the Windows Bluetooth stack.
