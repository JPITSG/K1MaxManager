#!/usr/bin/env python3
"""Build dist/K1MaxManager.exe: K1 Max Manager with the current keyboard
and radio images and the independent Lighting Service embedded. Requires the MinGW-w64 cross compiler, a fresh
./build.sh keyboard image and scripts/patch_radio.py output in dist/."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import make_icons  # noqa: E402
import manage  # noqa: E402
import patch_radio  # noqa: E402
import phase3_ticket  # noqa: E402
import pack_radio  # noqa: E402

UPDATER = ROOT / "updater"
BUILD = ROOT / "build/updater"
SERVICE = UPDATER / "service"
SERVICE_NAME = "K1MaxLighting.exe"
SERVICE_SOURCES = ("main.cpp", "gatt.cpp")
EXE_NAME = "K1MaxManager.exe"
FONTS = UPDATER / "assets/fonts"
FONT_RESOURCES = {"IDR_FONT_REGULAR": "K1Sans-Regular.ttf", "IDR_FONT_MEDIUM": "K1Sans-Medium.ttf",
                  "IDR_FONT_SEMIBOLD": "K1Sans-SemiBold.ttf", "IDR_FONT_MONO": "K1Mono-Regular.ttf"}
# The licences of the bundled fonts and icons travel inside the executable.
NOTICES = (("Lucide icons", UPDATER / "assets/icons/LICENSE"),
           ("Inter, subset and renamed K1 Sans", FONTS / "Inter-OFL.txt"),
           ("Cascadia Mono, subset and renamed K1 Mono", FONTS / "CascadiaCode-OFL.txt"))
KEYBOARD_JSON = ROOT / "firmware/k1max_ansi_rgb/keyboard.json"
CORE_SOURCES = ("k1_image.c", "k1_dfuse.c", "k1_bridge.c", "k1_ble.c", "k1_stage.c", "k1_owner.c", "k1_ota.c", "k1_solar.c", "k1_timeouts.c")
WIN_SOURCES = ("main.cpp", "device.cpp", "bluetooth.cpp", "owner.cpp", "service_control.cpp", "manager_update.cpp")
LIBRARIES = ("setupapi", "hid", "gdiplus", "comctl32", "uxtheme", "shell32", "ole32", "runtimeobject", "bcrypt", "gdi32", "user32", "advapi32", "version", "winhttp", "userenv")
# Single-digit minor/patch: QMK's USB bcdDevice and the radio's five-byte field.
KEYBOARD_VERSION = re.compile(r"^[0-9]{1,2}\.[0-9]\.[0-9]$")
RADIO_VERSION = re.compile(r"^[0-9]\.[0-9]\.[0-9]$")


def manager_version():
    version = (UPDATER / "VERSION").read_text().strip()
    if not re.fullmatch(r"(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2}", version) or any(int(i) > 65535 for i in version.split(".")):
        raise ValueError("Invalid Manager version")
    return version


def sign_release(data):
    # The update verification key belongs to Manager alone. Public builds
    # never need the private key and leave the published ticket untouched.
    key = Path.home() / ".config/k1maxmanager/manager-signing.pem"
    if not key.is_file() or key.stat().st_mode & 0o077:
        raise RuntimeError("Manager release signing key missing or accessible to other users")
    public = (UPDATER / "core/manager_public.h").read_text()
    expected = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})", public))
    modulus = subprocess.check_output(["openssl", "rsa", "-in", key, "-noout", "-modulus"])
    if bytes.fromhex(modulus.decode().split("=")[1]) != expected:
        raise RuntimeError("Wrong Manager signing key")
    version = [int(x) for x in manager_version().split(".")]
    record = struct.pack("<8s3H2xI12x32s", b"K1MGR01", *version, len(data), hashlib.sha256(data).digest())
    signature = subprocess.check_output(["openssl", "dgst", "-sha256", "-sign", key], input=record)
    if len(signature) != 256:
        raise RuntimeError("Invalid Manager release signature size")
    ticket = UPDATER / "manager.ticket"
    ticket.write_bytes(record + signature)
    ticket.chmod(0o644)


def keyboard_version():
    version = json.loads(KEYBOARD_JSON.read_text())["usb"]["device_version"]
    if not KEYBOARD_VERSION.match(version):
        raise RuntimeError(f"keyboard.json usb.device_version {version!r} must be M.m.p with one-digit minor and patch")
    return version


def radio_version():
    version = patch_radio.REPORTED_VERSION.decode("ascii")
    if not RADIO_VERSION.match(version):
        raise RuntimeError(f"Radio version {version!r} must be X.Y.Z with one digit each (five-byte field)")
    return version


def find_toolchain(selected=None):
    candidates = [Path(p) for p in (selected, os.environ.get("MINGW_TOOLCHAIN")) if p]
    candidates += sorted(Path("/opt").glob("mingw-w64-gcc-*"), reverse=True)
    for candidate in candidates:
        directory = candidate / "bin" if (candidate / "bin").is_dir() else candidate
        if (directory / "x86_64-w64-mingw32-g++").exists():
            return str(directory / "x86_64-w64-mingw32-")
    found = shutil.which("x86_64-w64-mingw32-g++")
    if found:
        return str(Path(found).parent / "x86_64-w64-mingw32-")
    raise RuntimeError("MinGW-w64 x86_64 cross compiler not found; use --toolchain or MINGW_TOOLCHAIN")


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def bundled_images():
    """Return checked (keyboard, radio) images and their identities."""
    dist = ROOT / "dist"
    manifest_path, keyboard_path = dist / "manifest.json", dist / f"{manage.TARGET}.bin"
    radio_path = dist / patch_radio.OUTPUT_NAME
    for path, hint in ((manifest_path, "./build.sh"), (keyboard_path, "./build.sh"), (radio_path, "python3 scripts/patch_radio.py --download")):
        if not path.exists():
            raise RuntimeError(f"{path.relative_to(ROOT)} is missing; run {hint}")
    manifest = json.loads(manifest_path.read_text())
    if manifest.get("source_sha256") != manage.file_digest(manage.firmware_inputs()):
        raise RuntimeError("dist/ keyboard image is older than the sources; run ./build.sh first")
    version = keyboard_version()
    if manifest.get("keyboard_version") != version:
        raise RuntimeError(f"dist/manifest.json records keyboard {manifest.get('keyboard_version')}, keyboard.json {version}; run ./build.sh")
    keyboard = keyboard_path.read_bytes()
    if sha256(keyboard) != manifest["artifacts"][keyboard_path.name]["sha256"]:
        raise RuntimeError("dist keyboard image differs from dist/manifest.json")
    manage.validate_binary(keyboard_path)
    radio = radio_path.read_bytes()
    if sha256(radio) != patch_radio.OUTPUT_SHA256:
        raise RuntimeError("dist radio image is not the reviewed build; run scripts/patch_radio.py")
    patch_radio.validate_image(radio)
    phase3_ticket.validate(radio, phase3_ticket.PUBLIC_HEADER.read_text())
    rversion = radio_version()
    for offset in patch_radio.VERSION_OFFSETS:
        if radio[offset:offset + 5] != rversion.encode():
            raise RuntimeError("Radio image version fields differ from patch_radio.REPORTED_VERSION")
    return keyboard_path, keyboard, version, radio_path, radio, rversion, manifest["source_sha256"]


def write_bundle_header(path, keyboard, kversion, radio, rversion, source, wireless=b"", setup=b"", setup_version="", packed=b"", service=b""):
    path.write_text(
        "// Generated by scripts/build_updater.py. Do not edit.\n#pragma once\n"
        f'#define K1_MANAGER_VERSION "{manager_version()}"\n'
        f'#define K1_MANAGER_NUMBERS {manager_version().replace(".", ",")}\n'
        f'#define K1_BUNDLE_KB_VERSION "{kversion}"\n#define K1_BUNDLE_KB_SIZE {len(keyboard)}u\n'
        f'#define K1_BUNDLE_KB_SHA256 "{sha256(keyboard)}"\n#define K1_BUNDLE_RADIO_VERSION "{rversion}"\n'
        f'#define K1_BUNDLE_RADIO_SIZE {len(radio)}u\n#define K1_BUNDLE_RADIO_SHA256 "{sha256(radio)}"\n'
        f'#define K1_BUNDLE_BT_SIZE {len(wireless)}u\n#define K1_BUNDLE_BT_SHA256 "{sha256(wireless)}"\n'
        f'#define K1_SETUP_VERSION "{setup_version}"\n#define K1_SETUP_SIZE {len(setup)}u\n'
        f'#define K1_SETUP_SHA256 "{sha256(setup)}"\n'
        f'#define K1_PACKED_SIZE {len(packed)}u\n#define K1_PACKED_SHA256 "{sha256(packed)}"\n'
        f'#define K1_SERVICE_VERSION "{service_version()}"\n#define K1_SERVICE_SIZE {len(service)}u\n'
        f'#define K1_SERVICE_SHA256 "{sha256(service)}"\n'
        f'#define K1_BUNDLE_SOURCE_SHA256 "{source}"\n')


def write_notices(path):
    path.write_text("".join(f"{title}\n\n{source.read_text(encoding='utf-8').strip()}\n\n\n" for title, source in NOTICES),
                    encoding="utf-8")


def write_resources(path, icon, keyboard_path, radio_path, kversion, rversion):
    major, minor, patch = (int(part) for part in manager_version().split("."))
    quoted = lambda p: '"' + p.resolve().as_posix() + '"'
    fonts = "\n".join(f"{resource} RCDATA {quoted(FONTS / name)}" for resource, name in FONT_RESOURCES.items())
    path.write_text(f"""// Generated by scripts/build_updater.py. Do not edit.
