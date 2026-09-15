# Connected Bluetooth idle retention — withdrawn custom 0.2.6

**Withdrawn after reproducible connected-idle wake failures.** The current 0.2.7 image removes every retention startup hook and restores ordinary suspend. This page preserves the experimental design for investigation; do not install 0.2.6. See [idle recovery](idle-recovery.md). The emitter remains available only to explicit research tests and is excluded from the distributed binary.

This implements priority 5 of the [Bluetooth power audit](bluetooth-power-audit.md). With the existing `K1PM/2` READY protocol negotiated, connected Bluetooth idle permits low-32-KiB deep retention. Active typing still uses ordinary suspend with manual latency zero. The idle manual latency remains 30, the retention threshold remains 150 ms, and the early-wake allowance remains 1,300 µs. Advertising, pairing, disconnected sleep and 2.4 GHz retain their existing policies. The 24-hour timeout and both timeout readers are unchanged.

This is a built and instruction-tested experimental image. **0.2.6 has been flashed and its running version independently verified on hardware.** The [maintenance-mode transfer](radio-updater.md) passed every indexed block, final CRC and activation check. These installation checks do not validate the new retention behavior. RGB, keyboard scanning, reports, battery schedules, host parameters and RF transmit power have no intentional behavior changes. Worst-case first-key latency, RF reliability and battery current must still be checked physically.

## Build and install

Use the normal portable build workflow; no Telink compiler or local SDK is required:

```sh
python3 scripts/patch_radio.py --download
./build.sh --toolchain /path/to/arm-gnu-toolchain
SANITIZE=1 python3 scripts/manage.py test
python3 scripts/package.py
```

The radio artifact is `dist/keychron_spi_tmode_fw0.2.6_idle24h.bin`. Its size is **100,980 bytes**; its SHA-256 is `b9c2d0f693eb53ff8ba930690f288fc6992a3c5ca5a6a582966bfc813fe26623`. All three internal version values, including the updater's `KCFWID` identity, are **0.2.6**. The image keeps the required separate four-byte CRC transfer (`length % 16 == 4`).

