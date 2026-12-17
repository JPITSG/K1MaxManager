# K1 Max Manager

`dist/K1MaxManager.exe` is the Windows x64 application for K1 Max ANSI RGB. It embeds both firmware images and the optional [K1 Max Lighting Service](lighting-service.md). Opening Manager does not install or run the service. Firmware operations retain their existing permissions. Service management requests administrator approval.

Manager opens in the light theme on first use. The sun or moon button in the title bar switches the window, Help and confirmation dialogs between light and dark. The choice is saved for your Windows account in `HKCU\Software\K1MaxManager` (the `DarkMode` DWORD). Switching themes leaves the active transfer, log and **Keep settings** choice intact.

Manager paints its own title bar on Windows 10 and 11. Drag it to move the window, double-click it to maximize, and right-click it or press Alt+Space for the window menu. The maximize button offers Windows 11 snap layouts. The window resizes from its edges and never gets smaller than its design size, unless the screen is smaller.

## App updates

Choose **App updates** in the title bar to compare the running Manager version with the latest release on GitHub. On first use, Manager checks automatically at startup and every hour while open. It waits until the keyboard and service controls are idle before offering an update.

- **Install and restart** replaces Manager and opens it again. Select **Reopen App updates after restart** to see the result. Updating Manager leaves the installed keyboard firmware, radio and Lighting Service unchanged. Use their rows to update them separately.
- **Close** dismisses the offer. **Ignore this version** skips automatic offers for that release. A manual check still offers it and can also **Reinstall and restart** the current version. Manager refuses downgrades.
- Click the red **Checking…** button or **Stop check** to cancel a download. Clear **Check automatically at startup and every hour** to use manual checks only. Manager saves this choice and the ignored version under `HKCU\Software\K1MaxManager` as `AutoCheckForUpdates` and `IgnoredUpdateVersion`.

Keep the filename `K1MaxManager.exe`. The Program Files installation asks for Windows administrator approval. A portable copy can update in a writable folder when run as a standard user. If the replacement fails to start or exits before confirming startup, the helper tries to restore the previous copy. If startup stalls, it keeps a backup in the Manager folder.

