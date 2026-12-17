#!/usr/bin/env python3
"""Portable, single-target build entry point. No global QMK configuration."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import venv
import zlib

ROOT = Path(__file__).resolve().parents[1]
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())
QMK = ROOT / ".deps/qmk"
VENV = ROOT / ".venv"
TARGET = "k1max_ansi_rgb"

# Build options come from the checked-in QMK configuration. Retain PATH,
# ARM_TOOLCHAIN and MAKE as supported tool selectors, but isolate compiler
# flags, search paths and make overrides from an interactive shell.
BUILD_ENV_OVERRIDES = (
    "MAKEFLAGS", "MFLAGS", "GNUMAKEFLAGS", "MAKEOVERRIDES", "QMK_USERSPACE",
    "CFLAGS", "CPPFLAGS", "CXXFLAGS", "ASFLAGS", "LDFLAGS", "LDLIBS", "LIBS",
    "EXTRAFLAGS", "EXTRACFLAGS", "EXTRACPPFLAGS", "EXTRACXXFLAGS", "EXTRAASFLAGS", "EXTRALDFLAGS",
    "EXTRA_CFLAGS", "EXTRA_CPPFLAGS", "EXTRA_CXXFLAGS", "EXTRA_ASFLAGS", "EXTRA_LDFLAGS",
    "OPT_DEFS", "CDEFS", "CXXDEFS", "ADEFS",
    "CPATH", "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "OBJC_INCLUDE_PATH", "LIBRARY_PATH",
    "COMPILER_PATH", "GCC_EXEC_PREFIX", "CC", "CXX", "CPP", "AS", "LD", "AR", "NM",
    "OBJCOPY", "OBJDUMP", "SIZE", "READELF", "STRIP", "CROSS_COMPILE", "TOOLCHAIN",
)


def run(args, cwd=ROOT, env=None, capture=False):
    return subprocess.run([str(arg) for arg in args], cwd=cwd, env=env, check=True,
                          text=True, stdout=subprocess.PIPE if capture else None).stdout


def venv_bin(name):
    return VENV / ("Scripts" if os.name == "nt" else "bin") / name


def checkout(destination, url, revision, reference=None):
    if (destination / ".git").exists():
        head = subprocess.run(["git", "rev-parse", "--verify", "HEAD"], cwd=destination, text=True, capture_output=True)
        if head.returncode == 0:
            actual = head.stdout.strip()
            if actual != revision:
                raise RuntimeError(f"{destination}: expected {revision}, found {actual}; refusing to change an existing checkout")
            return
        # An interrupted initial fetch has a repository but no HEAD: resume it.
    else:
        destination.mkdir(parents=True, exist_ok=True)
        run(["git", "init", "--quiet", destination])
        run(["git", "remote", "add", "origin", url], cwd=destination)
    run(["git", "fetch", "--depth=1", reference or "origin", revision], cwd=destination)
    run(["git", "checkout", "--detach", "--quiet", revision], cwd=destination)


def setup(reference=None):
    checkout(QMK, LOCK["qmk"]["url"], LOCK["qmk"]["revision"], reference)
    for name, revision in LOCK["submodules"].items():
        recorded = run(["git", "rev-parse", f"HEAD:{name}"], cwd=QMK, capture=True).strip()
        if recorded != revision:
            raise RuntimeError(f"Lock does not match QMK submodule {name}")
        url = run(["git", "config", "-f", ".gitmodules", "--get", f"submodule.{name}.url"], cwd=QMK, capture=True).strip()
        local = reference / name if reference and (reference / name / ".git").exists() else None
        checkout(QMK / name, url, revision, local)
    if not venv_bin("python").exists():
        venv.EnvBuilder(with_pip=True).create(VENV)
    run([venv_bin("python"), "-m", "pip", "install", "-r", ROOT / "requirements-build.txt"])


def compiler_environment(toolchain=None):
    env = os.environ.copy()
    for variable in BUILD_ENV_OVERRIDES:
        env.pop(variable, None)
    toolchain = toolchain or env.get("ARM_TOOLCHAIN")
    if toolchain:
        directory = Path(toolchain).expanduser().resolve()
        if (directory / "bin").is_dir():
            directory /= "bin"
        env["PATH"] = str(directory) + os.pathsep + env.get("PATH", "")
    compiler = shutil.which("arm-none-eabi-gcc", path=env.get("PATH"))
    if not compiler:
        raise RuntimeError("Install Arm GNU Toolchain or set ARM_TOOLCHAIN to its installation directory")
    version = run([compiler, "-dumpfullversion", "-dumpversion"], env=env, capture=True).strip()
    if int(version.split(".")[0]) < 10:
        raise RuntimeError(f"Arm GCC {version} is too old; select GCC 13.2 with ARM_TOOLCHAIN or PATH")
    env["PATH"] = str(venv_bin("python").parent) + os.pathsep + env["PATH"]
    env["QMK_HOME"] = str(QMK)
    env["SOURCE_DATE_EPOCH"] = str(LOCK["source_date_epoch"])
    env["SKIP_GIT"] = "yes"
    env["LC_ALL"] = "C"
    for executable in (env.get("MAKE", "make"), "dfu-suffix"):
        if not shutil.which(executable, path=env["PATH"]):
            raise RuntimeError(f"Required build tool missing: {executable}")
    return env, compiler, version


def validate_binary(path):
    data = path.read_bytes()
    if not 32768 < len(data) <= 128 * 1024 + 16:
        raise RuntimeError("Firmware does not fit the K1 Max STM32F401 flash layout")
    stack, reset = struct.unpack_from("<II", data)
    if not (0x20000000 < stack <= 0x20010000 and stack % 8 == 0):
        raise RuntimeError("Invalid initial STM32 stack pointer")
    if data[0x3F00:0x3F08] == b"K1BOOT4\0":
        import boot
        try:
            if boot.validate(data[:-16]) != boot.generation(keyboard_version()):
                raise ValueError("Boot version mismatch")
        except ValueError as error:
            raise RuntimeError(str(error)) from error
    elif not (reset & 1 and 0x08008000 <= reset < 0x08000000 + len(data) - 16):
        raise RuntimeError("Invalid firmware reset vector")
    if data[-8:-4] != b"UFD\x10" or struct.unpack_from("<I", data, len(data)-4)[0] != (zlib.crc32(data[:-4]) ^ 0xFFFFFFFF):
        raise RuntimeError("Missing or invalid DFU suffix/checksum")


def file_digest(paths):
    digest = hashlib.sha256()
    for path in sorted(paths):
        digest.update(str(path.relative_to(ROOT)).encode() + b"\0" + path.read_bytes())
    return digest.hexdigest()


def validate_dependency(patches):
    # Compare all tracked dependency files with HEAD plus precisely our patches.
    # An isolated index leaves the real dependency index and worktree alone.
    with tempfile.TemporaryDirectory(prefix="k1max-index-") as folder:
        env = os.environ.copy()
        env["GIT_INDEX_FILE"] = str(Path(folder) / "index")
        run(["git", "read-tree", "HEAD"], cwd=QMK, env=env)
        for patch in patches:
            run(["git", "apply", "--cached", patch], cwd=QMK, env=env)
        run(["git", "diff", "--exit-code", "--ignore-submodules=all"], cwd=QMK, env=env, capture=True)


def prepare_overlay():
    actual = run(["git", "rev-parse", "HEAD"], cwd=QMK, capture=True).strip()
    if actual != LOCK["qmk"]["revision"]:
        raise RuntimeError("QMK dependency revision differs from dependencies.lock.json")
    for name, revision in LOCK["submodules"].items():
        actual = run(["git", "rev-parse", "HEAD"], cwd=QMK / name, capture=True).strip()
        if actual != revision:
            raise RuntimeError(f"Submodule {name} differs from dependencies.lock.json")
        if run(["git", "status", "--porcelain", "--untracked-files=no"], cwd=QMK / name, capture=True).strip():
            raise RuntimeError(f"Modified dependency: {name}")
    patches = sorted((ROOT / "patches").glob("*.patch"))
    receipts = ROOT / ".deps/applied-patches"
    previous = sorted(receipts.glob("*.patch"))
    if previous and [p.read_bytes() for p in previous] != [p.read_bytes() for p in patches]:
        # Updating project patches is supported, but never discard edits in .deps.
        validate_dependency(previous)
        run(["git", "apply", "--reverse", *reversed(previous)], cwd=QMK)
        try:
            if patches: run(["git", "apply", *patches], cwd=QMK)
        except subprocess.CalledProcessError:
            run(["git", "apply", *previous], cwd=QMK)
            raise
    elif not previous:
        for patch in patches:
            reverse = subprocess.run(["git", "apply", "--reverse", "--check", str(patch)], cwd=QMK, capture_output=True)
            if reverse.returncode:
                run(["git", "apply", "--check", patch], cwd=QMK)
                run(["git", "apply", patch], cwd=QMK)
    validate_dependency(patches)
    shutil.rmtree(receipts, ignore_errors=True)
    receipts.mkdir(parents=True)
    for patch in patches: shutil.copy2(patch, receipts / patch.name)
    destination = QMK / "keyboards" / TARGET
    if destination.exists():
        shutil.rmtree(destination)
    shutil.copytree(ROOT / "firmware" / TARGET, destination)


def firmware_inputs():
    """Every file that determines the keyboard image (recorded as source_sha256)."""
    inputs = [p for folder in ("firmware", "patches") for p in (ROOT / folder).rglob("*") if p.is_file()]
    inputs += [ROOT / "dependencies.lock.json", ROOT / "requirements-build.txt", Path(__file__).resolve(), ROOT / "scripts/boot.py",
               ROOT / "scripts/patch_radio.py", ROOT / "scripts/radio_sleep.py",
               ROOT / "scripts/radio_retention.py", ROOT / "via/k1max_ansi_rgb.json"]
    return inputs


def keyboard_version():
    """Keyboard firmware version: QMK usb.device_version, the USB bcdDevice."""
    return json.loads((ROOT / "firmware" / TARGET / "keyboard.json").read_text())["usb"]["device_version"]


def build(args):
    if not venv_bin("qmk").exists() or not (QMK / ".git").exists():
        raise RuntimeError("Run python3 scripts/manage.py setup first")
    env, compiler, version = compiler_environment(args.toolchain)
    # QMK's Makefiles do not support whitespace in the dependency working path.
    if any(char.isspace() for char in str(QMK)):
        raise RuntimeError("QMK requires the project checkout path to contain no whitespace")
    prepare_overlay()
    source_hash = file_digest(firmware_inputs())
    stamp = ROOT / "build/inputs.json"
    signature = {"source_sha256": source_hash, "compiler": compiler, "compiler_version": version}
    if not stamp.exists() or json.loads(stamp.read_text()) != signature:
        # Only generated products in this project's private dependency are removed.
        shutil.rmtree(QMK / ".build", ignore_errors=True)
    stamp.parent.mkdir(exist_ok=True)
    log = ROOT / "build/build.log"
    command = [env.get("MAKE", "make"), f"-j{args.jobs}", f"{TARGET}:default", f"QMK_BIN={venv_bin('qmk')}", "SKIP_GIT=yes", "QMK_USERSPACE="]
    print(f"Building {TARGET} with Arm GCC {version}; log: {log}", flush=True)
    import boot
    prefix = QMK / ".build" / f"{TARGET}_default"
    boot_dir = ROOT / "build/boot"
    boot_dir.mkdir(parents=True, exist_ok=True)
    def build_pair(stream, folder, version, *options):
        folder.mkdir(parents=True, exist_ok=True)
        images = []
        for script in ("K1_ALT", "STM32F401xC"):
            result = subprocess.run([*command, *options, "MCU_LDSCRIPT="+script], cwd=QMK, env=env, stdout=stream, stderr=subprocess.STDOUT)
            if result.returncode:
                print("\n".join(log.read_text(errors="replace").splitlines()[-50:]), file=sys.stderr)
                raise RuntimeError("Firmware build failed; full output in build/build.log")
            images.append(prefix.with_suffix(".bin").read_bytes())
            if script == "K1_ALT":
                shutil.copy2(prefix.with_suffix(".elf"), folder / "alternate.elf")
        b, a = images
        return boot.assemble(folder, compiler, env, QMK, version, a[:-16], b[:-16], a[-16:], args.boot_public_key)

    # Only the first wireless release needs a second USB target for the
    # one-time migration. Future releases can update from either running slot.
    setup = None
    with log.open("w") as stream:
        if keyboard_version() == "0.0.6" and not args.boot_public_key:
            setup = build_pair(stream, boot_dir / "setup", "0.0.5", "K1_BUILD_SETUP=yes")
            (boot_dir / "setup/factory.bin").write_bytes(setup)
        factory = build_pair(stream, boot_dir, keyboard_version(), "K1_BUILD_SETUP=no")
    stamp.write_text(json.dumps(signature, indent=2) + "\n")
    dist = ROOT / "dist"
    dist.mkdir(exist_ok=True)
    artifacts = {}
    for suffix in ("bin", "elf", "map"):
        src = QMK / ".build" / f"{TARGET}_default.{suffix}"
        dst = dist / f"{TARGET}.{suffix}"
        if suffix == "bin":
            dst.write_bytes(factory)
            validate_binary(dst)
        else:
            shutil.copy2(src, dst)
        artifacts[dst.name] = {"bytes": dst.stat().st_size, "sha256": hashlib.sha256(dst.read_bytes()).hexdigest()}
    shutil.copy2(ROOT / "via/k1max_ansi_rgb.json", dist / "k1max_ansi_rgb.json")
    size_tool = str(Path(compiler).with_name("arm-none-eabi-size"))
    size = run([size_tool, "-A", dist / f"{TARGET}.elf"], capture=True)
    (dist / "size.txt").write_text(size)
    packages = run([venv_bin("python"), "-m", "pip", "freeze"], capture=True).splitlines()
    sys.path.insert(0, str(ROOT / "scripts"))
    import patch_radio
    manifest = {"boot": {"format": 4, "factory": boot.A, "alternate": boot.B,
                         "loader_sha256": boot.digest(factory[:0x4000]).hex(),
                         "app_sha256": factory[0x3F18:0x3F38].hex(), "alternate_sha256": factory[0x3F38:0x3F58].hex(),
                         "owner_modulus_sha256": factory[0x3F58:0x3F78].hex() if args.boot_public_key else None},
                "target": TARGET, "keymap": "default", "keyboard_version": keyboard_version(),
                "connection_idle_seconds": 86400,  # Default before a Manager edit
                "idle_timeouts": {"bluetooth_minutes": {"min": 1, "max": 2184, "default": 1440},
                                  "connected_rgb_seconds": {"min": 1, "max": 3600, "default": 60}},
                "radio_requirement": {"firmware": patch_radio.OUTPUT_NAME, "version": patch_radio.REPORTED_VERSION.decode(),
                                      "sha256": patch_radio.OUTPUT_SHA256,
                                      "config_marker_hex": "2448", "wire_timeout": 43200,
                                      "seconds_per_unit": 2, "stock_radio_idle_seconds": 43200,
                                      "sleep_protocol": "K1PM/2", "active_suspend_requires_negotiation": True},
                "qmk_revision": LOCK["qmk"]["revision"], "submodules": LOCK["submodules"],
                "compiler": run([compiler, "--version"], env=env, capture=True).splitlines()[0],
                "python_packages": packages, "source_sha256": source_hash,
                "source_date_epoch": LOCK["source_date_epoch"], "artifacts": artifacts,
                "hardware_validated": False}
    if setup:
        manifest["wireless_setup"] = {"version": "0.0.5", "bytes": len(setup), "sha256": boot.digest(setup).hex()}
    (dist / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    (dist / "SHA256SUMS").write_text("".join(f"{data['sha256']}  {name}\n" for name, data in artifacts.items()))
    for path in dist.iterdir():
        if path.is_file(): path.chmod(0o644)
    print(f"Built {dist / (TARGET + '.bin')} ({artifacts[TARGET + '.bin']['bytes']} bytes)")


def test():
    run([sys.executable, "-m", "unittest", "discover", "-s", "tests", "-v"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    setup_parser = commands.add_parser("setup", help="Fetch pinned dependencies and create a local Python environment")
    setup_parser.add_argument("--reference", type=Path, help="Optional existing QMK clone used only as a download source")
    build_parser = commands.add_parser("build", help="Build only K1 Max ANSI RGB; never flash")
    build_parser.add_argument("--toolchain", help="Arm GNU Toolchain directory (or ARM_TOOLCHAIN/PATH)")
    build_parser.add_argument("--boot-public-key", type=Path, help="Optional owner RSA-2048 public PEM for signed B candidates")
    build_parser.add_argument("--jobs", type=int, default=min(os.cpu_count() or 2, 8))
    commands.add_parser("test", help="Run host regression tests, no ARM toolchain needed")
    commands.add_parser("clean", help="Remove generated build outputs only")
    args = parser.parse_args()
    if args.command == "setup": setup(args.reference.resolve() if args.reference else None)
    elif args.command == "build":
        if args.jobs < 1: parser.error("--jobs must be positive")
        build(args)
    elif args.command == "test": test()
    else:
        for path in (ROOT / "build", QMK / ".build"):
            shutil.rmtree(path, ignore_errors=True)
        dist = ROOT / "dist"
        if dist.is_dir() and not dist.is_symlink():
            for path in dist.iterdir():
                if path.name != "K1MaxManager.exe":
                    if path.is_symlink() or not path.is_dir():
                        path.unlink()
                    else:
                        shutil.rmtree(path)


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, subprocess.CalledProcessError, OSError) as error:
        sys.exit(f"error: {error}")
