# Solar lighting · Keyboard settings

**Solar settings** in the title bar reads and writes one shared record on the K1 Max ANSI RGB keyboard. Keyboard 0.0.9 adds storage and the Bluetooth protocol. Radio 0.3.2 is unchanged. [Lighting Service 0.0.4](lighting-service.md#automatic-rgb) independently reads the record into memory and applies the current RGB schedule. Manager previews local switch times before saving.

## Test on the keyboard

1. Use the existing enrollment and update the keyboard over Bluetooth from the Keyboard row. Wait for 0.1.2 and the running image verification. Skip this step if the keyboard already runs 0.1.1 or later.
2. Select this PC's BT slot. Open **Solar settings** and wait for the keyboard to respond. A new keyboard record starts empty. If you already have values saved, **Read** reloads them and discards unsaved edits.
3. Enter approximate latitude, longitude and a signed whole number of seconds. Use up to two decimal places for coordinates, with a decimal point or comma. North and east are positive. South and west are negative.
4. Choose **Save to keyboard**. Wait for **Saved and verified on the keyboard.** Close Manager, power-cycle the keyboard normally and reconnect. Reopen Manager and **Solar settings**. Check all three values locally. No need to share coordinates.
5. Optionally select **Clear**, then **Cancel** to keep the record or **Confirm clear** to remove all three values. Read again and check VIA mappings and the saved lighting effect.

With service 0.0.2 or later, **Saved values synced** means the service independently read the same values as the editor’s last verified keyboard snapshot. Unsaved edits stay local to the dialog. A successful save still works if the service is stopped or absent.

The schedule uses sunset plus the offset for RGB on and sunrise minus the offset for RGB off. With 3,600 seconds, the evening transition is one hour later and the morning transition one hour earlier. An offset of −3,600 seconds reverses those shifts. See the [quick physical test](lighting-service.md#quick-physical-test) for a temporary offset that can demonstrate a switch with Manager closed.

## Data handling

Manager keeps the editor contents in memory. It never writes the three values to a Windows preference, lighting settings file or Activity log. Bluetooth operations use the existing encrypted paired link and the same device lock as the service. A paired host on the active slot can read or change the shared record. Use approximate coordinates. The keyboard's emulated EEPROM is not encrypted, and a logical clear cannot guarantee forensic removal of older flash log entries.

| Byte offsets within the record | Field | Representation |
|---|---|---|
| 0–1 | Latitude | Signed 16-bit hundredths of a degree, −9000 to 9000 |
| 2–3 | Longitude | Signed 16-bit hundredths of a degree, −18000 to 18000 |
| 4–5 | Offset | Signed 16-bit seconds, −32768 to 32767 |
| 6 | Format and validity | `A1` for the first version |
| 7 | Integrity | CRC-8 with polynomial `07`, initial value zero, over bytes 0–6 |

All numerical fields are little-endian. The all-zero record means unset, distinct from three valid zero values. These eight bytes use the existing QMK keyboard and user words at logical addresses 15–22. The build checks their adjacency and the boundary with RGB settings. No configuration datablock is added, so VIA retains its addresses. Normal firmware updates with settings preserved keep the record. A factory reset or full settings erase clears it.

The receiver checks bounds and checksum before writing. It invalidates the format marker first and writes the marker last. A failed backing-store operation blocks further settings access until reboot because QMK updates its RAM cache before committing to flash. Manager checks the result with a separate read transaction. A successful readback confirms the logical settings. A power cycle is the physical persistence test.

## Protocol

The radio forwards 20-byte `D3` writes to the STM32 and exposes eight-byte `D4` replies. Settings indices `FD40–FD45` are independent of update operations. Requests include a four-byte transaction ID, the `K1S1` marker and an eight-byte body. Reads use a zero body. Replies echo the ID and include a part-specific status and two data bytes. A four-part read checks one snapshot. Empty or damaged records have explicit statuses. The final normal read leaves the format and checksum in the mailbox.

Manager reads again before saving and compares with the original editor snapshot. A save carries the validated record, and clear uses a distinct command with the literal `CLEAR-K1`. Both require a matching recent read on the same connection. The receiver rejects changes to a stale snapshot and invalidates the transaction on disconnection. Duplicate requests with unchanged data avoid extra flash writes. A failed verification requires a fresh read before another change.

### Interval check

Keyboard 0.1.0 adds `FD46` on the existing encrypted channel. The service uses the same transaction ID as the four-part read. All four parts must have been requested on the current connection within 15 seconds, with a valid record that still matches the snapshot. The eight-byte body contains the desired base state (0 or 1), marker `D7` and the next switch in six little-endian bytes of UTC seconds since the Windows FILETIME epoch. Zero means no upcoming switch. The keyboard compares the interval for equality and needs no wall clock.

A fresh interval can apply a different base state under the existing power and update guards. On 0.1.1 and later, On enables the base effect for the next keypress. Off requires the enable bit to be clear, even if brightness is zero. A matching state leaves the brightness, effect and idle timer alone. A differing state in an interval already handled is a manual choice. Replies distinguish applied, already matched and manual, echoing the target, marker and transaction ID. Retries after a lost reply cannot re-enable a timed-out effect. This operation never writes the stored record.

[Tests and limitations](validation.md) cover the portable sender, receiver, wear leveling and simulated radio link.