Manager requests the signed release information from GitHub over HTTPS. Automatic checks download the executable only for a newer release you have not ignored. The requests contain no keyboard identifiers, settings or activity logs. Manager verifies the release signature, file length, SHA-256, Windows application type and version before replacement. The [release signing key](architecture.md#versions-and-releases) is separate from the key used to enroll your keyboard.

## Installed versions

The table lists the keyboard, radio and Lighting Service with their installed and bundled versions side by side. A note under a row says what to do when something needs attention, and a banner above the table offers the recommended update.

| Row | Installed version | Status |
|---|---|---|
| Keyboard | USB device version or the running slot’s Bluetooth reply | Up to date, Update available, Newer, Checking, Updating, Verified, DFU ready, Driver needed, Multiple devices, USB offline, Unavailable |
| Radio | USB bridge (command `0x60` in BT mode) or Bluetooth Device Information | Up to date, Update available, Newer, Checking, Reading, Updating, Switch to BT, No reply, No bridge, Unavailable, USB offline |
| Lighting service | Windows Service Control Manager, installed executable version and live status | Not installed, Running, Stopped, Update available, Working, Checking, Unavailable |

With USB unplugged, Manager checks once at launch for a single paired K1 Max that Windows reports as connected over Bluetooth. The **Installed** columns start with dashes. As soon as the check finishes, **Last BT check** shows the versions Manager read. If both are older than the bundle, update the keyboard first. The **Verified** label requires a separate check of the running image’s SHA-256.

If the keyboard was asleep or disconnected, select this PC’s BT slot, tap Shift and choose **Rescan**. Manager does not poll Bluetooth in the background. The version check works without the Lighting Service and leaves firmware and settings alone. Older radios can report their own version but require USB to check the keyboard. USB and DFU devices take priority over the Bluetooth check.

Choose **Install** in the Lighting service row to install and start it. Use **Manage** for status, delayed testing, restart, stop, reinstall and removal. A newer bundle offers **Update**. [Lighting Service 0.0.4](lighting-service.md#automatic-rgb) applies the current schedule on startup when the keyboard has valid settings.

Builds before 0.0.1 report the inherited Keychron value 1.0.0, which is shown as **Update available**. The keyboard row also reports the transport mode and whether the firmware has the maintenance mode the radio update needs.

## Idle timeouts

Use keyboard **0.1.2** or later and a supported radio (0.3.0, 0.3.1 or 0.3.2). If the keyboard is on 0.1.1, choose **Update** in the Keyboard row first. Radio 0.3.2 and Lighting Service 0.0.4 need no update. These settings work without the service.

1. Select the Bluetooth slot paired with this PC and wake the keyboard. Click **Timeouts** in the title bar. Manager reads both values over Bluetooth.
2. Enter whole numbers for the settings below. For a 15-minute Bluetooth timeout, enter 0 hours and 15 minutes.
3. Choose **Save to keyboard** and wait for **Saved and verified on the keyboard.** Manager reads the record back in a new transaction. Both settings apply immediately and persist across power cycles and host changes.

| Setting | Range | Default | Effect |
|---|---|---|---|
| Bluetooth connection | 1 min to 36 h 24 min | 24 h | Sets the radio's connected idle limit. The host, a weak signal or low battery can end a connection sooner. |
| Wireless RGB | 1 to 3600 seconds | 60 seconds | Sets how long enabled RGB stays on after the last press or release while connected over Bluetooth or 2.4 GHz. |

**Read** discards edits and reloads the keyboard. **Defaults** fills in the original values. Choose **Save to keyboard** to apply them. If another paired host changed the settings, read again before saving. A factory reset restores both defaults.

Changing the RGB timeout leaves a dark keyboard dark. A shorter timeout can turn the backlight off immediately if the last keystroke was long enough ago. Loss of the wireless connection can also shorten the lighting interval. USB lighting, status indicators, pairing and reconnect timing keep their usual behavior.

![Idle timeouts in Manager](images/timeouts.png)

## Solar settings

**Solar settings** in the title bar opens the [editor](solar-settings.md) for Bluetooth read, save and clear operations on keyboard 0.0.9 or later. The keyboard stores the three values. Manager checks readback and excludes the coordinates and offset from logs. For [manual overrides and reconnect monitoring](lighting-service.md#upgrade-and-check-reliability), install keyboard 0.1.2 over Bluetooth from the Keyboard row and choose **Update** in the Lighting service row if your service is older than 0.0.4. Keep radio 0.3.2. The service reads the keyboard independently and holds the values in memory. The editor previews today’s sunrise, sunset and adjusted switch times. **Manage** shows the live target, next switch, last schedule confirmation, last pull and the last save or clear reported this session.

## Wireless keyboard and radio updates

See [Phase 6 installation and failure handling](wireless-radio.md) before the first update. The Keyboard and Radio rows each have a **Bluetooth** button, which reads **Update** when the installed version is older. Both use the account enrolled during USB setup. Keep the same PC and BT slot selected. Use at least 60% battery or stable USB power for the radio.

1. With an enrolled keyboard and radio 0.3.0, 0.3.1 or 0.3.2, choose **Update** in the Keyboard row. Expect several restarts as the keyboard returns to A and installs 0.1.2 in B. Wait for the running version, slot and SHA-256 check.
2. If the radio already reports 0.3.2, stop here. Otherwise run **Stage test** to check delivery of the compressed radio copy without installation.
3. Choose **Update** in the Radio row. Keep power on while the radio is offline. Wait for **Radio 0.3.2 verified over Bluetooth.** The app displays the most recent Bluetooth checks when USB is disconnected.

New enrollments use **Set up via USB** to install 0.1.2 directly in Slot A. **Flash by USB** in the Keyboard row installs 0.1.2 as wired recovery and replaces enrollment. **Flash by USB** in the Radio row is the separate USB radio update.

## Wireless staging test

The Phase 6 test uses the same package and memory layout as the radio installation with a distinct signed test ticket. It requires the current enrolled keyboard. **Pause test** and **Resume test** recheck saved pages. After a power cycle the portion in RAM must be resent. See [the original Phase 3 procedure](wireless-staging.md) for historical details.

## Bluetooth RGB

For a new installation use the [keyboard instructions](#keyboard-stm32-dfu) first and the [radio instructions](#radio-lkbt51) second. Skip a component if it is already current. The bundled versions are **keyboard 0.1.2** and **radio 0.3.2**. Select the Bluetooth slot paired to this PC. USB can now be unplugged.

Choose **RGB off** or **RGB on** in the Backlight panel. The acknowledgement comes from the keyboard via Bluetooth. The keyboard and radio rows can show **USB offline** during normal wireless control. On keyboard 0.1.2, **RGB on** enables the backlight for the next keypress. Repeating On leaves a lit backlight and its configured idle timer alone. **RGB off** clears the base lighting even while you type and prevents further typing from relighting it. The setting is temporary and preserves local controls and status indicators. See the [Phase 2 protocol and hardware checks](bluetooth-link.md#phase-2-on-a-keyboard).

## Bluetooth link test

**Test link** in the Bluetooth link panel runs a temporary read/write check against the paired K1 Max on Windows 10 version 1703 or later. No firmware installation is needed. It works with USB unplugged. A data cable lets the app independently check the Bluetooth test values through the STM32. The link test leaves the installed versions alone. Use **Rescan** to refresh them.

1. Select **BT** and the slot paired to this PC. Confirm you can type over Bluetooth. Close VIA and other keyboard tools.
2. Connect USB without changing the mode switch. Wait for the installed versions to appear. Choose **Test link**. Expect **Bluetooth passed 2/2** and **USB bridge passed 2/2**.
3. Unplug USB, wake the keyboard, wait for **USB disconnected**, then choose **Test link** again. Expect **Bluetooth passed 2/2** and **USB bridge not tested**.

If the USB check is unconfirmed, check that the cable supports data, choose **Rescan**, wait for the radio version and retry. For other failures, record the result and the last Bluetooth entries in **Activity**. See [Phase 1 and the wireless roadmap](bluetooth-link.md) for what the checks prove. **Flash by USB** needs a cable. The **Bluetooth** buttons work without one after setup.

## Keyboard (STM32 DFU)

1. Unplug the USB cable and remove the Space keycap.
2. Hold the reset button beneath it, plug in USB, release after about 2 s. Holding Esc while plugging in also enters the bootloader, but QMK then resets the keyboard's settings.
3. At **DFU ready**, choose whether to keep settings. Use **Set up via USB** for wireless enrollment or **Flash by USB** for wired recovery.

Keep power connected through verification and restart. The updater reads the existing loader and leaves a matching one intact. It writes and checks the primary application before replacing a different loader. The reset vectors are written last, then the updater reads everything back before leaving DFU. It never erases sector 5. An interruption can require the physical DFU procedure above, especially while sector 0 is being replaced.

**Keep settings** (default) skips the 16 KiB QMK settings sector at `0x08004000`. The firmware can still reset settings if their layout is incompatible. With this choice turned off the updater erases that sector and verifies it is blank. Full-image tools such as QMK Toolbox overwrite it either way. Export important VIA mappings and macros before flashing.

The bootloader (`STM32 BOOTLOADER`, 0483:DF11) must be bound to Windows' WinUSB driver once per PC. If the driver is missing, the Keyboard row shows **Driver needed**. Without downloads: Device Manager › STM32 BOOTLOADER › Update driver › Browse my computer › Let me pick › Universal Serial Bus devices › WinUsb Device. Zadig (WinUSB) and QMK Toolbox's driver installer also work. The updater does not install drivers or certificates itself.

Before writing, the updater requires exactly one bootloader, a DfuSe (DFU 1.1a) interface with the expected sector layout at `0x08000000` and enough accessible flash for the image. It checks the loader and application vectors, their SHA-256 digests, the DFU suffix target (0483:DF11) and the CRC.

## Radio (LKBT51)

These steps cover wired installation. For Bluetooth use [the Radio row's Bluetooth button](wireless-radio.md).

1. Flash the keyboard first if it shows **Update available**. Radio flashing needs keyboard firmware with maintenance protocol 2 (this project's builds since 2026-09-08).
2. Set the mode switch to **BT** and keep the USB cable connected.
3. Choose **Flash by USB** in the Radio row. The transfer takes about two minutes; do not type, switch modes or unplug.

This is the protocol of the hardware-verified [Windows diagnostic updater](radio-updater.md), ported to C: exclusive maintenance mode, 16-byte indexed blocks with running-CRC acknowledgements and bounded retries, final verification, activation, and a fresh version query after the radio restarts. Maintenance mode is always exited afterwards, including after a failure. It uses a hardware reset, not the pairing-erasing factory reset.

## Starting from idle

On an already paired K1 Max, update over Bluetooth from the Keyboard row first, then from the Radio row. The first update still runs through the previously installed radio. After installing radio 0.3.2, let the connected keyboard idle until its lighting goes out. Without pressing a key, choose **Bluetooth** in both rows again. Current versions are verified without another installation. For a transfer test, **Stage test** exercises the signed upload without activation.

For an explicit update, Windows attempts [uncached service discovery](https://learn.microsoft.com/en-us/windows/apps/develop/devices-sensors/gatt-client) even if an initially selected paired device is marked offline. A disconnected keyboard that has stopped listening can still require a physical wake. Awake or asleep, the app checks the same single paired device, service and characteristic properties, model, PnP ID and radio revision before sending update messages.

On Windows 11 the app requests [temporary high throughput](https://learn.microsoft.com/en-us/uwp/api/windows.devices.bluetooth.bluetoothledevice.requestpreferredconnectionparameters) while an update or staging check is open. It releases the request on disconnect, completion or error. Windows may decline the request. Windows 10 and other unsupported configurations use the existing connection. The app logs which path was used.

Discovery and the initial keyboard challenge share a 25-second asynchronous wait budget. The updater retries the read-only version request after missed replies. It can recheck power for about four seconds while the first post-sleep reading arrives. The 30% keyboard and 60% radio battery requirements are unchanged. During authorization, the app shows the acknowledged block count out of 232. Each advancing header reply renews a 15-second wait budget. Restart and local radio installation have separate waits. If a keyboard remains offline, select its paired BT slot and tap Shift once before retrying.

## Bluetooth access during discovery

After checking the model and radio version, Manager requests only the required value on the vendor service. Activity shows `1912/2B12` for version checks, updates, RGB and settings or `1912/2B15` for **Test link**. **Bluetooth verified** in the Lighting service row describes the service's last check. Manager opens its own connection.

If Windows denies discovery of that value or reports a sharing conflict, Manager closes its Bluetooth handles and tries once more after half a second. It keeps the original startup deadline, checks the same paired device and radio revision again, [requests access](https://learn.microsoft.com/en-us/uwp/api/windows.devices.bluetooth.genericattributeprofile.gattdeviceservice.requestaccessasync) and [opens the service for shared use](https://learn.microsoft.com/en-us/uwp/api/windows.devices.bluetooth.genericattributeprofile.gattdeviceservice.openasync). The version check skips the explicit access request and tries shared access directly. A permission refusal or another discovery failure ends the attempt. This retry covers discovery only. It never repeats a firmware command.

For an initial discovery failure before **encrypted update channel ready**, the transfer has not started. Leave the Lighting Service installed. Close any other keyboard utilities, reopen Manager and retry the same action. If access still fails, use **Copy log** before closing Manager.

## Logs

**Copy log** copies every Activity entry from the current session, including earlier lines trimmed from the scrolling display. It works during a transfer and ignores the current text selection. The button briefly reads **Copied** on success or **Retry copy** if the clipboard is unavailable. Raw USB reports stay in the local file.

Update messages include elapsed milliseconds from the start of the worker job. Look for discovery, the device identity, the first keyboard reply, signing, battery readiness, header acknowledgements and the first acknowledged image blocks. If a delay recurs, copy the log before closing the updater.

The activity panel shows progress. Each session also writes a log, including every raw HID report of a radio transfer, to `%LOCALAPPDATA%\K1MaxManager\logs`. Keep logs private if they contain device identifiers.

## Build

```sh
./build.sh --toolchain /path/to/arm-gnu-toolchain   # keyboard image
python3 scripts/patch_radio.py --download            # radio image
python3 scripts/build_updater.py                     # dist/K1MaxManager.exe
```

The build first compiles the service and embeds its version and SHA-256. It uses the MinGW-w64 x86_64 cross compiler (`--toolchain`, `MINGW_TOOLCHAIN`, `/opt/mingw-w64-gcc-*` or `PATH`) and the project's Pillow for the app icon. It turns the icons in `updater/assets/icons` into drawing paths (`scripts/make_icons.py`) and embeds the interface fonts in `updater/assets/fonts`. The build refuses to embed a keyboard image older than its sources, a radio image other than the reviewed hash, or versions that do not fit their fields. The executable is statically linked and byte-reproducible. The build adds its SHA-256 to `dist/SHA256SUMS`.

For screenshots and device-free UI checks, build the separate preview executable. It uses simulated states, skips hardware access and neither reads nor saves your theme preference.

```sh
python3 scripts/build_updater.py --preview
```

On Windows, run `.\build\updater\K1MaxManager-preview.exe --state=radio --dark` to see a radio transfer. Omit `--dark` for light mode. Add `--open=updates`, `timeouts`, `solar`, `service`, `help`, `flash` (with `--state=dfu`) or `confirm` to open that dialog. Add `--check` to verify that text fits, that no button clips or overlaps, that the painted title bar answers like the system's, that a larger window stretches, that a dialog drags and closes from its own header and cannot be resized, and that the transfer state and disabled controls survive a theme change. The check exits with code 0 on success. Available states are `ready`, `none`, `btchecking`, `btcurrent`, `btupdate`, `btradio`, `btlegacy`, `btnewer`, `btoffline`, `multiple`, `usb`, `reading`, `nobridge`, `noreply`, `current`, `update`, `dfu`, `driver`, `flash`, `radio`, `complete`, `failed`, `ble`, `bleonly`, `blebusy`, `blepartial`, `blefail`, `rgbon`, `rgboff`, `rgbwait`, `rgbfail`, `stage`, `paused`, `verified`, `setup`, `ota`, `reboot`, `installed`, `rollback`, `rfupload`, `rfflash`, `rfok`, `rferror`, `waking`, `authorizing`, `service`, `svcstop`, `svcupdate`, `svcoffline`, `svcdenied`, `svcsync`, `svcempty`, `svcinvalid`, `svccached`, `svclegacy`, `svcretry`, `svcdeclined`, `svcmanual` and `svcnowatch`. The opt-in `--check-copy` preview test overwrites the clipboard and checks a long Unicode log. Use it on an isolated test desktop.

`updater/core` holds the portable logic (DfuSe engine, radio bridge, image and version checks); `updater/win` the Win32 interface and USB access (SetupAPI, HID, WinUSB loaded on demand). `tests/test_updater.py` runs the core against simulated devices: an STM32 bootloader state machine with erase/program/read-back semantics and faults, and the keyboard bridge with a radio that loses and duplicates acknowledgements, reboots and stops answering. It also cross-compiles the Windows sources.

## Verification status

The graphite interface passed device-free checks under Wine at 100%, 150% and 200% scaling. Wine's GDI+ draws shapes without antialiasing, and Wine cannot show how the title bar behaves on a Windows desktop, so the appearance and the title bar both await a look on Windows. The user reported [successful Phase 1 Bluetooth tests](validation.md) with and without USB on Windows. The user also confirmed RGB, staging and the Phase 4 wired test. The user confirmed the Phase 5 update to 0.0.6 over Bluetooth. The user reported successful Phase 6 upgrades with repeated keypresses during startup at 0%, then confirmed both Bluetooth update paths worked after the wake changes. The user confirmed the subsequent 0.0.9 keyboard upgrade and solar settings save. The log does not establish whether the new discovery retry ran. The radio protocol itself is the one previously verified with the C# updater.
