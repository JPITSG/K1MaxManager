"""Windows updater: portable core against simulated devices, version fields,
and a cross-compile check of the Windows sources when MinGW-w64 is present."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import build_updater  # noqa: E402
import make_icons  # noqa: E402
import patch_radio  # noqa: E402

CORE = ROOT / "updater/core"


class UpdaterTests(unittest.TestCase):
    def test_manager_release(self):
        # Check the published pair. Local rebuilds may use other toolchains.
        with tempfile.TemporaryDirectory(prefix="k1-manager-release-") as directory:
            tmp = Path(directory)
            exe = ROOT / "dist" / build_updater.EXE_NAME
            ticket = ROOT / "updater/manager.ticket"
            if not exe.exists():
                self.skipTest("Source-only archive")
            flags = ["-O1", "-g", "-Wall", "-Wextra", "-Werror"]
            if os.environ.get("SANITIZE") == "1":
                flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
            objects = []
            for name in ("k1_owner", "k1_image"):
                obj = tmp / (name + ".o")
                objects.append(obj)
                subprocess.run([os.environ.get("CC", "cc"), "-std=c11", *flags, "-c",
                                CORE / (name + ".c"), "-o", obj], check=True)
            test = tmp / "test"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", *flags, "-I", CORE,
                            "-I", ROOT / "updater/win", ROOT / "updater/tests/test_manager_release.cpp",
                            *objects, "-o", test], check=True)
            subprocess.run([test, ticket, exe, build_updater.manager_version()], check=True)

    def test_bluetooth_discovery(self):
        with tempfile.TemporaryDirectory(prefix="k1max-discovery-") as folder:
            binary = Path(folder) / "test_discovery"
            flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-O1", "-g"]
            if os.environ.get("SANITIZE") == "1":
                flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
            subprocess.run([os.environ.get("CXX", "c++"), *flags, "-I" + str(ROOT / "updater/win"),
                            str(ROOT / "updater/tests/test_ble_discovery.cpp"), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_core_against_simulated_devices(self):
        with tempfile.TemporaryDirectory(prefix="k1max-updater-") as folder:
            binary = Path(folder) / "test_core"
            flags = ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-O1", "-g"]
            if os.environ.get("SANITIZE") == "1":
                flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
            sources = [ROOT / "updater/tests/test_core.c", *sorted(CORE.glob("*.c"))]
            subprocess.run([os.environ.get("CC", "cc"), *flags, "-I" + str(CORE), *map(str, sources), "-o", str(binary)], check=True)
            # The real build products are checked too when they exist.
            keyboard, radio = ROOT / "dist/k1max_ansi_rgb.bin", ROOT / "dist" / patch_radio.OUTPUT_NAME
            arguments = [str(keyboard) if keyboard.exists() else "", str(radio) if radio.exists() else "",
                         patch_radio.REPORTED_VERSION.decode()]
            subprocess.run([str(binary), *arguments], check=True)

    def test_versions_fit_their_fields(self):
        keyboard = build_updater.keyboard_version()
        radio = build_updater.radio_version()
        self.assertEqual(len(radio), 5)
        major, minor, patch = (int(part) for part in keyboard.split("."))
        self.assertTrue(major <= 99 and minor <= 9 and patch <= 9)
        self.assertIn(radio, patch_radio.OUTPUT_NAME)
        for bad in ("0.0.10", "1.10.0", "100.0.0", "1.0"):
            self.assertIsNone(build_updater.KEYBOARD_VERSION.match(bad))
        self.assertIsNone(build_updater.RADIO_VERSION.match("0.2.10"))

    def test_signed_staging_ticket(self):
        ticket = build_updater.phase3_ticket
        image = ROOT / "dist" / patch_radio.OUTPUT_NAME
        if not image.exists():
            self.skipTest("Build the reviewed radio image first")
        data = image.read_bytes()
        source = ticket.PUBLIC_HEADER.read_text()
        ticket.validate(data, source)
        with self.assertRaisesRegex(ValueError, "manifest"):
            ticket.validate(data[:-1] + bytes([data[-1] ^ 1]), source)
        for field in ("stage_signature", "page_hash"):
            prefix, rest = source.split(field, 1)
            position = rest.index("0x") + 2
            changed = rest[:position] + ("1" if rest[position] == "0" else "0") + rest[position+1:]
            with self.assertRaises(ValueError):
                ticket.validate(data, prefix + field + changed)

    def test_icon_paths(self):
        # A half circle drawn as an arc must pass through its apex.
        curves = [op for op in make_icons.parse_path("M2 12a10 10 0 0 1 20 0") if op[0] == make_icons.CURVE]
        self.assertEqual(len(curves), 2)
        x, y = curves[0][5:]
        self.assertAlmostEqual(x, 12, places=6)
        self.assertAlmostEqual(y, 2, places=6)
        self.assertEqual(curves[-1][5:], (22.0, 12.0))
        # Relative commands, implicit repeats and arc flags without separators.
        self.assertEqual(make_icons.parse_path("m1 2 3 4v5H0z"),
                         [(make_icons.MOVE, 1, 2), (make_icons.LINE, 4, 6), (make_icons.LINE, 4, 11),
                          (make_icons.LINE, 0, 11), (make_icons.CLOSE,)])
        self.assertEqual(make_icons.parse_path("M0 0a1 1 0 012 0"), make_icons.parse_path("M0 0a1 1 0 0 1 2 0"))
        # A tiny stroke of its own is a dot; a tiny step within a shape is not.
        self.assertEqual(make_icons.dots(make_icons.parse_path("M6 8h.01M3 3h.01v4")),
                         [(make_icons.DOT, 6.005, 8.0), (make_icons.MOVE, 3, 3), (make_icons.LINE, 3.01, 3),
                          (make_icons.LINE, 3.01, 7)])
        keyboard = make_icons.icon_operations(make_icons.ICONS / "keyboard.svg")
        self.assertEqual(sum(op[0] == make_icons.DOT for op in keyboard), 7)
        # Every committed icon converts and stays on its 24 unit grid.
        files = sorted(make_icons.ICONS.glob("*.svg"))
        self.assertGreater(len(files), 20)
        for file in files:
            for operation in make_icons.icon_operations(file):
                for value in operation[1:]:
                    self.assertTrue(-1 <= value <= 25, f"{file.name}: {operation}")
        header = make_icons.header()
        for file in files:
            self.assertIn(f"path_{make_icons.identifier(file.stem)}[]", header)

    def test_license_notices_are_embedded(self):
        with tempfile.TemporaryDirectory(prefix="k1max-updater-notices-") as folder:
            generated = Path(folder)
            build_updater.write_notices(generated / "notices.txt")
            text = (generated / "notices.txt").read_text(encoding="utf-8")
            build_updater.write_resources(generated / "updater.rc", generated / "icon.ico", generated / "keyboard.bin",
                                          generated / "radio.bin", "0.0.1", "0.2.8")
            resources = (generated / "updater.rc").read_text()
        self.assertIn("IDR_NOTICES RCDATA", resources)
        for owner in ("Lucide Icons and Contributors", "Cole Bemis", "The Inter Project Authors",
                      "Reserved Font Name Cascadia Code"):
            self.assertIn(owner, text)
        for name in build_updater.FONT_RESOURCES.values():
            self.assertTrue((build_updater.FONTS / name).is_file(), name)

    def test_windows_sources_compile(self):
        try:
            prefix = build_updater.find_toolchain()
        except RuntimeError:
            self.skipTest("MinGW-w64 cross compiler not installed")
        with tempfile.TemporaryDirectory(prefix="k1max-updater-win-") as folder:
            generated = Path(folder)
            build_updater.write_bundle_header(generated / "bundle.h", b"k" * 100, "0.0.1", b"r" * 100, "0.2.8", "0" * 64)
            make_icons.write(generated / "icons.h")
            include = ["-I" + str(generated), "-I" + str(CORE), "-I" + str(ROOT / "updater/win")]
            for name in build_updater.CORE_SOURCES:
                subprocess.run([prefix + "gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsyntax-only", *include,
                                str(CORE / name)], check=True)
            for preview in ([], ["-DK1_PREVIEW"]):
                for name in build_updater.WIN_SOURCES:
                    subprocess.run([prefix + "g++", "-std=c++17", "-DUNICODE", "-D_UNICODE", "-Wall", "-Wextra", "-Werror",
                                    "-fsyntax-only", *preview, *include, str(ROOT / "updater/win" / name)], check=True)


if __name__ == "__main__":
    unittest.main()
