# Validation record

[Manager app updates](windows-updater.md#app-updates), 2026-12-17 — **74 test groups passed** with `SANITIZE=1` and Unicorn 2.1.4. The release test verified the signed ticket against the executable, rejected modified and truncated downloads, and covered version ordering, ignored releases and manual reinstall. Rebuilding Manager from a clean source tree with the same firmware inputs, an empty home directory and no signing configuration produced identical bytes. All embedded resources matched their inputs. The keyboard template has blank enrollment and settings areas.

The Wine preview passed 24 cases across light and dark themes at 100%, 150% and 200% scaling. With disposable programs and a separate test key, the portable update helper confirmed a successful restart and restored the original executable byte for byte after a simulated startup failure. Native Windows elevation, restart and Bluetooth hardware remain unverified. No hardware was flashed.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| K1MaxManager.exe | Manager 1.0.0, keyboard 0.1.2, radio 0.3.2, service 0.0.4 | 2,108,928 | `ca7b55e6d568af7f777c6147484c3350bf9bb6f5fb284a4be32cfc770a28bf93` |

[Bluetooth version check at launch](windows-updater.md#installed-versions), 2026-12-17 — **73 test groups passed** with `SANITIZE=1` and Unicorn 2.1.4. Simulated discovery covered the single startup check, manual Rescan, USB and DFU priority, offline devices, older radios and shared access. Against the compiled keyboard receiver, Manager sent only `OTA_INFO`, read slots A and B, retried a lost request and rejected stale replies, invalid generations and a trial boot. No flash or restart operation ran during these checks.

The Wine preview passed 54 checks across both themes at 100%, 150% and 200% scaling. The nine states cover pending, offline, current, older, newer and partially available versions, update order and the distinction between version reads and verified installations. The embedded keyboard, radio and service images match the preceding release byte for byte. Physical Windows Bluetooth discovery and version reads remain unverified. No hardware was flashed.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| K1MaxManager.exe | Keyboard 0.1.2, radio 0.3.2, service 0.0.4 | 2,061,312 | `737a33da603253f3caaf9de53b5b64a62716b5df2338e66da9536b72b658418b` |

[Idle timeouts](windows-updater.md#idle-timeouts), 2026-12-16 — **73 test groups passed** with `SANITIZE=1` and Unicorn 2.1.4. The custom radio duration and RGB limits failed against the previous fixed values. The new tests exercise the Manager sender, keyboard receiver, QMK wear leveling, interrupted writes, stale and incomplete reads, lost acknowledgements, storage failures and changes across reconnects. The patched TC32 radio accepted live configuration and decoded 1, 7, 1,440 and 2,184 minutes while retaining the settings reply path. The Cortex-M4 reset and wireless install tests now recognize GCC's private LTO suffix on the startup confirmation function.

The Wine preview checked both themes at 100%, 150% and 200% scaling, including invalid input, save, defaults and reloading the saved values. Manager embeds both keyboard images. Radio 0.3.2 and Lighting Service 0.0.4 are unchanged. No hardware was flashed. Physical persistence after a power cycle, idle disconnect timing, RGB shutoff and battery use remain unverified.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Keyboard USB template | 0.1.2 | 114,088 | `4306835ec19302634fc19bd07ccbe80a4634511a7fe7f13f628826dfdbf89069` |
| Keyboard wireless application | 0.1.2 | 81,304 | `c8fdc7b06b40b00bf29be9a907c6e555cf7faaa41b266ebecb3a444742661dc4` |
| K1MaxManager.exe | Keyboard 0.1.2, radio 0.3.2, service 0.0.4 | 2,053,120 | `4dd8efc8fc2227afc5d3fe55564ee2ed1ce4d49507900826b8df748261ea06dc` |

[Manager graphite interface](windows-updater.md), 2026-12-16 — **72 test groups passed** with `SANITIZE=1` and Unicorn 2.1.4. The two new groups cover the icon path conversion and the licence texts embedded in the executable. Under Wine, the preview checks passed at 100%, 150% and 200% scaling for every simulated state in both themes. They confirm that text fits, no button clips or overlaps another, the painted title bar answers hit tests like a system one, a larger window stretches, a dialog drags and closes from its own header and cannot be resized, and the transfer state and disabled controls survive a theme change.

This release changes only K1 Max Manager. Its keyboard, radio and service images match the previous release byte for byte. No hardware was flashed. On Windows 10 and 11, dragging, snapping and maximizing with the painted title bar, font smoothing and the log colours remain unverified.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| K1MaxManager.exe | Keyboard 0.1.1, radio 0.3.2, service 0.0.4 | 2,044,416 | `033271177c73e5fd976ffee59bb5fed82907a3027a5e1c4803f40499bdd9dcb5` |

[Wireless RGB on keypress](features.md), 2026-12-16 — **70 test groups passed** with `SANITIZE=1` and Unicorn 2.1.4. The original renderer, indicator, transport and Bluetooth command tests failed with the new expectations on 0.1.0. The patched QMK renderer now keeps an idle LED driver asleep when Manager or the schedule enables RGB. Tests cover a held key's release, the next press, repeated On while lit and after timeout, the 60-second boundary, overlays, reconnect after a shorter timeout, and manual and scheduled Off during typing. A new scheduled Off also clears the enable bit at zero brightness.

The Manager build contains both keyboard images. Radio 0.3.2 and Lighting Service 0.0.4 match the previous release byte for byte. No hardware was flashed. Physical lighting, Bluetooth wake timing and battery consumption remain unverified.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Keyboard USB template | 0.1.1 | 113,660 | `c38274511179a7b5c303e7d9e2f596181c38f999c04052a35a6732913288ac83` |
| Keyboard wireless application | 0.1.1 | 80,876 | `18e9268b90c9f86040fa067324a649f8684cb3cd52c51c32bae4b373e347554a` |
| K1MaxManager.exe | Keyboard 0.1.1, radio 0.3.2, service 0.0.4 | 1,741,824 | `5bf2368db6bc8f12ce47ffb6098da24e51af34c465ac93fbe9d1d30b7ef69bc4` |

[Lighting reliability · Phase 5](lighting-service.md#upgrade-and-check-reliability), 2026-12-15 — **70 test groups passed** with `SANITIZE=1` and Unicorn. The previous service skipped an already confirmed target after a simulated keyboard restart. Tests now exercise the compiled keyboard receiver and service through a cold start, a lost acknowledgement, a reconnect, a manual choice and the next switch. Renderer tests checked that an expired RGB timeout stays expired. The storage test rejected partial, expired and disconnected interval requests and detected no additional flash writes.

A separate integration run connected the service logic, emulated TC32 radio handlers and compiled STM32 SPI, lighting and QMK storage code. It passed with deliberate losses across 62 writes, including a lost interval reply. A simulated signed upgrade with dropped requests went from 0.0.9 B through 0.0.5 A to 0.1.0 B in 5,899 writes. Radio 0.3.2 is unchanged.

Wine passed 204 dashboard checks across both themes and two display scales. Separate worker and pipe tests with simulated Windows notifications, clock, Bluetooth and server PID lookup covered duplicate reconnects, suspend, two resume signals and a scheduled switch during an exclusive Manager operation. The installer harness checked update and rollback with simulated service management and directory ownership. **Windows driver notifications, physical reconnects, sleep and battery draw require real-device testing.** No hardware was flashed during these tests.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Keyboard USB template | 0.1.0 | 113,528 | `637938944f1f2f37bcf6d42a4866a807e022fa7c8e94aa5865fdd17fa76cd036` |
| Keyboard wireless application | 0.1.0 | 80,744 | `37e06489a6f136443af784c4e5d1d5953e5afe9d7ee621ff4782872adce5846e` |
| Lighting Service | 0.0.4 | 250,368 | `c9c7b7bf2d5c1d0ef084d1b87a971427191570c8921798b98800487cf22efcd0` |
| K1MaxManager.exe | Keyboard 0.1.0, radio 0.3.2, service 0.0.4 | 1,741,824 | `c30d7728f4c663069166008cc79cf6fcba8aeb9148b5e69c994d46889b516935` |

Phase 4 hardware result, 2026-12-15 — The user reported that automatic RGB worked. Individual timing and power measurements were not reported.

[Lighting Service 0.0.3 · Phase 4](lighting-service.md#automatic-rgb), 2026-12-15 — **70 test groups passed** with `SANITIZE=1` and Unicorn. Coverage includes both hemispheres, the date line, leap day, polar conditions, offsets down to −32768 and up to +32767 seconds, collapsed intervals, exact transition boundaries, missed replies, a mismatched acknowledgement, a keyboard refusal, busy checks, clock changes, invalid settings and clearing. A busy device no longer increases the backoff for a subsequent Bluetooth failure.

An independent local comparison with PyEphem 4.2.1 used the same −50 arcminute solar center threshold with refraction disabled. Across 1,200 sampled events between 64° south and 64° north from 2020 through 2039, the mean absolute difference was 1.3 seconds and the largest was 5 seconds. This compares calculations only. Another 3,000 samples checked the target immediately before and at the calculated transition, including extreme offsets and high latitudes.

Wine passed 196 dashboard checks across both themes and two display scales. Separate checks exercised the editor, service panel and installer with simulated data. The service worker and named pipe ran through two timed transitions with an injected clock, simulated Bluetooth and server PID lookup. The test checked one command per switch, no repeat on inspection, settings changes, an offline keyboard, contention with Manager and cancellation of a pending schedule. The keyboard and radio payloads match the preceding release. **Physical testing of automatic RGB and native Windows timing is pending.**

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Lighting Service | 0.0.3 | 246,784 | `5fa66ac32bb8b3407373df9ce9f893f6155b5684898b3bf5b10f07e7ee9e0cfe` |
| K1MaxManager.exe | Keyboard 0.0.9, radio 0.3.2, service 0.0.3 | 1,735,680 | `a3fb83b9bf50d02098cd17a7690db0fe55f7b39299410640832d2dce078dd67b` |

[Lighting Service 0.0.2 · Phase 3](lighting-service.md#check-synchronization), 2026-12-15 — **69 test groups passed** with `SANITIZE=1` and Unicorn. The service client ran against the compiled keyboard version and solar receivers with simulated storage. Checks included legacy firmware, zero and signed boundary values, stale and incomplete replies, checksum failure, cancellation, save and clear notifications, invalid records, cache reset and rejection of results overtaken by an edit. No settings write was allowed from the service.

Wine passed 188 dashboard checks in both themes at 96 and 192 DPI. The editor and live panel were checked with synthetic data. A separate local run exercised the worker and named pipe with simulated Bluetooth and server PID lookup. Status queries did not trigger Bluetooth traffic. A clear during an outstanding check discarded the older result. Another harness exercised the embedded service, version, replacement and rollback with simulated service management and directory ownership. Native Windows installation of 0.0.2 and physical synchronization remain pending. Keyboard and radio payloads are unchanged.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Lighting Service | 0.0.2 | 236,032 | `901cd4e6f3c16cae1563739243c67d283fac1620cc23397d430814041d4d3e1d` |
| K1MaxManager.exe | Keyboard 0.0.9, radio 0.3.2, service 0.0.2 | 1,708,032 | `1036a07876f0ae68f3f57c31581f6d6e37b3d183e3f3733f4905b0c183f2616c` |

Phase 2 hardware result, 2026-12-15 — The user confirmed the keyboard upgrade succeeded after the discovery change and that settings were saved to the keyboard. Whether Windows needed the retry and whether the record survived a power cycle were not reported separately.

[Manager Bluetooth discovery](windows-updater.md#bluetooth-access-during-discovery), 2026-12-15 — During a 0.0.8 to 0.0.9 keyboard update, Windows returned access denied while discovering the vendor characteristics. The radio identity check had succeeded. No update command had been sent. The Lighting Service had previously verified the keyboard. The cause of the Windows refusal is unknown.

**69 test groups passed** with `SANITIZE=1` and Unicorn. The discovery regression reproduced the failure with a single attempt. It covers one recovery, a second denial, changed device or revision, cancellation, and failures during identity, sharing, permission and encryption checks. A separate Wine run exercised the Windows client with simulated WinRT interfaces in ten cases, including both GATT and HRESULT errors. The preview passed 168 display checks. The embedded keyboard, radio and service payloads match the preceding release byte for byte. Physical Bluetooth recovery and the 0.0.9 installation remain unverified.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| K1MaxManager.exe | Keyboard 0.0.9, radio 0.3.2, service 0.0.1 | 1,691,648 | `b29fb55dfc888be2a31481890b5b0708c53ee0c95359e825094c82e085ccb4ae` |

[Solar settings · Phase 2](solar-settings.md), 2026-12-15 — **68 test groups passed** with `SANITIZE=1` and Unicorn 2.1.4. The new host test connects the Manager sender and keyboard receiver to QMK's wear-leveling code with emulated flash. It checks signed limits, zero values, malformed records, invalid checksums, disconnect, stale requests, an expired transaction, failed writes, lost acknowledgements and verified clearing. It replays intermediate writes, exercises 300 changes across log consolidation and checks every logical byte outside the eight-byte record after restart. A separate SPI test checks correct routing and rejects malformed or cached frames.

An additional local run connected the sender to the TC32 Bluetooth and SPI handlers, compiled STM32 driver, receiver and QMK storage. With deliberate losses it saved, read back after a simulated restart, repeated a save and cleared the record. A simulated 0.0.8 B → 0.0.5 A → 0.0.9 B migration passed. Wine checked 168 dashboard combinations and exercised the Solar settings dialog, including invalid input, decimal comma, save, read, cancellation and confirmed clear. The embedded Lighting Service is identical to 0.0.1. The C# reference self-test passed. Manager was deployed and verified without launching it, updating the service or flashing any hardware. Physical storage and readback after a power cycle remain pending.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Keyboard USB template | 0.0.9 | 113,236 | `7afa4576bbd045ef2ceec3f88956572a0c172c4f2faa0db50a4576272bb86779` |
| Keyboard wireless application | 0.0.9 | 80,452 | `ce39be6da80b7e3398623d7013c9168deafa8335e9ce2fbeab1fc2563b5728d5` |
| Radio | 0.3.2 | 99,652 | `27e7afd0542a6315f5ec00f628adb4a0573e9441a840677248de6a1e64865f48` |
| Lighting Service | 0.0.1 | 233,472 | `0cc2ebd45465c14c444cb7464231cca5f8841c24b6dbdd0cba7c79b1c52f9d54` |
| K1MaxManager.exe | Keyboard 0.0.9, radio 0.3.2, service 0.0.1 | 1,681,920 | `cfab0f893732c5a0dd1e4973dd90cecb177cf2720cfce04a3d2fcb120bc49721` |

Lighting Service Phase 1 hardware result, 2026-12-15 — The user reported successful Phase 1 testing and confirmed the service was installed. This report predates the solar storage change.

[K1 Max Manager and Lighting Service 0.0.1](lighting-service.md), 2026-12-15 — **67 test groups passed**, including a sanitizer run of the service query against the compiled keyboard receiver. Confirmed both slots, rejection of stale replies and unsupported identities, bounded retries, no flash writes and no ongoing polling after success. No firmware changed.

The local preview passed 168 checks across 42 states, two themes and two DPI settings. A separate Wine harness exercised the actual embedded resource, file operations, version reading, update rollback and removal against simulated Windows service management and directory ownership. Wine did not honor administrator ownership, and the production installer refused the test directory. A local pipe and worker test exercised status, immediate and delayed checks and stop with simulated Bluetooth and the server PID lookup that Wine lacks. Native service registration, UAC, actual Session 0 access and independent Bluetooth verification are **pending**. Only Manager was deployed. The remote SHA-256 matched and the service remained uninstalled.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Lighting Service | 0.0.1 | 233,472 | `0cc2ebd45465c14c444cb7464231cca5f8841c24b6dbdd0cba7c79b1c52f9d54` |
| K1MaxManager.exe | Keyboard 0.0.8, radio 0.3.2, service 0.0.1 | 1,661,440 | `17f8f251de53a777e02d7819568e012d9ec1e7463f715a8cb8124ec22a15c02b` |

Bluetooth update startup and Activity log, 2026-12-15 — **64 test groups passed** with `SANITIZE=1` and Unicorn 2.1.4. The 0.3.1 radio reproduced idle manual latency 30 immediately after an encrypted update request in the instruction interpreter. The 0.3.2 build selected zero, refreshed the short interval across clock wrap and returned to 30. Tests covered a busy SPI bus, malformed packets, disabled negotiation, encryption, RGB isolation and both update paths losing initial requests and encountering stale power samples. The indexed radio test executed the 0.3.1 receiver against the 0.3.2 image.

A device-free migration used the previous 0.0.7 B image and 0.0.5 fallback template with a disposable signing key. It went through A to 0.0.8 B with dropped requests. The combined transfer test used 4,797 Bluetooth writes, 6,229 acknowledged SPI blocks, one activation and final CRC zero with modeled flash. The C# reference self-test passed. Wine checked 37 states in both themes at 96 and 192 DPI. The isolated clipboard test read back all 1,100 extra Unicode lines despite display trimming and a three-character selection. The Windows throughput request, startup timings and idle response still need physical testing. No device was flashed.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Keyboard USB template | 0.0.8 | 112,292 | `3f32989e8c2a40c6eddf08373d5917753f67ca81437c76f1e4405c7557ea2fef` |
| Keyboard wireless application | 0.0.8 | 79,508 | `35437f5c404c4cb3999b2333db9c52dab9db91e15f58d313498caeb536a1740d` |
| Radio | 0.3.2 | 99,652 | `27e7afd0542a6315f5ec00f628adb4a0573e9441a840677248de6a1e64865f48` |
| Compressed radio package | 0.3.2 | 69,015 | `fa1900a3e73028b7dda5868972ba24a0ea53cb053b3b516a99e6fc3df8186e65` |
| K1MaxUpdater.exe | 0.0.8 + 0.3.2 | 1,382,912 | `360a7266f08a364b711b464b1445959a5e8bf7075270b28f1cfd0b920693f89e` |

Phase 6 hardware result, 2026-12-15 — The user confirmed both upgrades completed successfully on 0.0.7 and 0.3.1. Both wireless buttons appeared to wait at 0% until repeated keypresses. The exact blocking operation was not recorded. The [updated startup sequence](windows-updater.md#starting-from-idle) addresses this observation and adds per-step timing.

[Phase 6 wireless radio installation](wireless-radio.md), 2026-12-15 — **62 test groups passed** with `SANITIZE=1` and Unicorn 2.1.4. The 0.3.1 radio differs from 0.3.0 at three version digits and four CRC bytes. The TC32 interpreter exercised the indexed 0.3.0 receive and verification instructions with the 0.3.1 payload. All 6,225 block acknowledgements and retries at blocks 1, 256 and 257 matched, followed by a successful 0x65 result. Flash peripherals were modeled. The separate sender and installer tests checked signatures, low power, malformed records, pause and resume, forbidden activation after a dry run, previous-block duplicates, wrong CRC, lost replies, verification refusal, activation and failed reconnection.

A local migration simulation used the previous 0.0.6 B image and 0.0.5 A template with a disposable signing key. The sender returned to A and replaced B with 0.0.7 despite dropped writes. A second run joined the Windows transfer core, emulated TC32 Bluetooth and SPI handlers, compiled STM32 driver, installer and modeled radio flash. It completed 4,794 Bluetooth writes with deliberate losses, one activation, two SPI version queries and final CRC zero. A late radio reset initially failed to reconnect after the keyboard's startup interval. The regression now checks one return to the remembered host through the board callbacks. The C# self-test and 140 Wine preview checks passed across 35 simulated states, two themes and two DPI settings.

**No physical device was flashed.** Native Windows behavior during the outage, flash timing, battery use, physical activation, reconnection and recovery from actual radio failure remain unverified. The STM32 fallback protects keyboard firmware only.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Keyboard USB setup and recovery template | 0.0.7 | 112,216 | `34f4b80462a46f4b09dbe7d07b1735bfe736929804943dfb52f8bfe673f91cac` |
| Keyboard wireless application | 0.0.7 | 79,432 | `5b68e9c4e4793c3c2ba1036fd6dcf1f14bebcd9bb41c82874dc36c93f585a107` |
| Radio | 0.3.1 | 99,588 | `af241cc6cec188fc3cd4654143c0215a7221191c2086a940b8e13ba6d6e62e5d` |
| Compressed radio package | 0.3.1 | 68,974 | `47c9f41943c458c3324b808c68354bd9f6716a0a38f6b3f22dd84bb1c5668473` |
| K1MaxUpdater.exe | 0.0.7 + 0.3.1 | 1,366,528 | `f710f6ce041d015b6f9b5583a0eaeebc2ba078a5c84f9299246e2664628e5fd8` |

Phase 5 hardware result, 2026-12-15 — The user confirmed the keyboard upgraded to 0.0.6 over Bluetooth. This establishes physical wireless keyboard installation. The radio upgrade is a separate test.

[Phase 5 wireless keyboard release](wireless-keyboard.md), 2026-12-15 — **60 test groups passed** with `SANITIZE=1` and Unicorn 2.1.4. The setup build matches the earlier 0.0.5 binary byte for byte. The end-to-end test provisioned that template with an ephemeral public key, replaced the Phase 3 radio copy with the actual 0.0.6 B link, checked signatures and readback, exercised trial confirmation in ARM emulation and checked the running hash over the modeled transport. The test rejected a matching version with a bad digest. Tests of a subsequent B-to-A update used simulated higher generation metadata.

A local combined run joined the portable Windows sender to the TC32 ATT and SPI handlers, the compiled STM32 driver and receiver, the production boot selector and simulated flash. With every 151st write dropped, it took 5,238 frames to transfer and verify the 76,020-byte alternate application and confirm B. Wine passed 31 simulated states in each theme at 96 and 192 DPI, including USB setup, transfer, restart, verification and rollback. The C# reference self-test passed. The host used a temporary OpenSSL signing provider. **No hardware was flashed.** Native Windows CNG key creation and signing, real sector erase timing, physical watchdog and reset behavior, Bluetooth reconnection and the running digest check still need physical testing.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Keyboard USB setup template | 0.0.5 | 108,692 | `3ed733ceaab71d819355cc0c11f13240df1509888684ae815c8fc1352b20b1c4` |
| Keyboard USB recovery | 0.0.6 | 108,804 | `5234558b361f2da273dee8ffee42c8f5279b8befca5f7aa4c6920431ae1ccc63` |
| Keyboard wireless application | 0.0.6 | 76,020 | `b455c0e347c7d0858c2048a3ca548cd4d0f7cbfac4e9d1b3e8fce0df302b9441` |
| Radio | 0.3.0 | 99,588 | `194799e4447365167cc343d662296b7f74a558d69f13ce4aa9bad30cf66048fc` |
| K1MaxUpdater.exe | 0.0.6 + 0.3.0 | 1,276,416 | `95bf8175d89ff4418816423f6a778f9811d39c3efe3aafddbf8c8aff8b2f16df` |

Phase 5 USB setup build, 2026-12-15 — **60 test groups passed** with `SANITIZE=1` and Unicorn 2.1.4. Simulated enrollment compared the public key data against independent OpenSSL and Python calculations. The sender and receiver ran together against flash containing the Phase 3 copy. Tests covered pauses, stale replies, low power, interrupted writes, signature and page corruption, a lost commit reply, fallback, a second update from B and an unconfirmed restart. The ARM loader ran with the resulting signed slot. The temporary provider supplied signatures for simulated later generations. Native Windows key storage and physical operation remain untested.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Keyboard USB template | 0.0.5 | 108,692 | `3ed733ceaab71d819355cc0c11f13240df1509888684ae815c8fc1352b20b1c4` |
| Keyboard alternate link | 0.0.5 | 75,908 | `39007bb70eb03b1027a25f17520cb94bcff96968ed3d9828721f37fa79f279ab` |
| Radio | 0.3.0 | 99,588 | `194799e4447365167cc343d662296b7f74a558d69f13ce4aa9bad30cf66048fc` |
| K1MaxUpdater.exe (intermediate) | 0.0.5 + 0.3.0 | 1,158,144 | `84f8904a3ed962582b462f9ac20f3b350e8ace4d6e138be036cef42b478f916d` |

Phase 4 hardware result, 2026-12-15 — The user reported “all works” after the 0.0.4 Slot A test with radio 0.3.0. Physical trial rollback, interrupted programming and Slot B startup were outside that test.

[Phase 4 recovery loader](recovery-loader.md), 2026-12-15 — **59 test groups passed** with `SANITIZE=1` and Unicorn 2.1.4. The 2,360-byte loader and primary application were rebuilt with Arm GNU 13.2.Rel1. The combined image reproduced byte for byte. Simulated USB tests interrupted each programming chunk, checked application readback before loader replacement, exercised a matching loader and checked preservation of settings and sector 5.

The compiled Cortex-M4 reset code selected A with the complete Phase 3 radio object in sector 5. It also exercised a B trial, reset before confirmation, return to A, the actual B confirmation routine, confirmed startup, damaged images and system-memory handoff. The selector rejected incomplete commit words and torn markers. A separate local build with a disposable owner key accepted a signed higher-generation header and rejected a corrupt signature and signed downgrade. The distributed build has no owner key enrolled.

The C# reference self-test passed. Wine checked 26 simulated states in both themes at 96 and 192 DPI. **Physical Phase 4 testing is pending.** No device was flashed by the build or tests. Real USB provisioning, normal and recovery boot, watchdog timing and power interruption have only simulated coverage. The hardware test starts with [Slot A](recovery-loader.md#first-physical-test).

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Keyboard | 0.0.4 | 106,312 | `d5c837030065c593d014e0f27905d62a898b13d096ba94e1bdc1083fb65e111f` |
| Radio | 0.3.0 | 99,588 | `194799e4447365167cc343d662296b7f74a558d69f13ce4aa9bad30cf66048fc` |
| K1MaxUpdater.exe | 0.0.4 + 0.3.0 | 1,058,816 | `41d5438911e95c10a0618f37a7ae8934db3cc27884a43197b1d905ccbc082e0d` |

Phase 3 hardware result, 2026-12-15 — The user reported **“Staged image verified. No firmware installed”** for the Phase 3 build. This confirms end-to-end staging and verification. Pause and resume on hardware were not separately reported.

[Phase 3 wireless staging](wireless-staging.md), 2026-12-15 — **54 test groups passed** with `SANITIZE=1`. The stage-only test uses the exact signed 99,588-byte radio payload. Simulated flash tests cover an inaccessible slot, battery refusal, tampered tickets, foreign data, corrupt pages, failed readback, duplicate packets, interruption, reset, resume and final verification. A delayed acknowledgement covering an earlier burst initially halted a valid transfer. The regression now passes with a cumulative sent-block bound. The application linker ends at `0x08020000`. The build independently verified the public test signature and page hashes. No signing secret was retained.

A local combined run connected the portable sender, TC32 ATT and SPI handlers and compiled STM32 driver to simulated flash. Deliberate packet loss, a pause near 22 KB, and a session restart recovered at **21,504 verified bytes**. The completed slot matched the entire payload, and a third session reverified it. The C# reference self-test and Wine preview checks passed (26 states in both themes at 96 and 192 DPI). The Windows release showed the confirmation dialog and defaulted to Cancel under Wine. No physical device was flashed. Native Windows BLE pacing, the keyboard's actual flash capacity, programming and readback, and normal operation after the test require physical verification.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Keyboard | 0.0.3 | 105,020 | `72f5f672d2a01cbdbecb1448ed965aae2222b8f7246ad5550d9bec36ed0d8eb9` |
| Radio | 0.3.0 | 99,588 | `194799e4447365167cc343d662296b7f74a558d69f13ce4aa9bad30cf66048fc` |
| K1MaxUpdater.exe | 0.0.3 + 0.3.0 | 1,055,232 | `86a0dc4b75fa366b41862ee2d48b48ff2f49d4a911733f027281a837fee1196e` |

Phase 2 hardware result, 2026-12-15 — The user confirmed Bluetooth RGB on/off worked as expected with keyboard 0.0.2 and radio 0.2.9. This report covers the Phase 2 feature on their keyboard. It does not cover wireless staging.

[Phase 2 Bluetooth RGB](bluetooth-link.md#phase-2-on-a-keyboard), 2026-12-15 — The new pair adds encrypted on/off commands and a matching keyboard acknowledgement. **51 test groups** passed with `SANITIZE=1`. The radio interpreter exercised actual ATT dispatch, link checks, SPI publication, checksum handling, command dispatch and matching replies. Host tests exercised the STM32 driver, the complete patched QMK renderer and the updater's retry and acknowledgement checks. A local integration run connected the portable client to the radio interpreter and the compiled keyboard driver with mocked peripherals. All six commands (on, on, off, off, on, off) returned the matching result. The C# reference self-test passed. Wine checked 23 preview states in each theme at 96 and 192 DPI. No device was flashed. The new firmware pair, RF delivery, physical LEDs, idle wake and typing under load await hardware verification.

| Artifact | Version | Bytes | SHA-256 |
|---|---|---:|---|
| Keyboard | 0.0.2 | 98,584 | `8e7776018808799cb76f76248ce8cc7345fc776448340a4f38c6f7f1baa2cfaf` |
| Radio | 0.2.9 | 99,492 | `8f7f380249ea3a7bba07c96c8f0b62c99ca45f1215326e795f202c43e5cc11b9` |
| K1MaxUpdater.exe | 0.0.2 + 0.2.9 | 1,042,432 | `393099d1dee20b9cb4266b711e46ff602817da423fd0a68a5342a3bfa148dfcb` |

[Phase 1 hardware results](bluetooth-link.md#phase-1-on-a-keyboard), 2026-12-15 — The user reported **2/2 on Test 1** (BT with the USB data cable attached) and **2/2 on Test 2** (BT with USB disconnected) after the correction in `9ecfef3`. The earlier Windows log identified keyboard 0.0.1 and radio 0.2.8. Both results indicate successful Bluetooth writes, uncached readbacks and restoration on this K1 Max. The user subsequently confirmed the USB bridge check also passed. These checks cover the Windows-to-radio link. An STM32-generated reply over Bluetooth and wireless firmware installation are outside this test.

[Bluetooth link test startup correction](bluetooth-link.md#initial-value-and-test-writes), 2026-12-15 — On Windows, the user confirmed discovery, PnP, model and revision reads with keyboard 0.0.1 and radio 0.2.8. The previous updater incorrectly inferred concurrent use from a nonzero 20-byte read and stopped before the first write. The log did not contain the value. The vendor cold-boot routine reproduces a nonzero initial value with modeled flash identification reads. The corrected updater recognizes the nine vendor model words and limits writes on this path to the four-byte RAM prefix. The new regression failed before the fix. All **49 test groups** passed with sanitizers, including the actual radio instructions for short writes and full readback. The C# self-test passed. MinGW-w64 GCC 16.2 produced **1,040,896 bytes**, SHA-256 `9bd75365016779c412854da657c63868fa24286f48cf264ec691c06e965401c3`, with both firmware images unchanged. Wine exercised the unavailable-API path. Native Windows Test 1 and the cable-free test remain pending on this build. No hardware was flashed.

[Phase 1 Bluetooth link test](bluetooth-link.md), 2026-12-15 — MinGW-w64 GCC 16.2 built **1,039,872 bytes** of `K1MaxUpdater.exe`, SHA-256 `395ea62acaa4e20ef9c33725a7efce9ee0e7c8be2c8125aead88169bdde56188`. Embedded keyboard **0.0.1** and radio **0.2.8** matched their original bytes. All **49 test groups** passed with `SANITIZE=1`. The TC32 interpreter exercised ATT reads, writes and SPI query `0x6D` on 0.2.8, with local repeats on pinned vendor 0.2.2 and custom 0.2.7. The production STM32 driver and the Windows portable core passed their separate host simulations. The C# reference passed its device-free self-test. Wine checked 19 UI states in both themes at 96 and 192 DPI. The release correctly reported that the Windows Bluetooth APIs were unavailable under Wine. No device was flashed. Native Windows discovery, permissions, RF transfers and the physical USB cross-check remain unverified.

Compact Windows updater header, 2026-12-15 — Removed the keyboard illustration and its build step. MinGW-w64 GCC 16.2 produced a **1,004,032-byte** [K1MaxUpdater.exe](windows-updater.md), SHA-256 `20e4280223560e7de7bff9fe6df9f630454c91cc6dd9af8faf6d8951b1390f88`. The previous PNG is absent and both embedded images match keyboard **0.0.1** and radio **0.2.8** byte for byte. All **48 test groups** passed with `SANITIZE=1`. Wine preview checks passed in 14 states per theme at 96 and 192 DPI. The release switched from light to dark and back under Wine. No native Windows or hardware tests were run for this change.

Windows updater interface, 2026-12-15 — [K1MaxUpdater.exe](windows-updater.md) now defaults to light mode and remembers the selected theme. MinGW-w64 GCC 16.2 produced **1,231,872 bytes**, SHA-256 `04ac19f6984836915b244a29590d34baf469484ba77e9e93dca1e2a3ce2b36b8`. The embedded keyboard **0.0.1** and radio **0.2.8** images are unchanged. All **48 test groups** passed with `SANITIZE=1`. Under Wine, preview checks covered 14 states with each initial theme on 1366×768, 1024×710 and 2080×1650 displays. They caught a conflicting instruction to unplug during radio updates and a wrapped instruction touching the buttons on a short display. Both passed after correction. The release executable started in light mode, persisted dark mode across a restart and remembered the switch back to light. No hardware was flashed. This revision has not been tested on native Windows or on a keyboard.

Windows updater and versioning, 2026-11-09: the keyboard firmware now has its own version, **0.0.1** (QMK `usb.device_version`, replacing the inherited Keychron 1.0.0); the radio stays **0.2.8**. [`K1MaxUpdater.exe`](windows-updater.md) embeds both images and flashes the keyboard through the STM32 DfuSe bootloader (settings sector kept by default, full read-back) and the radio through the keyboard bridge. All **48 test groups** pass with `SANITIZE=1`, including the updater core against simulated bootloader and radio devices and a MinGW cross-compile of the Windows sources. Pinned Arm GCC 13.2.1 builds the **98,188-byte** keyboard image, SHA-256 `1ec500e980de80cdec5e71e6bbf330207dded500852574f303861f030fc0aaca`; its only source change since the audit build is the version (USB bcdDevice 0x0001 and the firmware-version replies). MinGW-w64 GCC 16.2 builds the reproducible **980,992-byte** updater, SHA-256 `40e1140d96c7e4fa5f9ac5c6d525102aa46f8e89a0f67b7a0f39654004faae1a`. Its interface was rendered under Wine in every state and the release executable starts and validates its embedded images there. It has **not** been run on Windows or against a keyboard; WinUSB access to the bootloader, raw HID enumeration and real transfer timing remain unverified. No device was flashed.

Audit corrections, 2026-11-09: [four confirmed defects](audit-fixes.md#audit-2026-11-09) are fixed in the keyboard image: the power-on Bluetooth connect dropped by the retry throttle, an unbounded wait on a full radio control queue, the radio left selected after a queued disconnect, and an invalid RTC start date. Each has a regression that fails on the previous code, including a new power-on harness through the real mode-switch and transport code. All **45 test groups** pass with `SANITIZE=1`. Pinned Arm GCC 13.2.1 builds the **98,188-byte** keyboard image, SHA-256 `694b3d380f47ea8caea13f93de990b55d9398f86d94bf3dba05853ed3efcfd42`. Artifact hashes and the manifest's source digest were verified. Radio 0.2.8 is unchanged. The Windows updater's HID read now clamps a negative remaining timeout; its source compiles under local .NET 8 and passes the device-free self-test, but the Windows wrapper and a physical transfer were not rerun. No device was flashed; power-on reconnection and the 24-hour recovery below remain pending physical verification.

Reconnect recovery, 2026-10-15: [the keyboard correction](reconnect-recovery.md) releases `WT_RECONNECTING` on sleep and permits a later keypress to retry after the radio timeout plus one second, with a conservative RTC clock allowance. Date-aware RTC timestamps account for MCU STOP and full-day idle; the SPI send callback starts the deadline after delayed wake/READY. Integrated tests reproduce both deadlocks with the original wireless implementation and pass with the correction. They cover startup, normal and missing notifications, combined reset/disconnect, duplicate status, slow READY, fast LSI, full-day STOP and calendar boundaries. All **44 test groups** pass with `SANITIZE=1`, including the previous Caps/report-delivery coverage. Pinned Arm GCC 13.2.1 builds the **98,140-byte** keyboard image, SHA-256 `8831d122548c8a38b5b31ee4542275e234e93fe662d538c6375c57b74c8e760b`. Artifact hashes and the manifest's source digest were verified. Radio 0.2.8 is unchanged. No device was flashed; physical recovery through the 24-hour boundary remains pending.

Caps/report delivery, 2026-09-22: [radio 0.2.8 and the matching keyboard build](caps-lock-recovery.md) correct retained-status READY stalls, stale report acknowledgments and sequence reuse after explicit FIFO rejection. Tests executing vendor LED/read/ACK/dispatch instructions reproduce the underlying behavior. The new integrated wireless/queue/SPI regression fails against the original STM32 driver and passes with the correction, preserving all three quick A taps after Caps on/off, including READY timeouts, cached replies and sequence wrap. All **43 test groups** pass with sanitizers for C harnesses. Pinned Arm GCC 13.2.1 builds the **97,904-byte** keyboard image; the radio is **99,220 bytes**. Exact hashes and scope are in the investigation and generated manifests. Neither image has been flashed for this change; physical input, RF and battery checks remain pending.

STOP clock restoration, 2026-09-11: the wake wrapper now preserves APB1 peripheral clock enables, RTC write access and PVD settings across `stm32_clock_init()`. That startup routine clears APB1ENR and PWR_CR; the radio-only path skips `halInit()` and previously left TIM2 disabled. The wrapper preserves the timer counter, keeps interrupts masked until restoration is complete, and retains the caller's interrupt mask. Full wakes still perform their existing HAL restart. Sleep-clock settings and the one-second activity grace are unchanged.

The expanded background-wake harness models the startup register writes instead of an empty clock-initialization stub. It failed on the original code with TIM2 disabled and passes with the fix. All **37 sanitized host test groups** pass, including wake races, repeated radio-only wakes, timer progress/wrap, PWR settings, and interrupt ordering. The pinned Arm GCC 13.2.1 build succeeds at **97,816 bytes**. This is a keyboard-only correction; no hardware was flashed. On-device verification of TIM2 progress after a radio-only wake and physical input/idle behavior remains pending.

RGB toggle correction, 2026-09-08: brightness keys no longer enable disabled RGB beneath Fn hints, so the next Fn+light-bulb press turns RGB on immediately. Dimming enabled RGB to zero and brightening it again still works. The regression failed before the fix; all 37 sanitized host test groups pass after it. Disabled-brightness hints and saved settings/write counts are covered. An integration test uses the actual QMK RGB setters and solid-color renderer, including Fn release and rendered frames between Fn+F6 and Fn+light-bulb; the first toggle lights the backlight. Built keyboard: **97,740 bytes**, SHA-256 `dfefbd8df18726237a607a7d9d935a128b00f608371dbf1db20af7c79bc72ade`. Radio 0.2.7 is unchanged; this change requires only the keyboard firmware. Physical verification of this RGB sequence is pending.

Idle recovery, 2026-09-08: **radio 0.2.6 is withdrawn following reproducible battery-only idle wake failures.** The 0.2.7 recovery build restores the complete 0.2.5 executable, changing only three version fields and the final CRC. All 37 sanitized test groups pass, including a full-image hash comparison against 0.2.5 and confirmation that no retention entry points ship. Windows updater compilation and device-free checks pass. The keyboard was rebuilt and remains byte-identical at 97,732 bytes, SHA-256 `23f95ef7da6ad090dcab6c12b83bc64d80e119e88d73918060a878391cc93532`; no keyboard reflash is needed for this comparison. Radio transfer, final CRC/activation and two running-version checks passed, including a fresh query after maintenance cleanup. The user confirmed successful battery-only Bluetooth typing after approximately one minute and two minutes idle, resolving the previously repeatable failure. Longer idle and 24-hour continuity remain untested. See [idle recovery](idle-recovery.md) for diagnostic evidence and physical acceptance status.

Earlier keyboard update, 2026-09-08: corrected the [DFU READY transition and update transport](radio-updater.md#keyboard-ready-transition-correction), and added exclusive USB radio maintenance with bounded recovery. All **37** sanitized test groups pass, including capture bounds, queued DFU start, OTA without synthetic READY, isolated maintenance traffic, status acknowledgements, lease renewal/rollover, USB removal, idempotent cleanup and restoration of normal power negotiation. The built keyboard image is **97,732 bytes**, SHA-256 `23f95ef7da6ad090dcab6c12b83bc64d80e119e88d73918060a878391cc93532`. Radio 0.2.6 bytes are unchanged. Windows compilation and device-free CRC/block-ACK checks pass. The keyboard build was physically flashed with a fresh backup of the device's settings sector preserved in a private recovery image. Public artifacts contain no device settings. The physical radio transfer passed all 6,312 block/index/CRC checks without data retries, final verification and activation. Both the post-activation query and a separate query after maintenance cleanup reported **0.2.6**. Normal READY negotiation resumed with maintenance/OTA off and no queued controls. The vendor GUI does not enter this maintenance mode; use the included Windows updater for future radio flashes.

Radio retention update, 2026-09-08: [custom 0.2.6 adds connected-idle deep retention](radio-retention.md). All **37** test groups pass with sanitizers enabled for the C harnesses. New instruction tests cover upper-SRAM loss and restoration, board-register recovery, fresh wake status, cold boot, invalid snapshots, entry races and busy guards, ADC filter preservation, and battery/maintenance clocks. The radio image is **100,980 bytes** and reports 0.2.6 in all three internal version fields. Rebuilding from the public vendor download reproduces the image exactly. At this stage the rebuilt **96,724-byte** keyboard binary was unchanged; the correction above supersedes it. Current identities are in the generated manifests and `dist/SHA256SUMS`. Installation and running-version verification subsequently passed as recorded above; net current savings, READY latency and continuous 24-hour RF behavior remain unmeasured.

Previous radio update, 2026-09-08: [custom 0.2.5 fixes DFU trailer alignment](radio-updater.md). All **32** test groups passed with sanitizers enabled for the C harnesses, including rejection of CRC-valid but incompatible image lengths. A physical K1 Max accepted transfer, CRC/identity verification and activation, then independently reported **0.2.5**. The Windows diagnostic also passed its device-free CRC checks. This correction preserves the executable radio code and 24-hour timeout. RF behavior and battery current remain unmeasured.

Previous keyboard update, 2026-09-08: built [prompt return to STOP after background Bluetooth wakes](background-wake.md) with the pinned Arm compiler. All **30** test groups pass with `SANITIZE=1`, including radio/key/switch wake races, both OS-selector states, pending-work guards, following-loop event service, and battery timing through repeated short sleeps, missing/burst replies, midnight, tick wrap and a full-day sleep. The keyboard binary is **96,724 bytes**, 992 bytes larger than the scanner build, with **18,568 bytes** of actual static RAM (28 more). Current hashes are in the generated manifests and `dist/SHA256SUMS`. That stage used the subsequently superseded 99,200-byte 0.2.4 radio package. See the current radio correction above.

The preceding [timer-assisted matrix scanner](matrix-scanner.md) passed 29 test groups and produced a 95,732-byte keyboard image using 18,540 bytes of static RAM. Its harness compares raw samples against the pinned original QMK scanner for every matrix position, all 5,151 pairs and 2,000 randomized NKRO patterns, and exercises timer/event races, spurious wakes, long interrupts, rollover, register preservation and fallback contexts.

The preceding [Bluetooth STM32 CPU idle change](cpu-idle.md) passed 28 test groups and produced a 95,304-byte keyboard image using 18,268 bytes of static RAM. Its production idle/QMK timer/debounce harness covers wake inputs and sleep-entry races, timer rollover/restore, pending-work guards and GPIO cleanup; the complete renderer harness checks the pending-frame guard.

The preceding radio-suspend change passed 27 test groups, including seven TC32 sleep/protocol groups, the extended C SPI harness, and a wireless-loop check that negotiation does not block events or key reports. Its radio patch extracted from the source package, run in isolated Python from outside the project, reproduced the current radio image byte-for-byte using the public vendor download.

The comparison below records the earlier port baseline, before the radio-suspend, CPU-idle, matrix-scanner and background-wake changes.

Validated locally on 2026-09-07 after R1–R5, the [C1–C12, N1–N3 and E1–E8 re-evaluation](audit-fixes.md), and the [24-hour radio extension](radio-timeout.md), with Arm GNU Toolchain 13.2.Rel1 (GCC 13.2.1), GNU Make, and the pinned Python dependencies. The supplied reference was rebuilt with the same compiler. Both builds use the reference STM32F401 memory layout. E5 retains the queue capacity; E6 pacing awaits hardware measurements. The keyboard now sends the marked 24-hour request; its binary size is unchanged from E1–E4, but its hash has changed. The table records this validation build; subsequent build sizes and checksums are recorded in [the generated manifest](../dist/manifest.json) and [section sizes](../dist/size.txt).

| Measurement | Reference `dc3202d` | New port | Change |
|---|---:|---:|---:|
| Flashable `.bin`, including reserved gap and DFU suffix | 98,684 B | 93,708 B | −4,976 B (5.04%) |
| Loadable flash sections | 66,378 B | 61,404 B | −4,974 B (7.49%) |
| Static RAM (`.data` + `.bss`) | 18,636 B | 17,804 B | −832 B (4.46%) |
| Reserved main/process stacks | 3,072 B | 3,072 B | unchanged |

The new port also enables VIA, which was absent from the reference's default build. The 256-entry wireless report buffer remains intact. The new LED frame cache costs 386 bytes; the net static RAM figure above includes it. GNU `size`'s aggregate BSS includes the linker-reserved heap, so the table compares actual `.data`/`.bss` sections, not that aggregate.

Read the current firmware size and SHA-256 directly from the build manifest, from the project root:

```sh
python3 - <<'PY'
import json
from pathlib import Path
binary = json.loads(Path("dist/manifest.json").read_text())["artifacts"]["k1max_ansi_rgb.bin"]
print(f"{binary['bytes']} bytes\n{binary['sha256']}  k1max_ansi_rgb.bin")
PY
(cd dist && sha256sum -c SHA256SUMS)
```

## Completed checks

- ARM compile/link, vector/stack address validation, flash bounds, DFU suffix and CRC validation. Artifact sizes/hashes and the source digest independently match the generated manifest.
- After E5–E8, the source archive was extracted into a fresh directory, fetched QMK and all four required submodules from public remotes, and created a new venv. Building from outside the extracted project with the CI-installed compiler reproduced the then-current `.bin` and source digest exactly; all fifteen sanitized test groups also passed there. No local reference clone, original dependency checkout, original venv or fixed toolchain path was used. Archive checks confirmed relative paths, normalized ownership and exclusion of generated dependencies/caches.
- Exact normalized keymap comparison with the reference; original 87-key physical layout/pins, LED mapping, and 21 configured RGB animations retained.
- Twenty test groups pass with `SANITIZE=1 python3 scripts/manage.py test`, compiling production application/indicator/dispatcher, wireless/report buffer, radio/factory, transport, battery, STOP-entry code, and the patched LED driver and complete RGB renderer with AddressSanitizer/UndefinedBehaviorSanitizer and warnings treated as errors. Five additional Python groups verify the radio patch, including instruction execution and complete-image integrity. Runtime harnesses suppress existing vendor warnings for unused parameters, partial initializers, and comment spelling; the renderer harness also suppresses its unused timer variable and byte-versus-maximum comparison warnings. Cases cover all three pairing slots and 2.4 GHz state, timer zero/wrap, release/transport cancellation, 43,200 two-second units with the 24-hour extension marker, live Fn hints/VIA edits, stored RGB preservation, brightness bounds, report/retry sleep guards, battery percentage/LED bounds, midnight RTC arithmetic, logging repeat saturation/overflow/incremental export, malformed/truncated/random packets, unchanged-frame suppression, failed SPI retries, and cache invalidation after LED reset.
- New R1–R5 cases cover hints over connect/pairing highlights with RGB enabled/disabled, Caps priority, battery-animation/critical-low/factory-reset precedence, hostless sleep/disconnect and same-host reconnect for Bluetooth slots 1–3 and 2.4 GHz, invalid host IDs, the 1,000 ms boot-initialization boundary and later resets, inactive lighting hints versus working speed/effect controls, and the documented custom keycodes against pinned QMK definitions.
- C1–C6 cases cover queued and in-flight stale presses across link transitions, explicit releases when QMK emits nothing, reconnect rate limits and empty reports, nonblocking wake stages/cancellation/timer wrap, shared-SPI LED retries and initialization, query-response lengths 0–50 and factory payload lengths through 255, raw/debounced keys and GPIO levels at masked WFI, battery dip recovery/confirmed latches, and displayed-frame voltage compensation. A build-tool regression covers updating overlapping dependency patches and reusing them unchanged.
- C7–C12 cases cover low-battery blink intervals across midnight and timer zero, distinct factory version digits, all transport directions and release ordering, serialized extra reports, full-queue recovery and retry exhaustion for all five report types, bounded ACK flushing, radio ACK statuses/type matching, retry sequence preservation across control commands, system-zero release, mouse encoding with/without shared endpoints, and unchanged DFU response framing.
- N1–N3 cases cover PIN digit/Enter press and release delivery during pairing, retries and all PIN exit/cancellation paths, NKRO restoration, radio PIN/battery event parsing, fresh versus missing/identical battery readings, confirmed startup sample counting, and factory HID color overlays with RGB off/zero brightness/timeout, suspend precedence, test exit, and no saved-settings writes.
- E1–E4 cases cover empty-battery base-effect suppression and driver shutdown with overlay wake/exit, complete multi-chunk frames and frame-start selection, immediate suspend at every render stage, explicit setting restarts, no battery RTC polling, tick/transport gating and rollover, prompt wake measurements, and skipped initial LED reinitialization in all three transports with later reinitialization retained.
- E5–E8 validation includes the documented 256/128/64-slot host burst experiment, production RGB setter behavior while disabled/enabled, and build-environment isolation. The exact CI toolchain installation shell block downloaded and checksum-verified Arm's release locally. A full build with that compiler and conflicting inherited build flags produced the same binary as E1–E4.
- Radio patch checks: original public image matches the supplied local binary; both timeout readers use the extended getter; every 16-bit input and both marker bytes are exercised; before/at/after-boundary decisions remain unsigned and 32-bit. Reconstructing the original image by reversing only the documented edits recovers its exact hash. Updated length and CRC validate. The custom 0.2.3 revision also checks the Bluetooth/version-reply pointers and parses the updater identity record to verify that all report 0.2.3; reversing the version edits still recovers the exact vendor 0.2.2 hash. Full radio boot/RF behavior remains untested.
- The 24-hour source package was also extracted into a new directory and set up using only public dependencies and the public radio download. Commands ran from outside the project directory. Both firmware images from that initial radio-patch build (before the custom 0.2.3 version bump) reproduced byte-for-byte and all twenty test groups passed with sanitized C harnesses; no original checkout or venv was reused.
- Shell syntax and Python compilation checks.

The firmware compiler emits one toolchain notice about serial LTO partition compilation. It affects build parallelism, not firmware execution. QMK's metadata generator also warns that its integer parser cannot interpret the existing `RGB_MATRIX_TIMEOUT_INFINITE` macro alias; the C compiler resolves that alias normally. There were no C compilation warnings in the final firmware build.

GitHub CI is included but has not run on GitHub. macOS/WSL instructions describe supported tooling paths; those operating systems were not available for local validation. ELF/map hashes can differ across directories because they contain build-path metadata; the earlier reproducibility check compared the flashable binary.

## Physical acceptance still required

Radio 0.2.5 and 0.2.6 transfer, activation and running-version checks succeeded on a physical keyboard. The 0.2.6 retention experiment subsequently failed idle wake testing and was withdrawn; the 0.2.7 recovery build passed user-observed one- and two-minute battery-only idle/wake tests. Longer idle still needs acceptance. Source parity and host tests do not prove RF behavior, wake timing, current consumption, battery runtime, or factory/DFU interaction with the actual chips.

1. Verify all 87 keys, modifiers, layers, Mac/Windows switch, USB NKRO/6KRO, media, mouse, VIA remaps/macros, and factory reset/recovery.
2. Pair each Bluetooth slot and the 2.4 GHz receiver; exercise switching transports and USB insertion/removal, held-key release, long macros, host reconnect, and PIN entry if supported by the host.
3. Test every RGB effect, toggle/brightness/color cycle, Fn hints in both OS modes, Caps with RGB off, low-battery/charging indications, battery animation, and logging. Confirm settings survive transport changes and reboot.
4. On battery, verify LED shutdown and first-key wake from MCU STOP with RGB on/off, Caps on/off, and queued reports. Check no lost/stuck first key or unwanted host input. Measure wake latency rather than assuming source-level correctness guarantees it.
5. Keep a Bluetooth host awake and in range; install both firmware images and leave the keyboard untouched for nearly 24 hours, verify the connection survives, then verify the radio's idle behavior at/after 86,400 seconds. Verify radio updater/boot acceptance first and retain the original radio image. Repeat after power cycle and reset. The MCU and RGB may sleep much earlier while the radio retains the link.
6. Measure battery current for the reference and port under identical brightness, effect, battery state, host, and RF conditions: active typing, static RGB, RGB off, idle before/after 60 seconds, and STOP. Repeat a full discharge run before claiming a runtime gain. USB input current while charging is not battery discharge current.

The 60-second idle timeout reduces the maximum connected RGB-on idle window by 90% relative to 600 seconds, and static frame tests demonstrate zero redundant PWM transfers. These are policy/workload improvements, **not a measured 90% battery-life improvement**.

The current separately generated radio image is 99,220 bytes (custom 0.2.8). Its original/patched SHA-256 values and exact modifications are in [the radio patch record](radio-timeout.md). Keyboard and radio files are separate artifacts; the STM32 image alone does not provide the 24-hour connected timeout on stock radio firmware.