Historically this image was installed separately from the keyboard image using [the Windows updater](radio-updater.md), and a fresh query confirmed 0.2.6. It is no longer distributed. The initial retention change left the STM32 binary unchanged, but the subsequent updater investigation found a [keyboard READY transition bug](radio-updater.md#keyboard-ready-transition-correction). Install the corrected keyboard build when updating from that earlier image; the current maintenance-capable keyboard is 97,732 bytes, and its exact identity is in the manifest. The portable updater temporarily uses the vendor power policy during transfer and restores normal negotiation afterward. The source archive and manifests include the patch modules and current identities.

## RAM and boot handling

The radio has 48 KiB of SRAM, but this retention mode preserves only the lower 32 KiB. Its existing reset code rebuilds the instruction cache, copies `.data` and clears `.bss`; its application already has a separate retention startup path. Enabling the retention mask alone would therefore lose live application state, including READY negotiation.

| SRAM interval (end exclusive) | Handling |
|---|---|
| `0x840000`–`0x845840` | Vendor RAM code and retained state. Link/security state and 24-hour counters remain in place. |
| `0x845840`–`0x845940` | New snapshot cookie, ADC restore flag and board-register snapshot. |
| `0x845940`–`0x846CBC` | Snapshot of all 4,988 bytes at `0x848900`–`0x849C7C`. |
| `0x847A00`–`0x848000` | Existing settings and SPI buffers, retained in place and excluded from the snapshot allocation. |
| `0x848000`–`0x848900` | Instruction-cache tag/data region, rebuilt by the original startup. |
| `0x848900`–`0x849C7C` | Initialized data, BSS and IRQ-stack allocation; restored before application initialization. Includes phase/READY bytes at `0x849C79`/`0x849C7A`. |
| Above `0x849C7C` through stack top `0x84C000` | Normal stack restarts; obsolete call frames are not resumed. |

The pinned image's boot literals identify the retained-data boundary, cache, data and BSS ranges. The selected snapshot interval lies in zero padding below the existing buffers; the image's absolute SRAM references do not point into it. No vendor object or allocation is relocated. This is a version-specific memory-map finding, not permission to apply the addresses to other images. Exact original SHA-256 and instruction preconditions remain mandatory.

The final sleep gate already masks interrupts and verifies CS, INT, SPI status and pending queues. For a low-32-KiB sleep request it additionally requires negotiated phase 2, connected Bluetooth, the vendor idle flag and Bluetooth application mode, and rechecks the OTA/procedure busy guards. It copies upper SRAM and board configuration, checks traffic again, and commits the cookie last. A command arriving during copying aborts entry. CS stays asserted until READY, so arrivals after the final check remain a level-sensitive wake source. An ordinary return from the CPU sleep routine invalidates the cookie; actual retention restarts through reset.

At `0x10EC`, the wrapper first calls the original `cpu_wakeup_init`. On a physical retention wake with a committed cookie, it restores upper SRAM while keeping the **newly computed wake-status word** at `0x849C68`. Normal boot does not restore old data and clears patch state. A retention wake without a valid snapshot uses the vendor normal-reset path instead of executing with missing state.

The original retention initializer calls basic MCU initialization and restores RF power. Its link-recovery call at `0x168E` now passes through a wrapper that restores the ADC hardware and saved board GPIO/SPI configuration, then calls the original link-layer recovery. Interrupts and READY are enabled only through the subsequent normal path. Register snapshots exclude live SPI data ports, interrupt status, RF/DMA queues and timer counters. PB/PC analog input-enable and drive-strength registers are included because GPIO initialization writes them even on retention wake.

## Battery and maintenance preservation

The ADC configuration does not survive this sleep mode. Calling the entire cold battery initializer would reset its filter and take extra samples. A hook at `0xB9CA` returns immediately after the original hardware setup when invoked by retention recovery. Its normal cold-init caller still executes the filter initialization and initial measurements.

Two other startup operations must be skipped on retention wake: the battery timer reset called at `0x1172`, and the outer maintenance timestamp store at `0x1186`. Keeping those timestamps preserves the original one-second battery schedule and 80 ms maintenance cadence across repeated wakes and timer wrap. Battery samples, filtering, notifications and protection counters are not reset or rescheduled by retention.

## Verification and limits

[radio_retention.py](../scripts/radio_retention.py) emits the added instructions. Tests execute those bytes with modeled vendor/peripheral boundaries and deliberately overwrite non-retained SRAM before wake. They check complete upper-state restoration, fresh wake status, GPIO/SPI restoration, untouched lower state and buffers, cold boot, invalid snapshots, sleep-entry races, ADC filter preservation, and both maintenance clocks. Existing exhaustive timeout tests and complete-image reversal to the vendor hash remain in place. Telink objdump independently recognizes the block-copy instructions. These checks do not emulate the proprietary RF stack or analog peripherals.

The [Telink documentation](https://doc.telink-semi.cn/doc/zh/software/res/sdk/ble/tc_ble_cn/tc_ble_single_connection_cn/) describes retention recovery and the need to restore application peripherals. Its chip-state current figures suggest about **60 µA lower sleep current** than ordinary suspend, equivalent to roughly **1.08 mAh over 18 idle hours before wake overhead**. Copying state, ADC setup and retention startup consume part of that saving; no net saving or keyboard-runtime percentage has been measured.

Hardware acceptance needs battery-supply current and CS/SCK/INT timing during repeated timer- and key-triggered wakes. Compare with 0.2.5, checking the existing 2 ms READY deadline, first presses/releases, held modifiers, media/mouse/NKRO/macros, host LEDs, pairing and transport switches, battery readings, optional RGB and updater recovery. Verify the accepted RF connection parameters and continuous idle through the 24-hour boundary. The 150 ms eligibility threshold supplies ordinary-suspend fallback for short windows; it does not substitute for measuring startup and RF timing.
