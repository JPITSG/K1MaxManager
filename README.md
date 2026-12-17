# K1MaxManager

Custom firmware and a Windows companion app for the **Keychron K1 Max** keyboard, ANSI layout with RGB backlight (87 keys).

![K1 Max Manager in the light theme: keyboard, radio and Lighting Service up to date, with installed and bundled versions](docs/images/manager.png)

The project has three parts:

- **Keyboard firmware.** A QMK/ChibiOS port for the keyboard's STM32F401, split into small, host-tested modules. It keeps the stock layers, RGB effects, wireless modes and factory controls, and adds VIA remapping. Bluetooth power use drops through [CPU idle between task ticks](docs/cpu-idle.md), [timer-assisted matrix scanning](docs/matrix-scanner.md) and a [prompt return to sleep](docs/background-wake.md) after radio wake-ups. It also adds [bounded reconnect recovery](docs/reconnect-recovery.md) and a [recovery loader](docs/recovery-loader.md) that keeps the USB-installed application as a fallback while a Bluetooth update is on trial.
- **Radio firmware patch.** A version-locked patch for the keyboard's LKBT51 Bluetooth and 2.4 GHz module. It supports up to 36 hours 24 minutes of connected idle (24 hours by default), adds opt-in Bluetooth suspend and [fixes READY stalls after Caps Lock feedback](docs/caps-lock-recovery.md). The patcher downloads Keychron's public radio image, checks its hash and patches it locally. The published Manager executable includes the patched radio image.
- **K1 Max Manager** (`K1MaxManager.exe`). A single Windows app with both firmware images built in. It [checks installed versions](docs/windows-updater.md#installed-versions) at launch over USB or an existing Bluetooth connection and installs each image over either connection. Every install is verified, and Bluetooth installs are signed. It can switch RGB over Bluetooth and save [idle timeouts](docs/windows-updater.md#idle-timeouts) and [solar settings](docs/solar-settings.md) on the keyboard. The optional **Lighting Service** enables RGB for the next keypress at sunset and switches it off at sunrise, shifted by an offset you choose. It calculates the schedule offline and keeps working while Manager is closed.

| Component | Current version |
|---|---|
| K1 Max Manager | 1.0.0 |
| Keyboard firmware | 0.1.2 |
| Radio firmware | 0.3.2 |
| Lighting Service | 0.0.4 |

## Screenshots

<table>
  <tr>
    <td colspan="2"><img src="docs/images/manager-dark.png" width="816" alt="K1 Max Manager in the dark theme, offering keyboard 0.1.2 over Bluetooth with the radio and Lighting Service still to update"></td>
  </tr>
  <tr>
    <td colspan="2" align="center">Update waiting (dark theme)</td>
  </tr>
  <tr>
    <td valign="top"><img src="docs/images/lighting-service.png" width="400" alt="Lighting Service in the dark theme: solar settings, automatic RGB schedule and service session"></td>
    <td valign="top"><img src="docs/images/solar-settings.png" width="400" alt="Solar settings: latitude, longitude, offset and today's RGB switch times"></td>
  </tr>
  <tr>
    <td align="center">Lighting Service (dark theme)</td>
    <td align="center">Solar settings</td>
  </tr>
  <tr>
    <td colspan="2" align="center"><img src="docs/images/timeouts.png" width="600" alt="Idle timeouts with Bluetooth set to 24 hours and wireless RGB set to 60 seconds"></td>
  </tr>
  <tr>
    <td colspan="2" align="center"><a href="docs/windows-updater.md#idle-timeouts">Idle timeouts</a></td>
  </tr>
</table>

## Requirements

- A Keychron K1 Max **ANSI RGB** (USB `3434:0A10`). The images do not fit ISO or JIS layouts, white-backlight models or other K1 versions.
- Windows 10 version 1703 or later, or Windows 11, on x64, for K1 Max Manager. Bluetooth features need the keyboard paired with that PC.

## Getting started

> [!WARNING]
> This firmware is unofficial. An interrupted or faulty install can leave the keyboard needing recovery through its USB bootloader. Read [flashing and recovery](docs/flashing.md) first. Keep Keychron's factory image and your VIA layout backup at hand.

1. [Download K1MaxManager.exe](https://raw.githubusercontent.com/JPITSG/K1MaxManager/main/dist/K1MaxManager.exe) or [build it](#building). Run it on the PC paired with the keyboard. For future Manager releases, use [App updates](docs/windows-updater.md#app-updates) in the title bar.
2. **Keyboard.** Unplug USB and remove the Space keycap. Hold the button underneath while plugging USB back in, and release it after about two seconds. When the Keyboard row shows **DFU ready**, choose **Set up via USB**. This installs the firmware and enrolls this PC and Windows account for signed Bluetooth updates. Windows needs the WinUSB driver for the bootloader once; the row shows **Driver needed** if it is missing.
3. **Radio.** Set the mode switch to **BT**, keep USB connected and choose **Flash by USB** in the Radio row. The transfer takes about two minutes.
4. Later updates can run over Bluetooth: choose **Update** in the Keyboard row, then in the Radio row.
5. To customize idle behavior, choose **Timeouts** in the title bar to set how long Bluetooth stays connected when idle and how long the wireless backlight stays on after typing. Choose **Save to keyboard**. The settings work with Manager closed.
6. For [automatic RGB](docs/lighting-service.md#automatic-rgb), open **Solar settings** and save your approximate coordinates. Then choose **Install** in the Lighting service row.

The [K1 Max Manager guide](docs/windows-updater.md) explains every row, status and button. You can also flash `k1max_ansi_rgb.bin` with QMK Toolbox, as [flashing and recovery](docs/flashing.md) describes.

## Keyboard controls

The four stock layers and their key assignments are unchanged. On the Windows layer, Fn+C cycles colors, Fn+Page Up/Down changes the effect and Fn+F5/F6 changes brightness. Fn plus the top-right lighting key toggles RGB. Fn+B shows the battery level on battery power, and Fn+N toggles NKRO. On wireless, Bluetooth **RGB on** and the sunset schedule wait for a keypress before lighting the keys. By default the backlight goes dark after 60 seconds idle while connected and normally after 20 seconds while disconnected. **RGB off** also turns off a lit backlight while you type. See [features and controls](docs/features.md) for the full list.

## Building

Linux is the tested build platform; on Windows use WSL2. You need:

- Git, Python 3.9–3.13 with venv and pip, and GNU Make
- the Arm GNU Toolchain (13.2.Rel1 is the reference compiler; GCC 10 or later works)
- `dfu-suffix` from dfu-util, and the system HIDAPI library
- native C and C++17 compilers for the host tests
- a MinGW-w64 x86_64 cross compiler with C++17 support for K1 Max Manager (select it with `--toolchain` or `MINGW_TOOLCHAIN`)

On Debian or Ubuntu:

```sh
sudo apt-get install git python3 python3-venv build-essential gcc-arm-none-eabi \
  binutils-arm-none-eabi libnewlib-arm-none-eabi dfu-util libhidapi-hidraw0
```

From the project checkout:

```sh
python3 scripts/manage.py setup            # pinned QMK checkout and Python tools in .deps/ and .venv/
python3 scripts/patch_radio.py --download  # fetch, verify and patch Keychron's radio image
./build.sh                                 # keyboard firmware (or: ./build.sh --toolchain /path/to/toolchain)
python3 scripts/manage.py test             # host tests
python3 scripts/build_updater.py           # dist/K1MaxManager.exe
```

The scripts work from any directory and pin every dependency. They leave global QMK configuration untouched and never flash a device. Outputs land in `dist/`:

- `K1MaxManager.exe`: the Windows app, with both firmware images and the Lighting Service built in
- `k1max_ansi_rgb.bin`: the complete keyboard image (recovery loader and application, with DFU suffix)
- `keychron_spi_tmode_fw0.3.2_idle24h.bin`: the patched radio image
- `k1max_ansi_rgb.json`: the VIA definition, plus `manifest.json`, `SHA256SUMS` and `size.txt` with build provenance

[GitHub Actions](.github/workflows/build.yml) builds the firmware with the pinned Arm toolchain and runs the sanitized tests on every push. Matching a published binary byte for byte requires the same compiler release.

## Documentation

- [K1 Max Manager](docs/windows-updater.md): the component table, firmware installs and Bluetooth tools
- [Flashing and recovery](docs/flashing.md): DFU, QMK Toolbox, VIA and factory images
- [Lighting Service](docs/lighting-service.md) and [solar settings](docs/solar-settings.md): automatic RGB
- [Wireless keyboard](docs/wireless-keyboard.md) and [wireless radio](docs/wireless-radio.md) updates
- [Radio patch](docs/radio-timeout.md): vendor source, exact changes and hashes
- [Features](docs/features.md): parity with the stock firmware and intentional changes
- [Architecture](docs/architecture.md): code layout, maintenance and versioning
- [Validation](docs/validation.md): test results and what has been confirmed on hardware

## Disclaimer

K1MaxManager is an independent project and is not affiliated with or endorsed by Keychron. Keychron and K1 Max are trademarks of their owner. Flashing custom firmware is at your own risk.

## License

K1MaxManager is released under the [MIT License](LICENSE).

The keyboard firmware is the exception, because it builds on Keychron's QMK firmware. `firmware/`, `patches/`, `via/` and files marked `GPL-2.0-or-later` stay under the [GNU GPL version 2 or later](LICENSES/GPL-2.0-or-later.txt), and so do keyboard images built from them. The radio patcher downloads Keychron's public image and patches it locally. The vendor firmware in the resulting image keeps its own terms. See [source and licensing](docs/provenance.md) for details.
