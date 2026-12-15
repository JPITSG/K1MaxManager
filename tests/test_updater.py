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
import patch_radio  # noqa: E402

CORE = ROOT / "updater/core"


class UpdaterTests(unittest.TestCase):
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

    def test_windows_sources_compile(self):
        try:
            prefix = build_updater.find_toolchain()
        except RuntimeError:
            self.skipTest("MinGW-w64 cross compiler not installed")
        with tempfile.TemporaryDirectory(prefix="k1max-updater-win-") as folder:
            generated = Path(folder)
            build_updater.write_bundle_header(generated / "bundle.h", b"k" * 100, "0.0.1", b"r" * 100, "0.2.8", "0" * 64)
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