#include <windows.h>
#include "resource.h"
IDI_APP ICON {quoted(icon)}
IDR_KEYBOARD_IMAGE RCDATA {quoted(keyboard_path)}
IDR_RADIO_IMAGE RCDATA {quoted(radio_path)}
IDR_LIGHTING_SERVICE RCDATA {quoted(path.parent / SERVICE_NAME)}
IDR_PACKED_IMAGE RCDATA {quoted(path.parent / "radio.pack")}
IDR_WIRELESS_IMAGE RCDATA {quoted(path.parent / "wireless.bin")}
IDR_SETUP_IMAGE RCDATA {quoted(path.parent / "setup.bin")}
{fonts}
IDR_NOTICES RCDATA {quoted(path.parent / "notices.txt")}
1 24 {quoted(UPDATER / "win/updater.manifest")}
VS_VERSION_INFO VERSIONINFO
FILEVERSION {major},{minor},{patch},0
PRODUCTVERSION {major},{minor},{patch},0
FILEFLAGSMASK 0x3fL
FILEOS VOS_NT_WINDOWS32
FILETYPE VFT_APP
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904b0"
    BEGIN
      VALUE "CompanyName", "K1 Max ANSI RGB firmware project"
      VALUE "FileDescription", "K1 Max Manager"
      VALUE "FileVersion", "{manager_version()}.0"
      VALUE "InternalName", "K1MaxManager"
      VALUE "LegalCopyright", "MIT; bundled keyboard firmware GPL-2.0-or-later; radio image derived from Keychron firmware"
      VALUE "OriginalFilename", "{EXE_NAME}"
      VALUE "ProductName", "K1 Max Manager"
      VALUE "ProductVersion", "{manager_version()}"
      VALUE "Comments", "Keyboard {kversion}, radio {rversion}, service {service_version()}"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x409, 1200
  END
