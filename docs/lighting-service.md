# K1 Max Lighting Service · Phase 5

The **Lighting service** row in `K1MaxManager.exe` installs and manages `K1MaxLighting.exe`. The two executables share a folder under `C:\Program Files\K1MaxManager`. The standalone service starts automatically with Windows and runs under LocalService. Manager can stay closed. Opening Manager, installing a Manager update or deploying the executable leaves the service installation unchanged.

Version **0.0.4** reads [solar settings](solar-settings.md) over Bluetooth, calculates sunrise and sunset offline and controls RGB. The keyboard is the only persistent settings store. Valid saved settings activate the schedule when the service starts. Updating Manager alone leaves the installed service unchanged.

## Upgrade and check reliability

1. Reopen **K1 Max Manager** on the enrolled PC. With the existing radio 0.3.2 and the same Bluetooth slot selected, choose **Update** in the Keyboard row. Wait for keyboard **0.1.2** and successful running-image verification. The keyboard may restart several times. Leave the radio alone.
2. If the installed service is older than **0.0.4**, choose **Update** in the Lighting service row and approve the Windows prompt. Open **Manage**. Look for **Synced**, the expected schedule and **Watching reconnects**. Keep the saved coordinates private.
3. Pick the opposite RGB state with a Manager button. Expect **Manual** after the service checks. For a physical lighting key, choose **Check now** to see its effect without waiting for the next event. That check should preserve your choice. The service has no continuous key listener.
4. Switch to another Bluetooth slot and back without turning the keyboard off. The choice should survive. When Windows reports the reconnect, the session count advances. A full power cycle intentionally forgets the override. After the keyboard reconnects, the base lighting should match the schedule again.
5. With RGB enabled, let the wireless idle timeout expire. Choose **Check now** with the mouse. The keyboard should stay dark until a keypress. Status and indicator lights can still appear independently.
6. For a missed switch, use the [short test](#quick-physical-test) below. Put Windows to sleep across the switch and resume it. Allow five seconds for Bluetooth to settle plus time for the connection and readback. Only the current target should apply.

The watcher subscribes to [Windows device property changes](https://learn.microsoft.com/en-us/windows/win32/api/devquery/nf-devquery-devcreateobjectqueryfromid) for the verified device container. It uses the [connection status](https://learn.microsoft.com/en-us/windows/apps/develop/devices-sensors/device-information-properties) supplied by Windows. Initial enumeration and duplicate notifications do not trigger probes. An offline-to-online change schedules a check after 1.5 seconds. The API requires Windows 10 version 1809 or later and the driver must report the property. If **Watch unavailable** appears or a reconnect goes undetected, use **Check now**. Scheduled checks, retries and Windows resume still work.

## Automatic RGB

After the upgrade, wait for **Running**, **Verified** and **Synced**. Open **Manage** to see today’s events, the next switch, manual state and last schedule confirmation. All times are in the PC's local time zone.

| Setting | RGB on | RGB off |
|---|---|---|
| 0 seconds | Sunset | Sunrise |
| +3600 seconds | One hour after sunset | One hour before sunrise |
| −3600 seconds | One hour before sunset | One hour after sunrise |

With keyboard **0.1.1** or later, **On · Confirmed** means the backlight is enabled. At sunset a dark keyboard waits for the next physical keypress. Typing restarts the connected idle timer. The default is 60 seconds. Keyboard 0.1.2 adds [adjustable timeouts](windows-updater.md#idle-timeouts). At sunrise the keyboard disables the backlight and clears it even if you are typing. Status lights can still appear independently.

**Solar settings** previews changes as you type. Saving makes the service fetch and apply the new schedule. **Clear** removes the keyboard record and disables future switches. **Manage → Stop** pauses the service until it starts again, including at the next Windows startup. Neither action resets the current RGB state.

### Quick physical test

1. Note the original offset. Check **Manage → Automatic RGB** for **On · Confirmed** or **Off · Confirmed**.
2. In **Solar settings**, temporarily adjust the offset to put a switch a few minutes ahead. For example, if sunset is at 18:00 and it is now 18:15, an offset of 1080 seconds previews **RGB on** at 18:18. Check the preview and save. Leave the coordinates alone.
3. Wait for **Saved values synced**. Verify the date, time and direction under **Next switch**, then close Manager. Keep Windows awake and the paired BT slot selected. Allow a few seconds for Bluetooth delivery. For On, leave the keys untouched until after the switch, then press a key to light them. For Off, type across the switch and check that the backlight goes out.
4. Reopen Manager and verify **Last schedule confirmation** changed to the expected state and time. Restore the original offset and check that the normal schedule returns.

**Confirmed** means the keyboard reported that its base effect matches the scheduled target. The configured wireless idle timeout can still turn the lights off. **Manual** means the base setting differs from the target for an interval already handled. The keyboard remembers that interval in RAM across sleep and Bluetooth slot changes. The same interval remains in effect if the service restarts. A new interval, a change to the saved settings or a keyboard power cycle releases the override. If the schedule has no upcoming transition, the manual choice can last until settings change or the keyboard restarts.

**Pending** means the service needs a fresh keyboard check. **Retry pending** means it could not confirm the command. **Declined** means the keyboard explicitly refused it. Check the battery and wake the keyboard, then choose **Check now**. An explicit refusal leaves the service waiting for another check or transition rather than repeatedly requesting light from a low battery.

### Calculation and timing

The service uses the US Naval Observatory's [approximate solar coordinates](https://aa.usno.navy.mil/faq/sun_approx) and [standard horizon definition](https://aa.usno.navy.mil/faq/RST_defs). Sunrise and sunset occur when the solar center crosses 50 arcminutes below a level horizon. Terrain, weather and room lighting can shift actual visibility. The schedule uses UTC instants to whole seconds. Manager converts each timestamp independently, including across daylight-saving changes. The editor marks a switch on an adjacent date with **−1d** or **+1d**.

Positive offsets shorten each night. Negative offsets shorten each day. When both ends meet or cross, the service skips the entire shortened interval. Polar day keeps the base RGB off and polar night keeps it on, subject to the offset at the seasonal boundaries. A missing event appears as a dash. The service looks more than a year ahead and rechecks the forecast at UTC midnight without waking the keyboard.

The service wakes for the next switch, a settings update, a manual check, resume, reconnect or a retry. Clock changes recalculate the forecast. At a switch the service rechecks the keyboard and current record under the device lock before sending an explicit On or Off. If Bluetooth is unavailable, the service keeps the forecast in memory and retries. A late check applies the current target and skips missed commands. A sleeping PC cannot switch the keyboard until it wakes. During suspend the service defers new work. Resume requests are combined during a five-second settling period. A later request cannot postpone an earlier deadline.

## Check synchronization

1. On a PC with keyboard **0.1.1** and radio **0.3.2**, select the paired BT slot. Reopen Manager. If an update is available, choose **Update** in the Lighting service row and approve the Windows prompt. On a new installation choose **Install**. Neither firmware image needs another flash.
2. Wait for **Running**, **Verified** and **Synced**. Open **Manage** and check the latitude, longitude and signed offset locally. **Last pull from keyboard** should show a recent time. **Last edit in Manager** starts empty, including when you saved settings before updating the service.
3. Open **Solar settings**. Change the offset by one second, save and wait for **Saved values synced**. Check **Manage** for the new value and both times. Restore the original offset the same way. You do not need to share coordinates or clear your settings.
4. To check operation without Manager, select **Manage → Check in 15 s**, then close Manager. Wait about 30 seconds. Reopen it and look in **Manage** before opening the editor. The pull count and time should have advanced with the same service start time.
5. For a cold start, choose **Manage → Restart**. The counters and edit history reset. The service must fetch the saved values again. If it starts offline it has no location until the first successful read.

### What the status means

| Solar sync | Meaning |
|---|---|
| Synced | The last check read a complete, valid keyboard record. |
| Cached | A previous valid record is in memory. A new check is pending or the latest attempt failed. |
| Waiting / Syncing | No current record is available yet. |
| Not set | The keyboard explicitly reported an empty record. Three saved zero values are valid and distinct from this state. |
| Invalid record | The keyboard reported a damaged record. The service drops the previous values. Use the editor to clear and save a new record. |
| Update service / Update keyboard | The installed version lacks settings synchronization or storage. |

**Verified** describes the last successful Bluetooth check. **Checks** counts attempts. **Pulls** counts completed record reads, including empty and invalid responses. The service starts with an empty cache and retries failed exchanges after 15, 60 and then 300 seconds. A busy keyboard gets a 15-second retry. After success it waits for a scheduled switch or another event. Opening Manage or leaving it open reads local status without waking the keyboard. For changes made on another host, select this PC’s BT slot and choose **Check** in the Lighting service row.

## Management and recovery

The row's main button offers **Install**, **Update**, **Start** or **Check**. **Manage** shows the last attempt and success, next scheduled check, start time, check count and the latest verified chip versions. It also provides restart, stop, reinstall and uninstall. If a check fails, use **Copy log** and include the error code from **Manage**. Keep the location and device identifiers private.

Administrator approval is needed for system changes. Manager verifies its embedded service's SHA-256, stages and reads back the new executable, registers it for automatic startup and checks for the running state. An update stops the old process and retains a backup until the new service starts. A failed start attempts to restore the previous executable and its running state. A conflicting service with a different account or command path is left alone. Uninstall removes only the managed service registration and executable.

## Implementation and privacy

- The independent service uses native [Bluetooth GATT reads](https://learn.microsoft.com/en-us/windows/win32/api/bluetoothleapis/nf-bluetoothleapis-bluetoothgattgetcharacteristicvalue) and [writes](https://learn.microsoft.com/en-us/windows/win32/api/bluetoothleapis/nf-bluetoothleapis-bluetoothgattsetcharacteristicvalue). It groups Device Information and the vendor profile by device container, rejects ambiguous controllers and checks the product name, PnP ID and supported radio version.
- The encrypted version query uses the existing `OTA_INFO` request with a fresh random challenge. Only a matching confirmed A or B response succeeds. It cannot initiate a transfer. A cross-session mutex covers foreground transfers through reboot and verification. The service makes no device request if Manager holds the lock. A busy check does not increase the transport backoff. Successful keyboard and radio updates request a new check after releasing the lock.
- Once the keyboard confirms a compatible version, the service reads four parts of one snapshot using a separate challenge. It verifies the part numbers, challenge, version marker, coordinate limits and CRC before replacing the cache. A partial reply or a failed integrity check leaves the previous verified data marked as cached. An explicit empty or invalid response removes the cached values.
- On 0.1.0 and later the service sends a [conditional RGB request](solar-settings.md#interval-check) after a complete, fresh settings read. On 0.0.9 only the previous eight-byte automatic RGB commands are available. Earlier keyboards receive version checks only. The service has no write command for settings or firmware.
- A manual button in Manager requests a follow-up check on the new versions. Local keyboard changes appear in the panel at the next check. Viewing status alone sends no Bluetooth traffic. A verified check on these versions with valid settings normally needs one version request, four settings reads and one interval check. An unchanged interval never renews RGB activity.
- Manager reports a verified save or clear without sending the values. The service records the notification time, drops the old data and fetches the keyboard record itself. A reply started before the notification cannot overwrite that change. A successful editor read that differs from the cache or an unconfirmed edit also requests a fresh check. The edit timestamp only covers notifications received during this service session.
- Manager obtains status through a local named pipe and checks the server PID against Windows Service Control Manager. Versions 0.0.1 through 0.0.3 retain their existing pipe formats. Only detail views request settings. The latest reply adds connection monitoring state and the session reconnect count. No device ID is sent. The pipe accepts local interactive clients, LocalService and SYSTEM. Other interactive users on the same computer may be able to request the cached location. Use approximate coordinates on shared machines.
- The service keeps no lighting files, registry preferences or logs. Manager excludes the settings from Activity and its log file. Windows maintains [the service registration](https://learn.microsoft.com/en-us/windows/win32/services/database-of-installed-services). Service management runs separately through fixed elevated actions.
- The private deployment destination is configured outside the source tree. Deployment reads `~/.config/k1maxmanager/deploy.json` with a `target` string for OpenSSH and an optional numeric `port`. Use existing SSH keys or an agent and a verified host key. Keep credentials, host details and machine logs out of the repository.

## Build and deployment

`python3 scripts/build_updater.py` or `make manager` builds the service, embeds it with the firmware and produces the single Manager executable. The service version lives in `updater/service/VERSION`. See [the release workflow](architecture.md#versions-and-releases). On a configured build machine, `python3 scripts/deploy_manager.py` publishes that verified build to the fixed Program Files destination. It leaves service registration and execution to the user. The deployment script is separate from tests and CI.

See [validation](validation.md) for what has been exercised in simulation and what is pending on native Windows.
