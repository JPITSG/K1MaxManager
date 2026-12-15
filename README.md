# K1 Max ANSI RGB firmware

A dedicated firmware project for the **Keychron K1 Max, ANSI, RGB, 87-key** keyboard. The application has been rebuilt into small modules, with fixes and power improvements over the supplied QMK checkout. Bluetooth connected idle retention is configured for **24 hours (86,400 seconds)** with the [patched LKBT51 radio firmware](docs/radio-timeout.md). The keyboard image alone retains a 12-hour timeout on the analyzed stock radio.

This is a QMK/ChibiOS-based port. It uses the existing LKBT51 radio module and retains the hardware support needed for USB, Bluetooth, 2.4 GHz, EEPROM, RGB effects, and factory recovery. A separate, version-locked binary patch extends the radio timeout; the keyboard and radio images target different chips. The parity baseline is the supplied source revision `dc3202d`; see [feature parity](docs/features.md) for exactly what is carried over.

Bluetooth power improvements include [CPU idle between task ticks](docs/cpu-idle.md), [timer-assisted matrix scanning](docs/matrix-scanner.md), and [prompt return to STOP after background radio wakes](docs/background-wake.md). RGB features and the 24-hour timeout remain available. Custom radio 0.2.8 corrects [READY stalls after Caps feedback](docs/caps-lock-recovery.md), with matching keyboard fixes for stale acknowledgments and rejected reports. It keeps ordinary Bluetooth suspend; experimental deep retention remains withdrawn after [idle wake failures](docs/idle-recovery.md).

