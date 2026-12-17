# Source and licensing

K1MaxManager is released under the MIT License (`LICENSE`). The keyboard firmware is the exception, because it builds on Keychron's QMK firmware. `firmware/`, `patches/`, `via/` and every file marked `SPDX-License-Identifier: GPL-2.0-or-later` stay under GPL version 2 or later. So does every keyboard image built from them. `LICENSES/GPL-2.0-or-later.txt` contains GPL version 2. Existing Keychron/QMK copyright headers remain on derived hardware/runtime code.

K1 Max Manager and the Lighting Service compile nine firmware headers between them: `app/ota.h`, `app/radio_install.h`, `app/rsa_verify.h`, `app/solar.h`, `app/stage.h`, `app/stage_hash.h`, `app/stage_release.h`, `app/timeouts.h` and `boot/layout.h` under `firmware/k1max_ansi_rgb/`. They are original to this project and are also available under the MIT License. The keyboard images built into `K1MaxManager.exe` remain GPL-2.0-or-later. Their source is this repository.

The reference checkout was `Keychron/qmk_firmware`, upstream commit `c8b2b237b4ef09765e48cbb5c1fdb0afd164289f`, plus the local commits `0b20e01`, `235ebd4`, `8d42ff7`, and `dc3202d`. The local changes covered wireless retention, Fn hints/custom Windows controls, battery display, and internal logging. The new application replaces those monolithic implementations while retaining their features.

The GPIO/clock/LED tables, stock key assignments, and `runtime/` implementation derive from that reference. All required derived source is included here; building never needs those private/local commits. The public upstream and exact submodule revisions are recorded in `dependencies.lock.json`, including Keychron ChibiOS/ChibiOS-Contrib and QMK printf/LUFA. Each fetched dependency retains its own license files.

K1 Max Manager also carries third-party icons and fonts, which keep their own licences:

- Icons come from [Lucide](https://lucide.dev) 1.93.0 under the ISC License. Some began in Feather, under the MIT License. `updater/assets/icons/` holds the SVG files with both notices, and `scripts/make_icons.py` turns them into the drawing data compiled into the app.
- The interface font is [Inter](https://github.com/rsms/inter) 4.1 and the monospace font is [Cascadia Mono](https://github.com/microsoft/cascadia-code) 2407.24, both under the SIL Open Font License 1.1. `scripts/make_fonts.py` reduces them to the characters Manager shows and renames them `K1 Sans` and `K1 Mono`. The results and their licences are in `updater/assets/fonts/`.

The Manager build embeds these licence texts in `K1MaxManager.exe`, next to the icons and fonts they cover.

The source archive produced by `scripts/package.py` excludes `dist/`, local configuration, dependencies and build output. `dist/manifest.json` identifies the source digest, compiler, dependency revisions, resolved Python packages, artifact hashes, and lack of physical validation. Published binaries should be accompanied by this source package and its dependency lock.

The repository also distributes `dist/K1MaxManager.exe`, which embeds the GPL keyboard firmware and a patched LKBT51 image derived from a hash-pinned, publicly downloadable Keychron binary. The source archive includes the patch implementation and instruction tests and excludes the vendor firmware. Neither project licence covers the vendor firmware. [Radio provenance and exact changes](radio-timeout.md) include the vendor URL, input/output hashes and reproduction commands.
