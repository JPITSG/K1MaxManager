# LKBT51 24-hour connected-idle extension

The keyboard MCU and its LKBT51 Bluetooth/2.4 GHz module run separate firmware. By default the keyboard requests **86,400 seconds (24 hours)**. This requires the patched radio image described here; the same keyboard build requests 43,200 seconds on an unmodified 0.2.2 radio. No keepalive keystrokes are generated. MCU STOP and RGB sleep remain independent.

The current image is **0.3.2**, retaining [wireless staging](wireless-staging.md), Bluetooth RGB, the [0.2.8 READY correction](caps-lock-recovery.md) and the ordinary suspend restored by [0.2.7 after idle wake failures with experimental retention](idle-recovery.md). This is an experimental, version-specific binary modification. Instruction-level tests and image checks pass; 0.3.2 awaits installation and physical verification. Earlier versions passed transfer, activation and running-version verification on a physical K1 Max; see [the updater diagnosis](radio-updater.md). Battery savings and 24-hour connected retention are not yet measured. Host Bluetooth policy, link loss and battery protection can still end a connection earlier.

## Reproduce the images

After the normal project setup, from the checkout:

```sh
python3 scripts/patch_radio.py --download
./build.sh --toolchain /path/to/arm-gnu-toolchain
SANITIZE=1 python3 scripts/manage.py test
python3 scripts/package.py
```

The patcher downloads the pinned image directly from Keychron's public CDN. An existing original can be supplied instead:

```sh
python3 scripts/patch_radio.py --input /path/to/keychron_spi_tmode_fw0.2.2_2505221606.bin
```

The script uses only Python's standard library, accepts no other input hash, refuses in-place patching, checks the original header/CRC/instructions, and validates the exact patched output hash. It never communicates with a keyboard. GitHub CI uses the public download; no local clone, toolchain path or original binary is required in the source package.