[K1 Max Manager](docs/windows-updater.md) embeds **keyboard 0.1.0**, **radio 0.3.2** and the optional [Lighting Service 0.0.4](docs/lighting-service.md). On a keyboard enrolled in Phase 5, use the same PC and Windows account. Choose **Keyboard via BT** first, check the signed delivery with **Stage test**, then choose **Radio via BT**. See [Phase 6 instructions and recovery limits](docs/wireless-radio.md) before the first installation. Keep power on throughout the Bluetooth outage. [Versions and releases](docs/architecture.md#versions-and-releases) describes the bump-and-build workflow.

Use [Solar settings](docs/solar-settings.md) to store approximate latitude, longitude and a signed offset on the keyboard over Bluetooth. With keyboard 0.1.0 and radio 0.3.2, choose **Update service** to enable [automatic RGB](docs/lighting-service.md#automatic-rgb). The service turns RGB on at sunset plus the offset and off at sunrise minus the offset. It calculates the schedule offline, keeps settings in memory and works with Manager closed. Open **Lighting → Manage** for the next switch, [manual overrides and connection monitoring](docs/lighting-service.md#upgrade-and-check-reliability).

The Windows app also has a [Bluetooth link test](docs/bluetooth-link.md). The user confirmed both runs and the independent USB bridge check on keyboard 0.0.1 and radio 0.2.8. The wired update paths remain available for setup and recovery.

The keyboard also has [bounded, keypress-driven reconnect recovery](docs/reconnect-recovery.md) when a radio attempt ends in sleep or its final notification is missed. The retry deadline continues through MCU STOP; ordinary connected use adds no periodic work. The reconnect correction is independent of the RGB feature.

The user confirmed Bluetooth RGB, wireless staging, the Phase 4 Slot A test and the Bluetooth upgrade to 0.0.6. The Phase 6 upgrades to 0.0.7 and 0.3.1 also succeeded. The user subsequently confirmed both [idle-start updates](docs/windows-updater.md#starting-from-idle) and the keyboard upgrade to 0.0.9. Radio 0.2.6 remains withdrawn. See [validation](docs/validation.md) for details.

## Build

Requirements: Git, Python 3.9–3.13 with venv/pip, GNU Make, Arm GNU Toolchain, `dfu-suffix` (from dfu-util), and the system HIDAPI library used by QMK's CLI. GCC 13.2.Rel1 is the reference compiler; GCC 10+ is accepted. Host tests need native C and C++17 compilers.

[GitHub CI](.github/workflows/build.yml) downloads Arm GNU Toolchain 13.2.Rel1 from Arm, verifies the archive's SHA-256, and runs the build and sanitized tests. Its installation uses GitHub's temporary directory. Distribution compilers can build locally, but matching the published binary requires the same compiler release. Compiler/linker flags, compiler search paths, and Make override variables inherited from the shell are cleared for firmware builds; change the checked-in configuration to customize build options.

On Debian/Ubuntu, the distribution tools can be installed with:

```sh
sudo apt-get install git python3 python3-venv build-essential gcc-arm-none-eabi binutils-arm-none-eabi libnewlib-arm-none-eabi dfu-util libhidapi-hidraw0
```

From the project checkout:

```sh
python3 scripts/manage.py setup
python3 scripts/patch_radio.py --download
./build.sh
python3 scripts/manage.py test
python3 scripts/build_updater.py   # optional: K1 Max Manager, needs MinGW-w64
```

If the compiler is outside `PATH`, select its installation directory explicitly:

```sh
./build.sh --toolchain /path/to/arm-gnu-toolchain --jobs 4
# Equivalent: ARM_TOOLCHAIN=/path/to/arm-gnu-toolchain ./build.sh
```

The scripts work from any current directory, create their own `.venv` and `.deps`, pin QMK/submodule/Python versions, and do not change global QMK configuration. No `/root`, `/opt`, root account, shell profile, or globally installed QMK is required. `MAKE=gmake` selects GNU Make where needed. Use a checkout path without whitespace because QMK's Makefiles require it. Windows builds use WSL2; macOS requires the corresponding GNU Make, ARM toolchain, Python, dfu-util, and HIDAPI packages. Linux is the locally validated platform.

An existing clone can optionally accelerate the **initial** setup: `python3 scripts/manage.py setup --reference /path/to/qmk`. The clone is only a source of Git objects; builds use the project's own detached dependencies. Subsequent builds work offline once setup has completed.

Outputs in `dist/`:

- `K1MaxManager.exe` bundles both firmware images and the independent Windows service. See [the Manager guide](docs/windows-updater.md).
- `k1max_ansi_rgb.bin` includes the recovery loader, a settings gap, the primary application and the DFU suffix.
- `keychron_spi_tmode_fw0.3.2_idle24h.bin`: separate radio firmware with the 24-hour timeout, opt-in ordinary Bluetooth suspend and corrected READY handling; see [reproduction](docs/radio-timeout.md) and [the Caps correction](docs/caps-lock-recovery.md).
- `.elf` and `.map` describe the primary application. Loader symbols, setup artifacts and the separately linked wireless image stay in `build/boot/`.
- `.json`: VIA definition; `manifest.json`, `SHA256SUMS`, and `size.txt`: build provenance and sizes.

The entry point builds one hardware target and one keymap. VIA and custom behavior are included together. `make clean` removes generated products. The scripts never flash automatically.

`python3 scripts/package.py` creates `dist/k1max-ansi-rgb-source.tar.gz` for sharing or publishing. It includes source, tests, CI, documentation, and dependency locks; generated dependencies and local settings are excluded.

## Changes and controls

All four original Mac/Windows layers, RGB effects, Fn hints, seven-color cycling, Caps indication, battery animation, diagnostics, wireless pairing, NKRO, media/system/mouse reports, and factory controls are retained. VIA remapping is enabled in the default image. Fn hints follow live VIA edits and the current OS/transport.

On Windows: Fn+C cycles colors; Fn+Page Up/Down changes effect; Fn+F5/F6 changes brightness; Fn+the top-right lighting key toggles RGB; Fn+B shows battery on battery power; Fn+N toggles NKRO; Fn+L starts logging, then stops and types the log after the keys are released. A new keypress or transport change cancels log output. Mac retains the original Fn lighting controls. See [all controls and parity](docs/features.md).

Power policy lives in [policy.h](firmware/k1max_ansi_rgb/app/policy.h): connected wireless RGB idle is 60 seconds, disconnected is 20 seconds, transient Fn/Caps illumination has a 30-second idle limit, and battery-powered effects update at about 30 FPS. USB-powered effects retain the original 16 ms frame interval. Radio timing, matrix scan timing, maximum brightness, and LED current tuning retain their original settings except for the requested 24-hour connected-idle extension. No artificial keepalive key reports are sent.

[Architecture](docs/architecture.md) explains where to make future changes. [Flashing and recovery](docs/flashing.md) covers installing a build; [K1 Max Manager](docs/windows-updater.md) is the simplest route. GPL-2.0-or-later; see [LICENSE](LICENSE) and [third-party provenance](docs/provenance.md).
