# Flashing, VIA, and recovery

The produced image is for **K1 Max ANSI RGB only** (USB VID `3434`, PID `0A10`). It is not for K1/K1 Pro, K1 Max ISO/JIS, or a white-backlight model. The build scripts do not flash any device.

On Windows, `dist/K1MaxUpdater.exe` shows the installed and bundled versions before flashing and keeps keyboard settings by default. See [the Windows updater](windows-updater.md). The [Phase 4 recovery test](recovery-loader.md#first-physical-test) only needs the keyboard update if radio 0.3.0 is installed.

Alternatively, use `dist/k1max_ansi_rgb.bin` with QMK Toolbox following [Keychron's K1 Max flashing procedure](https://www.keychron.uk/pages/how-to-factory-reset-and-flash-firmware-for-your-k1-max-keyboard). Its recovery procedure uses the physical reset button beneath the spacebar while connecting USB. The combined STM32 image starts at `0x08000000` for Linux DFU and includes the loader and primary application. Always use the combined image at that address. The files under `build/boot/` are for development only.

Export any existing VIA map/macros before the first migration. The default reference build did not enable VIA, whereas this build does; initialization can populate/reset dynamic-map storage. After flashing, import `via/k1max_ansi_rgb.json` into VIA's Design tab and connect over USB. A USB cable is required for VIA even when the transport switch selects wireless. If you deliberately factory-reset with Fn+J+Z, expect stored settings and mappings to reset.

Full-image STM32 `.bin` flashing also overwrites the reserved settings sector at `0x08004000`–`0x08007FFF`, including on later upgrades. Preserve settings by backing up that sector before flashing and restoring it for a compatible firmware layout, or export/reapply settings and VIA maps afterward. Device-specific backups belong outside the distributable source and firmware artifacts.

Keep a known working ANSI RGB firmware image for recovery. Keychron's [official download page](https://www.keychron.com/pages/firmware-and-json-files-of-the-keychron-qmk-k-pro-and-k-max-series-keyboards) provides factory images. Re-enter physical DFU and flash that image if the application cannot run normally. The project also generates a separate [LKBT51 radio timeout extension](radio-timeout.md). It requires the radio updater, not STM32 DFU/QMK Toolbox. Installing only the keyboard image does not enable 24-hour retention on the stock radio.

Before everyday use, complete the physical checks in [validation.md](validation.md), especially first-key wake, all three Bluetooth slots, USB/2.4 GHz switching, and the 24-hour idle test with the patched radio.

For Windows radio version diagnostics and a verbose, version-locked updater, see [the radio update guide](radio-updater.md). Custom 0.2.5 corrects the 0.2.4 package that could transfer successfully without activating. The current keyboard and portable updater add maintenance mode for flashing from a radio with custom sleep enabled. This path has installed and verified 0.2.6 and the [0.2.7 recovery image](idle-recovery.md). Current radio 0.3.0 retains the [Caps/READY correction](caps-lock-recovery.md) and supports [Bluetooth RGB and staging](windows-updater.md#wireless-staging-test) with keyboard 0.0.3 and 0.0.4 (Slot A). Use the repository updater for that operation, since the vendor GUI does not enter maintenance mode.
