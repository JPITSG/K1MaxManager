# Feature parity and intentional changes

Baseline: the supplied Keychron QMK `wls_2025q1` checkout at `dc3202d`, including its four local commits. The complete four-layer keymap is copied without changing any key assignment. [reference.json](reference.json) records its normalized keymap hash, binary hash, compiler, and sizes.

| Feature | Port location / treatment |
|---|---|
| 87 ANSI keys, 6×17 ROW2COL matrix, 10 µs I/O delay | `keyboard.json`, `config.h`; original pins, layout, debounce behavior |
| Mac/Windows hardware switch and four layers | Board lifecycle and `keymaps/default/keymap.c` |
| USB, three Bluetooth hosts, 2.4 GHz receiver | Retained LKBT51/USB transport; pairing moved to `app/pairing.c` |
| Tap host to reconnect; hold 2 seconds to pair | Fixed host selection, release handling, timer wrap, and transport-change cancellation |
| Connected radio retention | Configurable in [Timeouts](windows-updater.md#idle-timeouts). The default is 86,400 seconds with the patched radio, 43,200 on stock 0.2.2 |
| NKRO/6KRO, adaptive wireless protocol, PIN entry | Retained QMK/Keychron report paths |
| Consumer/system/media, mouse keys, macOS helpers | Retained common handlers and HID drivers |
| Buffered wireless reports/macros | Original 256-entry capacity and retry policy retained; O(1) reset, pending-report sleep guard |
| RGB | All 21 configured effects plus solid color, original LED mapping/current and maximum brightness |
| RGB brightness and seven-color cycle | White/red/green/blue/yellow/orange/purple; explicit RGB-off state |
| Fn hints | Correct current layer, transport, host, NKRO/logging/RGB status; live VIA changes; no permanent RGB-setting changes |
| Caps indication | Original dedicated pin and green/blue Caps key overlay; with RGB off only the Caps key lights; saved RGB is preserved; idle allows sleep |
| Battery display | Ten-key gradient, growth, fade down/up, normal/critical hold, percentage bounds and nonblocking timing |
| Low battery and charging | Original voltage thresholds, sampling, warning LEDs, host battery reports, critical shutdown |
| Boot, pairing, reconnect, disconnect, reset indications | Retained indicator behavior; duplicate user rendering removed |
| Diagnostics | Fn+L retained; 128 compact events with repeat compression, explicit overflow, incremental output |
| VIA/raw HID | VIA enabled together with custom features; original VID/PID and four dynamic layers |
| Factory reset/test, bootmagic, STM32 DFU, radio update bridge | Retained; malformed radio/DFU packet lengths now rejected |
| Flash wear leveling | Original 2 KiB logical/4 KiB backing geometry and STM32 layout |

Custom user keycodes are `0x7E40` (logging) and `0x7E41` (color cycle), starting at QMK's `SAFE_RANGE`. In VIA these can be assigned through **Any**; the supplied custom-keycode list retains Keychron's existing keyboard keycode numbering. The default Windows map already includes both. Mac's original map has no logging/color-cycle binding, but VIA can assign them.

With RGB disabled, brightness keys (Windows Fn+F5/F6, Mac F5/F6) leave it off and preserve its saved settings. One Fn+light-bulb press turns it on. Brightness can still be lowered to zero and raised again while RGB is enabled; zero brightness is distinct from explicitly switching RGB off.

With RGB disabled, Fn hints leave the inactive brightness, `UG_NEXT`/`UG_PREV`, hue, and saturation controls dark. Speed controls remain orange because they can still change the saved speed; the application-handled effect controls remain orange because they turn lighting on.

## Power/behavior changes

Since keyboard 0.1.1, wireless RGB waits for a physical keypress after startup, a switch to wireless, Bluetooth enable or an idle timeout. A held key's release cannot start the backlight. Once lit, each press and release restarts the connected idle timer. It defaults to 60 seconds. From 0.1.2, [Timeouts](windows-updater.md#idle-timeouts) can change it independently of the radio. Repeating **RGB on**, checking the schedule or reconnecting without typing leaves a dark backlight dark. **RGB off** disables the base effect and clears it on the next render, even while typing. The physical lighting toggle still works immediately.

The ordinary disconnected timeout is 20 seconds. Connection loss and suspend select a short 1-second timeout. All three timeouts count from the last input. USB RGB has no ordinary idle timeout. Host suspend still turns it off. Fn/Caps overlays when RGB is off expire after 30 seconds of input inactivity. A held key still prevents MCU STOP.

On battery power, the RGB frame interval is 33 ms instead of 16 ms. Static frames are not retransmitted when their final PWM bytes are unchanged. SPI failures leave data dirty so it can be retried. These changes reduce lighting/CPU/SPI work; they do not establish a measured battery-life percentage.

The reference's optional keepalive code was disabled. By default the port requests 24 hours through the [marked two-second radio extension](radio-timeout.md), retaining 12 hours on unmodified 0.2.2. Shorter MCU STOP/RGB timeouts do not shorten that radio setting. Host policy, interference, battery protection, or radio-module firmware can still disconnect a link; the MCU cannot guarantee host behavior.

## Scope boundary

The supplied source is the parity contract. Some newer factory binaries advertise Launcher-only functions such as mixed/per-key RGB or LKP that are absent from this source. This port does not claim to implement those closed-binary additions. Keychron lists those separately on its [official firmware page](https://www.keychron.com/pages/firmware-and-json-files-of-the-keychron-qmk-k-pro-and-k-max-series-keyboards).
