# K1 Max Lighting Service · Phase 1

The **Lighting** card in `K1MaxManager.exe` installs and manages `K1MaxLighting.exe`. The two executables share a folder under `C:\Program Files\K1MaxManager`. The standalone service starts automatically with Windows and runs under LocalService. Manager can stay closed. Opening Manager, installing a Manager update or deploying the executable leaves the service installation unchanged.

This phase verifies that the service can reach an already paired K1 Max ANSI RGB. It reads the keyboard version, active slot and radio revision. RGB stays unchanged. The user confirmed Phase 1 installation and testing. [Phase 2](solar-settings.md) stores coordinates and offset on the keyboard independently of the service. Service synchronization and scheduling are reserved for later phases. The service keeps its status in memory and writes no settings or log files. Windows maintains [the service registration](https://learn.microsoft.com/en-us/windows/win32/services/database-of-installed-services) itself.

## First physical check

1. Use the paired Windows PC with the keyboard switched to its BT slot. Disconnect USB and check that typing works. No keyboard or radio flash is required.
2. Open **K1 Max Manager**. In the **Lighting** card, choose **Install service** and accept the Windows administrator prompt. Expect **Running**, **Automatic** and version **0.0.1**.
3. Wait for **Bluetooth · Verified**. The first check is automatic. **Check Bluetooth** requests a fresh check immediately. Look for the keyboard and radio versions that match your installation.
4. Choose **Manage → Check in 15 s**. Close Manager before the 15 seconds expire. Wait about 30 seconds, then reopen Manager and choose **Manage** again. The last success timestamp should have advanced while Manager was closed. The session start time should be unchanged.
5. If the check fails, use **Copy log** and include the Lighting card status and the error code from **Manage**. Do not send device identifiers or keys.

**Running** reflects the Windows service state. **Verified** records the last successful Bluetooth check. It is a point-in-time result. The service checks at startup, after system resume, on manual request and after failures with delays of 15, 60 and then 300 seconds. A successful check stops periodic retries. If the keyboard is asleep or switched to another computer, select the paired slot and retry. A missing profile or access error in Session 0 requires investigation on the Windows host.

## Management and recovery

The primary button offers **Install service**, **Update service**, **Start service** or **Check Bluetooth** according to the installed version and state. **Manage** shows the last attempt and success, next scheduled check, uptime via start time, check count and the latest verified chip versions. It also provides restart, stop, reinstall and uninstall. Statistics reset on service restart.

Administrator approval is needed for system changes. Manager verifies its embedded service's SHA-256, stages and reads back the new executable, registers it for automatic startup and checks for the running state. An update stops the old process and retains a backup until the new service starts. A failed start attempts to restore the previous executable and its running state. A conflicting service with a different account or command path is left alone. Uninstall removes only the managed service registration and executable.

## Implementation and privacy

- The independent service uses native [Bluetooth GATT reads](https://learn.microsoft.com/en-us/windows/win32/api/bluetoothleapis/nf-bluetoothleapis-bluetoothgattgetcharacteristicvalue) and [writes](https://learn.microsoft.com/en-us/windows/win32/api/bluetoothleapis/nf-bluetoothleapis-bluetoothgattsetcharacteristicvalue). It groups Device Information and the vendor profile by device container, rejects ambiguous controllers and checks the product name, PnP ID and supported radio version.
- The encrypted version query uses the existing `OTA_INFO` request with a fresh random challenge. Only a matching confirmed A or B response succeeds. It cannot initiate a transfer. A cross-session mutex serializes foreground device operations and background checks.
- Manager obtains status over a local-only named pipe. It checks the server PID against Windows Service Control Manager. The only requests are status, check now and delayed check. Service management runs separately through fixed elevated actions. No desktop application, startup task or user-session agent is required by the service.
- The private deployment destination is configured outside the source tree. Deployment reads `~/.config/k1maxmanager/deploy.json` with a `target` string for OpenSSH and an optional numeric `port`. Use existing SSH keys or an agent and a verified host key. Keep credentials, host details and machine logs out of the repository.

## Build and deployment

`python3 scripts/build_updater.py` or `make manager` builds the service, embeds it with the firmware and produces the single Manager executable. The service version lives in `updater/service/VERSION`. See [the release workflow](../AGENTS.md). On a configured build machine, `python3 scripts/deploy_manager.py` publishes that verified build to the fixed Program Files destination. It leaves service registration and execution to the user. The deployment script is separate from tests and CI.

See [validation](validation.md) for what has been exercised in simulation and what is pending on native Windows.