| Image | Bytes | SHA-256 |
|---|---:|---|
| [Original Keychron 0.2.2](https://cdn.shopify.com/s/files/1/0059/0630/1017/files/keychron_spi_tmode_fw0.2.2_2505221606.bin) | 98,468 | `7207a5cdc7e339d5852aa3f03d70f179b5e0999c7722123e4bbeca898976e025` |
| `dist/keychron_spi_tmode_fw0.3.2_idle24h.bin` | 99,652 | `27e7afd0542a6315f5ec00f628adb4a0573e9441a840677248de6a1e64865f48` |

The generated radio manifest records both identities, source URL, encoding and hardware-validation status. The keyboard manifest records the required radio hash. Packaging includes both images' checksums in `dist/SHA256SUMS`; the source archive includes the patcher and tests, not the vendor binary.

## Configuration encoding

Stock `SET_CONFIG` command `0x41` copies a 22-byte configuration block. Its connected-idle field is a little-endian unsigned 16-bit seconds value at offsets 1–2. Its representable maximum is 65,535 seconds (18 h 12 min 15 s); 86,400 would wrap to 20,864 if directly assigned. The radio's elapsed-second counters are already 32-bit.

The extension retains the block length and every field offset. Reserved bytes at configuration offsets 9 and 10 must equal **`24 48`** to select two-second units. Otherwise the patched radio uses the original seconds interpretation. Both bytes are required. Zero still decodes to zero; pairing/reconnect timeouts and clock frequencies retain their original meaning.

By default the keyboard sends `C0 A8` (43,200) at offsets 1–2 and the marker at offsets 9–10. The patched getter returns 86,400 in a 32-bit register. The marked range is 0–131,070 seconds in two-second increments (36 h 24 min 30 s), covering 24 hours without widening the wire field. From keyboard 0.1.2, [Timeouts](windows-updater.md#idle-timeouts) accepts 1–2,184 whole minutes. The STM32 multiplies minutes by 30 to give 30–65,520 two-second units. A change sends the existing configuration command on the current connection. The radio configuration is shared across wireless modes. Unmarked configurations continue to support their original one-second resolution.

The original 0.2.2 binary copies these reserved bytes but does not consult them in its timeout readers. Consequently, this keyboard build uses 12 hours at the default setting and half the selected time for saved settings until the patched radio is installed. Conversely, an older keyboard sending unmarked seconds keeps its previous timeout on the patched radio. Other radio firmware versions have not been analyzed.

## Reviewed binary changes

The image identifies `TLSR8253F512`, `8258_SPI`, and Telink B85 SDK 3.4.2.4. The `KNLT` header and TC32 startup layout agree with [Telink's startup source](https://github.com/telink-semi/tc_ble_single_sdk/blob/master/tc_ble_single_sdk/boot/B85/cstartup_825x.S). Disassembly used `tc32-elf-objdump` from [this pinned toolchain revision](https://github.com/devbis/tc32/tree/54d078a0f041cbc8fb152f850709d6d71515c3c0); instruction encodings were also checked against the [TC32 processor specification](https://github.com/rgov/Ghidra_TELink_TC32/tree/7cc96def93adc8df38606634f33ecdfffafe8d0f). Neither tool is needed to reproduce the patch.

| File offset | Change |
|---|---|
| `0x18` | Update the little-endian image-length word from 98,468 to 99,652. |
| `0xCC3C`–`0xCC4B` | Replace the original timeout getter with a literal-address jump to the appended helper, preserving its return address. |
| `0xCD8A`–`0xCD95` | Replace the inlined timeout load with a call to that getter, restore the threshold/elapsed registers and retain the original unsigned comparison and following branches. |
| `0x17AF6`–`0x17B07` | Update the existing 2B12 attribute permission, value length, value pointer and write callback. Preserve the UUID. |
| `0x180A0`–`0x180BF` | Append a 32-byte helper/literal block at the old CRC location. No existing code, RAM allocation or unused-space assumption is needed. |
| `0x180C0`–`0x184FB` | Append the 1,084-byte suspend, RGB and staging extension, including literal pools and the [READY correction](caps-lock-recovery.md); see [sleep changes](radio-sleep.md) for the original call sites. |
| `0x184FC`–`0x184FF` | Four `FF` padding bytes so the CRC is a separate four-byte DFU transfer. |
| `0x18500` | Append the new little-endian CRC32: `zlib.crc32(image_without_crc) ^ 0xffffffff`, matching the original image's checksum convention. |

The configuration handler at `0x9B56` stores the 22-byte block at RAM `0x8441D4`. The getter at `0xCC3C` is called from `0x92AC`; its result is retained as 32 bits and compared against the 32-bit counter returned by `0xD254`. The second timeout reader at `0xCD8A` compares against the 32-bit elapsed counter at `0x844618`. Both paths use the same extended getter after patching. Other configuration readers handle vendor/product IDs, pairing and reconnect settings.

The appended TC32 helper is:

```asm
    tloadr  r3, config_address
    tloadrb r2, [r3, #1]
    tloadrb r0, [r3, #2]
    tshftls r0, r0, #8
    tors    r0, r2
    tloadrb r2, [r3, #9]
    tcmp    r2, #0x24
    tjne    done
    tloadrb r2, [r3, #10]
    tcmp    r2, #0x48
    tjne    done
    tshftls r0, r0, #1
done:
    tjex    lr
    tnop
config_address:
    .word   0x008441d4
```

The timeout helper instructions use only caller-clobbered registers and do not use the stack. The inline caller already saves its return address. The timeout clock constants and configuration storage are preserved. The current custom build reports **0.3.2**, based on vendor **0.2.2**, and adds the separately documented sleep/wake changes. It is not a vendor release. The patch replaces the five-byte ASCII version at three fixed offsets without changing field lengths or terminators:

| Offset | Version consumer |
|---|---|
| `0x16BAC` | Bluetooth information table, pointer at `0x17A28` |
| `0x16E34` | Module information and version replies, references at `0x9FD0` and `0xC294` |
| `0x16EF9` | `KCFWID` image identity, tag `0x02` (length 5) |

The checksum covers these edits too. After flashing, power-cycle the keyboard and use the Windows updater's **Rescan** to check that the running radio reports 0.3.2. That distinguishes this build from the original 0.2.2; use the published hash to distinguish it from any other image reporting 0.3.2. Updater readback remains a hardware acceptance check.

## Validation and installation boundary

Tests execute the actual patched TC32 bytes for every 16-bit timeout with and without the marker, reject partial markers, and check unsigned timeout decisions immediately before/at/after the boundary, including 65,535 and 86,400 seconds. Complete-image tests reconstruct the original from exactly the documented changes and recover its pinned SHA-256. C tests verify the actual SPI configuration payload, packed layout and unchanged pairing/reconnect values. These tests do not emulate the full radio, boot ROM, updater or RF link.

Before the custom 0.2.3 version bump, a fresh source-archive extraction fetched its own public dependencies and original radio image, reproduced both output binaries exactly, and passed all twenty test groups. The C harnesses ran with address/undefined-behavior sanitizers.

The two binaries target different chips. `k1max_ansi_rgb.bin` uses the keyboard's STM32/QMK flashing path. The `keychron_spi_tmode_...bin` image uses the separate radio updater described in [Keychron's Bluetooth firmware procedure](https://www.keychron.com/pages/keychron-v-max-q-max-k-max-series-bluetooth-firmware). Do not send the radio image through QMK Toolbox or STM32 DFU. Transfer, CRC acceptance, activation and running-version verification passed for 0.2.5 and 0.2.6. Updates from the custom sleep-enabled radio should use the repository's [maintenance-capable Windows updater](radio-updater.md) and accompanying keyboard firmware. Reconnect after sleep and continuous idle retention through 24 hours remain hardware acceptance work. A stock radio update replaces the patch; the stock 0.2.2 radio then uses half the selected duration (12 hours by default).
