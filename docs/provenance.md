# Source and licensing

K1MaxManager is released under the MIT License (`LICENSE`). The keyboard firmware is the exception, because it builds on Keychron's QMK firmware. `firmware/`, `patches/`, `via/` and every file marked `SPDX-License-Identifier: GPL-2.0-or-later` stay under GPL version 2 or later. So does every keyboard image built from them. `LICENSES/GPL-2.0-or-later.txt` contains GPL version 2. Existing Keychron/QMK copyright headers remain on derived hardware/runtime code.

K1 Max Manager and the Lighting Service compile eight firmware headers: `app/ota.h`, `app/radio_install.h`, `app/rsa_verify.h`, `app/solar.h`, `app/stage.h`, `app/stage_hash.h`, `app/stage_release.h` and `boot/layout.h` under `firmware/k1max_ansi_rgb/`. They are original to this project and are also available under the MIT License. The keyboard images built into `K1MaxManager.exe` remain GPL-2.0-or-later. Their source is this repository.

The reference checkout was `Keychron/qmk_firmware`, upstream commit `c8b2b237b4ef09765e48cbb5c1fdb0afd164289f`, plus the local commits `0b20e01`, `235ebd4`, `8d42ff7`, and `dc3202d`. The local changes covered wireless retention, Fn hints/custom Windows controls, battery display, and internal logging. The new application replaces those monolithic implementations while retaining their features.

The GPIO/clock/LED tables, stock key assignments, and `runtime/` implementation derive from that reference. All required derived source is included here; building never needs those private/local commits. The public upstream and exact submodule revisions are recorded in `dependencies.lock.json`, including Keychron ChibiOS/ChibiOS-Contrib and QMK printf/LUFA. Each fetched dependency retains its own license files.

No proprietary radio binary, credentials, local toolchain, build cache, or machine configuration is included in source releases. `dist/manifest.json` identifies the source digest, compiler, dependency revisions, resolved Python packages, artifact hashes, and lack of physical validation. Published binaries should be accompanied by this source package and its dependency lock.

The optional LKBT51 output is derived from a hash-pinned, publicly downloadable Keychron vendor binary. The source package contains the original patch implementation and instruction tests; it does not contain the vendor firmware, and neither license covers it. [Radio provenance and exact changes](radio-timeout.md) include the vendor URL, input/output hashes and reproduction commands.
