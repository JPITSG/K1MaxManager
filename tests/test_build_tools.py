import importlib.util
import difflib
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import zlib

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("k1_manage", ROOT / "scripts/manage.py")
manage = importlib.util.module_from_spec(spec)
spec.loader.exec_module(manage)


class BuildContractTests(unittest.TestCase):
    def test_compiler_environment_isolates_shell_flags(self):
        inherited = {
            "PATH": "/usr/bin", "MAKE": "gmake", "ARM_TOOLCHAIN": "/selected/toolchain",
            "CFLAGS": "-include /missing-shell-header.h", "CPPFLAGS": "-DWRONG_BOARD",
            "CXXFLAGS": "-fno-exceptions", "ASFLAGS": "--bad-assembler-option", "LDFLAGS": "-Twrong.ld",
            "EXTRACFLAGS": "-DBROKEN", "EXTRALDFLAGS": "-lmissing", "OPT_DEFS": "-DBROKEN",
            "CDEFS": "-DBROKEN", "CXXDEFS": "-DBROKEN", "ADEFS": "-DBROKEN",
            "CPATH": "/wrong/headers", "C_INCLUDE_PATH": "/wrong/c", "LIBRARY_PATH": "/wrong/libs",
            "COMPILER_PATH": "/wrong/bin", "GCC_EXEC_PREFIX": "/wrong/gcc",
            "MAKEFLAGS": "-e", "MFLAGS": "-e", "GNUMAKEFLAGS": "-e", "MAKEOVERRIDES": "OPT=0",
            "QMK_USERSPACE": "/wrong/keymap", "CC": "wrong-gcc", "TOOLCHAIN": "wrong-",
            "SOURCE_DATE_EPOCH": "0", "LC_ALL": "unavailable", "QMK_HOME": "/wrong/qmk",
        }
        def which(name, path):
            if name == "arm-none-eabi-gcc":
                self.assertTrue(path.startswith("/selected/toolchain" + os.pathsep))
                return "/selected/toolchain/arm-none-eabi-gcc"
            return "/usr/bin/" + name
        def version(args, env, capture):
            self.assertEqual(args, ["/selected/toolchain/arm-none-eabi-gcc", "-dumpfullversion", "-dumpversion"])
            for flag in ("CFLAGS", "LDFLAGS", "MAKEFLAGS", "GCC_EXEC_PREFIX", "COMPILER_PATH"):
                self.assertNotIn(flag, env) # Even the compiler probe uses the clean environment.
            return "13.2.1\n"
        with patch.dict(os.environ, inherited, clear=True), patch.object(manage.shutil, "which", side_effect=which), patch.object(manage, "run", side_effect=version):
            env, compiler, version_string = manage.compiler_environment()
            retained = {"PATH", "MAKE", "ARM_TOOLCHAIN", "SOURCE_DATE_EPOCH", "LC_ALL", "QMK_HOME"}
            for variable in inherited.keys() - retained:
                self.assertNotIn(variable, env)
            self.assertEqual(env["MAKE"], "gmake")
            self.assertEqual(env["SOURCE_DATE_EPOCH"], str(manage.LOCK["source_date_epoch"]))
            self.assertEqual(env["QMK_HOME"], str(manage.QMK))
            self.assertEqual(env["LC_ALL"], "C")
            self.assertEqual(version_string, "13.2.1")
            self.assertTrue(compiler.endswith("arm-none-eabi-gcc"))
            self.assertEqual(os.environ["CFLAGS"], inherited["CFLAGS"])

    def test_overlapping_dependency_patch_update(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            qmk = root / ".deps/qmk"
            qmk.mkdir(parents=True)
            def git(*args):
                return subprocess.run(["git", *args], cwd=qmk, check=True, text=True, capture_output=True).stdout.strip()
            git("init", "--quiet")
            source = qmk / "driver.c"
            base = "one\ntwo\nthree\n"
            first = "one\npatched two\nthree\n"
            second = "one\npatched two\npatched three\n"
            updated = "one\npatched two\nupdated three\n"
            source.write_text(base)
            git("add", "driver.c")
            git("-c", "user.name=Test", "-c", "user.email=test@example.invalid", "commit", "--quiet", "-m", "Fixture")
            patches = root / "patches"
            patches.mkdir()
            def write_patch(name, before, after):
                (patches / name).write_text("".join(difflib.unified_diff(before.splitlines(True), after.splitlines(True),
                                                                        fromfile="a/driver.c", tofile="b/driver.c")))
            write_patch("0001.patch", base, first)
            write_patch("0002.patch", first, second)
            (root / "firmware" / manage.TARGET).mkdir(parents=True)
            lock = {"qmk": {"revision": git("rev-parse", "HEAD")}, "submodules": {}}
            with patch.object(manage, "ROOT", root), patch.object(manage, "QMK", qmk), patch.object(manage, "LOCK", lock):
                manage.prepare_overlay()
                self.assertEqual(source.read_text(), second)
                write_patch("0002.patch", first, updated)
                manage.prepare_overlay()
                self.assertEqual(source.read_text(), updated)
                manage.prepare_overlay()  # Reusing the updated patches must be idempotent.
                self.assertEqual(source.read_text(), updated)

    def test_ansi_rgb_hardware_contract(self):
        board = json.loads((ROOT / "firmware/k1max_ansi_rgb/keyboard.json").read_text())
        self.assertEqual(list(board["layouts"]), ["LAYOUT_ansi_87"])
        layout = board["layouts"]["LAYOUT_ansi_87"]["layout"]
        self.assertEqual(len(layout), 87)
        self.assertEqual(len({tuple(key["matrix"]) for key in layout}), 87)
        self.assertEqual(len(board["matrix_pins"]["rows"]), 6)
        self.assertEqual(len(board["matrix_pins"]["cols"]), 17)
        self.assertEqual(board["usb"]["pid"], "0x0A10")
        self.assertEqual(board["usb"]["vid"], "0x3434")
        self.assertEqual(board["processor"], "STM32F401")
        self.assertEqual(sum(board["rgb_matrix"]["animations"].values()), 21)

    def test_binary_vectors_and_checksum(self):
        data = bytearray(40000)
        struct.pack_into("<II", data, 0, 0x20000400, 0x08008001)
        data.extend(bytes.fromhex("ffff11df8304000155464410"))
        data.extend(struct.pack("<I", zlib.crc32(data) ^ 0xFFFFFFFF))
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "firmware.bin"
            path.write_bytes(data)
            manage.validate_binary(path)
            data[100] ^= 1
            path.write_bytes(data)
            with self.assertRaisesRegex(RuntimeError, "checksum"):
                manage.validate_binary(path)
            struct.pack_into("<I", data, 0, 0x08000000)
            path.write_bytes(data)
            with self.assertRaisesRegex(RuntimeError, "stack pointer"):
                manage.validate_binary(path)


if __name__ == "__main__":
    unittest.main()
