#!/usr/bin/env python3
"""Build the version-locked LKBT51 connected-idle extension; never flash hardware."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import urllib.request
import zlib
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
import radio_sleep

ROOT = Path(__file__).resolve().parents[1]
ORIGINAL_NAME = "keychron_spi_tmode_fw0.2.2_2505221606.bin"
ORIGINAL_URL = "https://cdn.shopify.com/s/files/1/0059/0630/1017/files/" + ORIGINAL_NAME
ORIGINAL_SHA256 = "7207a5cdc7e339d5852aa3f03d70f179b5e0999c7722123e4bbeca898976e025"
ORIGINAL_SIZE = 98468
ORIGINAL_VERSION = b"0.2.2"
# Radio version: bump by 0.0.1 for every radio change (docs/architecture.md). Exactly
# five ASCII bytes at fixed offsets, so each component is one digit.
REPORTED_VERSION = b"0.3.2"  # Temporary active latency for encrypted update traffic.
OUTPUT_NAME = f"keychron_spi_tmode_fw{REPORTED_VERSION.decode()}_idle24h.bin"
OUTPUT_SHA256 = "27e7afd0542a6315f5ec00f628adb4a0573e9441a840677248de6a1e64865f48"
# Bluetooth information value, module/version replies, KCFWID tag 0x02.
VERSION_OFFSETS = (0x16BAC, 0x16E34, 0x16EF9)
GETTER = 0xCC3C
COMPARISON = 0xCD8A
EXTENSION = ORIGINAL_SIZE - 4  # Replace the old CRC with appended code, then append a new CRC.
CONFIG_ADDRESS = 0x8441D4
MARKER = bytes((0x24, 0x48))
GETTER_BEFORE = bytes.fromhex("020b5a48984800f210037007d4418400")
COMPARISON_BEFORE = bytes.fromhex("4b0b5a489b481bf213038302")

# TC32 source and the two callers are documented in docs/radio-timeout.md.
# Load the same u16 field, double its u32 result only for the explicit marker.
# Literal at +0x1c; returns at +0x18. No new RAM, stack use or global timer changes.
EXTENSION_CODE = bytes.fromhex(
    "060b 5a48 9848 00f2 1003 5a4a 24aa 03c1"
    "9a4a 48aa 00c1 40f0 7007 c006 d4418400"
)
GETTER_AFTER = bytes.fromhex("000b9f06") + struct.pack("<I", EXTENSION) + bytes.fromhex("c006" * 4)
# Call the shared getter, retain the threshold in r3, reload elapsed seconds in
# r0 and perform the original unsigned comparison before its existing branches.
COMPARISON_AFTER = bytes.fromhex("ff97579f03eca0588302c006")


SLEEP_CODE, SLEEP_EDITS, SLEEP_LABELS = radio_sleep.build(EXTENSION + len(EXTENSION_CODE))

def sha256(data):
    return hashlib.sha256(data).hexdigest()


def validate_image(data):
    if len(data) < 32 or data[8:12] != b"KNLT" or data[6:8] != b"\x5d\x02":
        raise ValueError("Not the expected Telink CRC32 image format")
    if len(data) % 16 != 4:
        raise ValueError("Radio DFU requires aligned 16-byte data and a separate 4-byte CRC trailer")
    if struct.unpack_from("<I", data, 0x18)[0] != len(data):
        raise ValueError("Radio image length header does not match the file")
    crc = zlib.crc32(data[:-4]) ^ 0xFFFFFFFF
    if struct.unpack_from("<I", data, len(data)-4)[0] != crc:
        raise ValueError("Radio image CRC32 mismatch")


def patch_image(original):
    # Never locate instructions by a loose byte search or accept another version.
    if len(original) != ORIGINAL_SIZE or sha256(original) != ORIGINAL_SHA256:
        raise ValueError("Unsupported original: expected " + ORIGINAL_NAME + " SHA-256 " + ORIGINAL_SHA256)
    validate_image(original)
    patched = bytearray(original[:-4])
    for offset, before, after in ((GETTER, GETTER_BEFORE, GETTER_AFTER),
                                  (COMPARISON, COMPARISON_BEFORE, COMPARISON_AFTER), *SLEEP_EDITS):
        if patched[offset:offset+len(before)] != before or len(before) != len(after):
            raise ValueError(f"Instruction precondition failed at {offset:#x}")
        patched[offset:offset+len(before)] = after
    for offset in VERSION_OFFSETS:
        if patched[offset:offset+5] != ORIGINAL_VERSION or len(REPORTED_VERSION) != 5:
            raise ValueError(f"Version precondition failed at {offset:#x}")
        patched[offset:offset+5] = REPORTED_VERSION
    patched.extend(EXTENSION_CODE + SLEEP_CODE)
    # Vendor DFU marks completion only on the final four-byte CRC transfer.
    # A full 16-byte last packet is accepted but cannot activate the image.
    patched.extend(b"\xff" * (-len(patched) % 16))
    struct.pack_into("<I", patched, 0x18, len(patched)+4)
    patched.extend(struct.pack("<I", zlib.crc32(patched) ^ 0xFFFFFFFF))
    validate_image(patched)
    if sha256(patched) != OUTPUT_SHA256:
        raise ValueError(f"Patched image SHA-256 {sha256(patched)} does not match the reviewed OUTPUT_SHA256")
    return bytes(patched)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--input", type=Path, help="Unmodified vendor image (exact version/hash required)")
    source.add_argument("--download", action="store_true", help="Fetch the pinned public vendor image")
    parser.add_argument("--output", type=Path, default=ROOT / "dist" / OUTPUT_NAME)
    args = parser.parse_args()
    if args.download:
        with urllib.request.urlopen(ORIGINAL_URL, timeout=60) as response:
            original = response.read(ORIGINAL_SIZE+1)
    else:
        original = args.input.read_bytes()
    if args.input and args.output.resolve() == args.input.resolve():
        parser.error("Output must differ from the original; in-place patching is not supported")
    try:
        patched = patch_image(original)
    except ValueError as error:
        parser.error(str(error))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(patched)
    args.output.chmod(0o644)
    manifest = {
        "original": {"name": ORIGINAL_NAME, "url": ORIGINAL_URL, "sha256": ORIGINAL_SHA256, "bytes": len(original),
                     "version": ORIGINAL_VERSION.decode("ascii")},
        "patched": {"name": args.output.name, "sha256": sha256(patched), "bytes": len(patched),
                    "reported_version": REPORTED_VERSION.decode("ascii"), "custom_build": True},
        "extension": {"config_marker_offsets": [9, 10], "config_marker_hex": MARKER.hex(),
                      "seconds_per_unit": 2, "maximum_seconds": 131070,
                      "keyboard_requested_seconds": 86400, "keyboard_wire_value": 43200},
        "sleep": {"protocol_command": radio_sleep.CMD, "protocol_magic": radio_sleep.MAGIC.decode(),
                  "phases": {"1": "READY support", "2": "active Bluetooth suspend"},
                  "state_ram": radio_sleep.PHASE, "ready_owner_ram": radio_sleep.OWN_READY,
                  "code_bytes": len(SLEEP_CODE), "entry_points": SLEEP_LABELS,
                  "patch_offsets": [offset for offset, _, _ in SLEEP_EDITS],
                  "active_manual_latency": 0, "idle_manual_latency": 30,
                  "update_stamp_ram": radio_sleep.UPDATE_STAMP, "update_manual_latency": 0,
                  "active_suspend_mask": 3, "idle_suspend_mask": 3, "retention": False},
        "staging": {"spi_command": radio_sleep.STAGE_CMD, "write_bytes": 20, "ack_bytes": 8, "install": False},
        "rgb": {"handle": 26, "value_ram": radio_sleep.RGB_VALUE, "spi_command": radio_sleep.RGB_CMD,
                "bytes": 8, "encrypted": True},
        "retention": {"enabled": False,
                      "reason": "Withdrawn after connected-idle wake failures with custom 0.2.6"},
        "hardware_validated": False,
    }
    args.output.with_suffix(".manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Built {args.output} ({len(patched)} bytes), SHA-256 {sha256(patched)}")


if __name__ == "__main__":
    main()
