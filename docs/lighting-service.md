# K1 Max Lighting Service · Phase 3

The **Lighting** card in `K1MaxManager.exe` installs and manages `K1MaxLighting.exe`. The two executables share a folder under `C:\Program Files\K1MaxManager`. The standalone service starts automatically with Windows and runs under LocalService. Manager can stay closed. Opening Manager, installing a Manager update or deploying the executable leaves the service installation unchanged.

Version **0.0.2** reads [solar settings](solar-settings.md) over Bluetooth and keeps a copy in memory. The keyboard is the only persistent settings store. The service never sends a settings change or RGB command. Phase 4 will calculate solar times and switch RGB.

## Check synchronization

1. On a PC with keyboard **0.0.9** and radio **0.3.2**, select the paired BT slot. Reopen Manager. Choose **Update service** on the Lighting card and approve the Windows prompt. On a new installation choose **Install service**. Neither firmware image needs another flash.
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

**Verified** describes the last successful Bluetooth check. **Checks** counts attempts. **Pulls** counts completed record reads, including empty and invalid responses. The service starts with an empty cache, checks on startup, resume, manual request and Manager notifications, and retries failed attempts after 15, 60 and then 300 seconds. A busy keyboard gets a 15-second retry. After success it waits for an event. Opening Manage or leaving it open reads local status without waking the keyboard. For changes made on another host, select this PC’s BT slot and choose **Check Bluetooth**.

## Management and recovery

The primary button offers **Install service**, **Update service**, **Start service** or **Check Bluetooth**. **Manage** shows the last attempt and success, next scheduled check, start time, check count and the latest verified chip versions. It also provides restart, stop, reinstall and uninstall. If a check fails, use **Copy log** and include the error code from **Manage**. Keep the location and device identifiers private.

Administrator approval is needed for system changes. Manager verifies its embedded service's SHA-256, stages and reads back the new executable, registers it for automatic startup and checks for the running state. An update stops the old process and retains a backup until the new service starts. A failed start attempts to restore the previous executable and its running state. A conflicting service with a different account or command path is left alone. Uninstall removes only the managed service registration and executable.

## Implementation and privacy

- The independent service uses native [Bluetooth GATT reads](https://learn.microsoft.com/en-us/windows/win32/api/bluetoothleapis/nf-bluetoothleapis-bluetoothgattgetcharacteristicvalue) and [writes](https://learn.microsoft.com/en-us/windows/win32/api/bluetoothleapis/nf-bluetoothleapis-bluetoothgattsetcharacteristicvalue). It groups Device Information and the vendor profile by device container, rejects ambiguous controllers and checks the product name, PnP ID and supported radio version.
- The encrypted version query uses the existing `OTA_INFO` request with a fresh random challenge. Only a matching confirmed A or B response succeeds. It cannot initiate a transfer. A cross-session mutex serializes foreground device operations and background checks.
- Once the keyboard confirms a compatible version, the service reads four parts of one snapshot using a separate challenge. It verifies the part numbers, challenge, version marker, coordinate limits and CRC before replacing the cache. A partial reply or a failed integrity check leaves the previous verified data marked as cached. An explicit empty or invalid response removes the cached values.
- Manager reports a verified save or clear without sending the values. The service records the notification time, drops the old data and fetches the keyboard record itself. A reply started before the notification cannot overwrite that change. A successful editor read that differs from the cache or an unconfirmed edit also requests a fresh check. The edit timestamp only covers notifications received during this service session.
- Manager obtains status through a local named pipe and checks the server PID against Windows Service Control Manager. Service 0.0.1 and the original status command still work. Only a separate details request returns values. The pipe accepts local interactive clients, LocalService and SYSTEM. Other interactive users on the same computer may be able to request the cached location. Use approximate coordinates on shared machines.
- The service keeps no lighting files, registry preferences or logs. Manager excludes the settings from Activity and its log file. Windows maintains [the service registration](https://learn.microsoft.com/en-us/windows/win32/services/database-of-installed-services). Service management runs separately through fixed elevated actions.
- The private deployment destination is configured outside the source tree. Deployment reads `~/.config/k1maxmanager/deploy.json` with a `target` string for OpenSSH and an optional numeric `port`. Use existing SSH keys or an agent and a verified host key. Keep credentials, host details and machine logs out of the repository.

## Build and deployment

`python3 scripts/build_updater.py` or `make manager` builds the service, embeds it with the firmware and produces the single Manager executable. The service version lives in `updater/service/VERSION`. See [the release workflow](../AGENTS.md). On a configured build machine, `python3 scripts/deploy_manager.py` publishes that verified build to the fixed Program Files destination. It leaves service registration and execution to the user. The deployment script is separate from tests and CI.

See [validation](validation.md) for what has been exercised in simulation and what is pending on native Windows.