END
""")


def service_version():
    version = (SERVICE / "VERSION").read_text().strip()
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version) or any(int(i) > 65535 for i in version.split(".")):
        raise ValueError("Invalid service version")
    return version


def build_service(prefix, generated):
    version = service_version()
    numbers = version.replace(".", ",") + ",0"
    rc = generated / "lighting.rc"
    rc.write_text(f"""#include <windows.h>
VS_VERSION_INFO VERSIONINFO
FILEVERSION {numbers}
PRODUCTVERSION {numbers}
FILEOS VOS_NT_WINDOWS32
FILETYPE VFT_APP
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904b0"
    BEGIN
      VALUE "FileDescription", "K1 Max Lighting Service"
      VALUE "FileVersion", "{version}"
      VALUE "InternalName", "K1MaxLighting"
      VALUE "OriginalFilename", "{SERVICE_NAME}"
      VALUE "ProductName", "K1 Max Manager"
      VALUE "ProductVersion", "{version}"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x409, 1200
  END
END
""")
    obj = generated / "lighting_resource.o"
    manage.run([prefix+"windres", "-O", "coff", rc, "-o", obj])
    exe = generated / SERVICE_NAME
    manage.run([prefix+"g++", "-std=c++17", "-DUNICODE", "-D_UNICODE", "-O2", "-Wall", "-Wextra", "-Werror",
                "-static", "-municode", "-s", "-Wl,--no-insert-timestamp", *[SERVICE / n for n in SERVICE_SOURCES],
                obj, "-ladvapi32", "-lsetupapi", "-lbluetoothapis", "-lbcrypt", "-lole32", "-luuid", "-o", exe])
    return exe.read_bytes()


def compile_windows(prefix, out, generated, preview=False):
    objects = []
    common = ["-O2", "-Wall", "-Wextra", "-Werror", "-I" + str(generated), "-I" + str(UPDATER / "core"),
              "-I" + str(UPDATER / "win")] + (["-DK1_PREVIEW"] if preview else [])
    for name in CORE_SOURCES:
        obj = generated / (Path(name).stem + ".o")
        manage.run([prefix + "gcc", "-std=c11", *common, "-c", UPDATER / "core" / name, "-o", obj])
        objects.append(obj)
    for name in WIN_SOURCES:
        obj = generated / (Path(name).stem + ".o")
        manage.run([prefix + "g++", "-std=c++17", "-DUNICODE", "-D_UNICODE", *common, "-c", UPDATER / "win" / name, "-o", obj])
        objects.append(obj)
    resources = generated / "resources.o"
    manage.run([prefix + "windres", "-I" + str(UPDATER / "win"), "-O", "coff", generated / "updater.rc", "-o", resources])
    manage.run([prefix + "g++", "-static", "-municode", "-mwindows", "-s", "-Wl,--no-insert-timestamp", *objects, resources,
                *["-l" + lib for lib in LIBRARIES], "-o", out])


def build(toolchain=None, preview=False, release=False):
    if release and preview:
        raise ValueError("Cannot publish a preview")
    prefix = find_toolchain(toolchain)
    keyboard_path, keyboard, kversion, radio_path, radio, rversion, source = bundled_images()
    generated = BUILD / ("preview" if preview else "release")
    shutil.rmtree(generated, ignore_errors=True)
    generated.mkdir(parents=True)
    icon = generated / "k1max-manager.ico"
    python = manage.venv_bin("python")
    if not python.exists():
        raise RuntimeError("Run python3 scripts/manage.py setup first (the icon uses the project's Pillow)")
    manage.run([python, "-I", UPDATER / "icon.py", icon])
    import boot
    slot = (ROOT / "build/boot/alternate.slot").read_bytes()
    wireless = slot[1024:]
    version = boot.generation(kversion)
    if slot[:64] != boot.slot_header(wireless, version, version) or boot.digest(wireless) != keyboard[0x3F38:0x3F58]:
        raise RuntimeError("The wireless application differs from the wired build. Run ./build.sh")
    (generated / "wireless.bin").write_bytes(wireless)
    manifest = json.loads((ROOT / "dist/manifest.json").read_text())
    setup_info = manifest.get("wireless_setup")
    setup, setup_version = keyboard, kversion
    if setup_info:
        setup = (ROOT / "build/boot/setup/factory.bin").read_bytes()
        setup_version = setup_info["version"]
        if (sha256(setup) != setup_info["sha256"] or len(setup) != setup_info["bytes"] or
                boot.validate(setup[:-16]) != boot.generation(setup_version) or
                boot.generation(setup_version)+1 != version):
            raise RuntimeError("Wireless setup image mismatch. Run ./build.sh")
        boot.check_usb_version(setup[0x8000:-16], setup_version)
    (generated / "setup.bin").write_bytes(setup)
    packed = pack_radio.pack(radio)
    (generated / "radio.pack").write_bytes(packed)
    service = build_service(prefix, generated)
    write_bundle_header(generated / "bundle.h", keyboard, kversion, radio, rversion, source, wireless, setup, setup_version, packed, service)
    make_icons.write(generated / "icons.h")
    write_notices(generated / "notices.txt")
    write_resources(generated / "updater.rc", icon, keyboard_path, radio_path, kversion, rversion)
    out = (BUILD / "K1MaxManager-preview.exe") if preview else (ROOT / "dist" / EXE_NAME)
    compile_windows(prefix, out, generated, preview)
    data = out.read_bytes()
    if not preview:
        out.chmod(0o644)
        sums = ROOT / "dist/SHA256SUMS"
        lines = [l for l in (sums.read_text().splitlines() if sums.exists() else []) if l.split()[-1] not in (EXE_NAME, "K1MaxUpdater.exe")]
        sums.write_text("\n".join(lines + [f"{sha256(data)}  {EXE_NAME}"]) + "\n")
    if release:
        sign_release(data)
    print(f"Built Manager {manager_version()} {out} ({len(data)} bytes), SHA-256 {sha256(data)}; keyboard {kversion}, radio {rversion}; wireless {len(wireless)} bytes, USB setup {setup_version}, radio package {len(packed)} bytes, service {service_version()}")
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--toolchain", help="MinGW-w64 installation or bin directory")
    parser.add_argument("--preview", action="store_true", help="UI preview build with fixed states (no device access)")
    parser.add_argument("--release", action="store_true", help="Sign the Manager update ticket for publication")
    args = parser.parse_args()
    try:
        build(args.toolchain, args.preview, args.release)
    except (RuntimeError, subprocess.CalledProcessError, OSError, ValueError) as error:
        sys.exit(f"error: {error}")


if __name__ == "__main__":
    main()
