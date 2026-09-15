# Recovery from Bluetooth idle wake failure

The user reported a repeatable failure with radio 0.2.6: typing works initially in Bluetooth mode on battery, but no keys arrive after approximately one to two minutes idle. Plugging USB in did not restore typing cleanly; another USB reconnect was needed. The timing was estimated, not instrumented. The user also tested USB and 2.4 GHz and did not reproduce the failure there.

The USB bridge subsequently responded to MCU-only status queries while the radio did not signal READY. Two observations, 175 seconds apart, showed the same 50 completed sends, 40 reads and one queued control, with READY timeouts increasing from 16,724 to 88,490. INT remained high; maintenance and OTA were both off. The last transmitted command was the radio status acknowledgement `A4`. This establishes a stalled radio interface with a responsive MCU at the time of those observations, rather than simply lost matrix scanning. It does not identify the exact failing radio instruction or exclude an interaction with STM32 STOP.

## Containment in custom 0.2.7

The 0.2.6 connected-idle deep-retention experiment is withdrawn. The recovery image uses ordinary suspend in both active and idle Bluetooth operation, retaining manual latency zero/30 respectively. It removes all five added retention startup/ADC/clock hooks and the upper-SRAM snapshot machinery from the executable. No keyboard executable change is required for this comparison.

The complete image is byte-identical to the earlier 0.2.5 suspend-only release except for its three internal version fields and trailing CRC. A regression test restores those version fields and checks the known 0.2.5 SHA-256, independently preventing other executable changes from slipping into this recovery. The retention emitter and its modeled tests remain as research material; the release patcher has no option to enable them.

The 24-hour timeout encoding and both readers are unchanged. RGB, scanning, reports, pairings, host parameters, RF power and battery schedules are retained. This gives up the unmeasured deep-retention saving, estimated in the audit at about 60 microamps of radio sleep current before wake overhead. Ordinary suspend and all earlier keyboard power improvements remain enabled.

Artifact: `dist/keychron_spi_tmode_fw0.2.7_idle24h.bin`, **99,204 bytes**, SHA-256 `ada0b3c3ffe9afa9f8d5cb71f84619005cf518e5b116a27be2a159aa0b943ac1`. The firmware reports **0.2.7** in all three version fields. Image alignment, header and CRC checks still enforce the updater fix.

## Validation and remaining work

All 37 host test groups pass, with sanitizers on the C harnesses. The complete radio image, unchanged timeout boundaries, shipping suspend policy and research-only retention exclusion are checked. The portable Windows updater compiles and passes its device-free CRC/index tests. Its new `-Status` command reads the MCU only and can inspect radio stalls without adding SPI traffic.

Physical installation of 0.2.7 passed on 2026-09-08: all 6,201 indexed blocks (99,204 bytes), running CRC zero, final verification and activation acknowledgement succeeded. The updater read 0.2.7 after activation; a fresh process queried 0.2.7 again after maintenance cleanup reset the radio. MCU status showed READY enabled, no queued controls, maintenance off and OTA off. The hung 0.2.6 radio recovered through the existing maintenance reset without a keyboard reflash or pairing/settings erase. The user then repeated battery-only Bluetooth idle/wake tests: typing worked after approximately one minute and again after approximately two minutes, and the user reported that the previously consistent failure was resolved. These are user-observed functional checks, not instrumented timing or an extended soak test. Use the [maintenance-capable updater](radio-updater.md), USB connected and the physical switch on BT. For further acceptance, unplug USB, type, leave the keyboard idle for longer intervals, then check the first key and a short sentence. Longer idle, 24-hour continuity and battery-current measurements remain separate acceptance work.

The successful rollback isolates the regression to enabling the 0.2.6 retention extension in this firmware combination. The exact failing retention instruction or hardware-restoration assumption has not been identified. Investigate that wake path before reintroducing retention. The normal READY protocol also has a previously observed missing-reply race; removing retention does not establish that this separate issue is fixed.

Temporary Windows updater executables and the six logs from this investigation were removed after the evidence was recorded here. Generated local diagnostic/build scratch was also removed; public binaries, manifests, source and the reusable toolchain/dependencies remain.
