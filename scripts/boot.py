# SPDX-License-Identifier: GPL-2.0-or-later
"""Build a wired factory image and its separately linked, device-free B fixture."""
from pathlib import Path
import hashlib
import re
import struct
import subprocess
import zlib

ROOT = Path(__file__).resolve().parents[1]
BOARD = ROOT / "firmware/k1max_ansi_rgb"
A = 0x08008000
B = 0x08020400
SLOT = 96 * 1024
KEY = 0x3C00
DESCRIPTOR = 0x3F00
SELF_HASH = 0x3FE0


def digest(data):
    return hashlib.sha256(data).digest()


def generation(version):
    major, minor, patch = (int(n) for n in version.split('.'))
    if not (0 <= major <= 99 and 0 <= minor < 10 and 0 <= patch < 10 and major+minor+patch):
        raise ValueError("Invalid keyboard generation")
    return major*100 + minor*10 + patch


def check_vectors(data, base, size):
    sp, pc = struct.unpack_from('<II', data)
    if not (0x20000000 < sp <= 0x20010000 and sp % 8 == 0):
        raise ValueError("Invalid initial STM32 stack pointer")
    if not (pc & 1 and base+1024 <= pc < base+size):
        raise ValueError(f"Invalid application vectors at {base:#x}")


def check_usb_version(app, version):
    major, minor, patch = (int(n) for n in version.split('.'))
    bcd = (major//10 << 12) | (major%10 << 8) | (minor << 4) | patch
    if app.count(struct.pack('<HHH', 0x3434, 0x0A10, bcd)) != 1:
        raise ValueError(f"Expected one ANSI RGB USB descriptor at version {version}")


def check_app(data, base):
    if not 1024 < len(data) <= SLOT:
        raise ValueError("Application does not fit its execution slot")
    check_vectors(data, base, len(data))


def validate(data):
    """Check the combined body, excluding the existing 16-byte DFU suffix."""
    if len(data) <= 0x8400 or len(data) > 0x20000:
        raise ValueError("Invalid factory image length")
    sp, pc = struct.unpack_from('<II', data)
    if sp != 0x2000FFC0 or not (pc & 1 and 0x08000040 <= pc < 0x08003C00):
        raise ValueError("Invalid loader vectors")
    if digest(data[:SELF_HASH]) != data[SELF_HASH:0x4000]:
        raise ValueError("Loader checksum mismatch")
    if data[0x4000:0x8000] != b'\xff'*0x4000:
        raise ValueError("Nonempty keyboard settings gap")
    tag, version, a_len, b_len, owner, a_hash, b_hash = struct.unpack_from('<8sIIII32s32s', data, DESCRIPTOR)
    if tag != b'K1BOOT4\0' or not 1 <= version <= 9999 or not 1024 < b_len <= SLOT or owner not in (0, 1):
        raise ValueError("Invalid boot policy")
    app = data[0x8000:]
    check_app(app, A)
    if a_len != len(app) or a_hash != digest(app) or not any(b_hash):
        raise ValueError("Factory application mismatch")
    return version


def slot_header(app, version, base_version):
    check_app(app, B)
    return struct.pack('<8sHHIIIII32s', b'K1SLOT4', 0x3434, 0x0A10, B, len(app),
                       version, base_version, 1, digest(app))


def slot_record(app, header, signature=b'\xff'*256):
    # The fixture represents the result of a completed transfer. On device
    # the commit word must be programmed separately, after image verification.
    if len(header) != 64 or len(signature) != 256:
        raise ValueError("Invalid slot header or signature size")
    return (header + signature + b'K1GO').ljust(1024, b'\xff') + app


def public_key(path, folder):
    # The optional input is a public PEM only. No signing key enters the build.
    pem = Path(path).read_bytes()
    if not pem.startswith(b'-----BEGIN PUBLIC KEY-----'):
        raise ValueError("Expected a PEM public key, not a private key")
    text = subprocess.check_output(['openssl', 'rsa', '-pubin', '-text', '-modulus', '-noout'], input=pem)
    modulus = re.search(rb'Modulus=([0-9A-Fa-f]+)', text)
    if not modulus or not re.search(rb'Exponent: 65537\b', text):
        raise ValueError("Expected RSA-2048, exponent 65537")
    n = int(modulus[1], 16)
    if n.bit_length() != 2048 or not n & 1:
        raise ValueError("Invalid owner key")
    record = (n.to_bytes(256, 'little') + pow(2, 4096, n).to_bytes(256, 'little')
              + struct.pack('<I', -pow(n, -1, 1 << 32) & 0xFFFFFFFF))
    (folder / "owner.bin").write_bytes(record)
    return digest(n.to_bytes(256, 'big'))


def assemble(folder, compiler, env, qmk, version, a, b, suffix, owner=None):
    folder.mkdir(parents=True, exist_ok=True)
    check_app(a, A)
    check_app(b, B)
    check_usb_version(a, version)
    check_usb_version(b, version)
    if len(suffix) != 16 or suffix[-8:-4] != b'UFD\x10':
        raise ValueError("QMK DFU suffix missing")
    epoch = generation(version)
    fingerprint = public_key(owner, folder) if owner else bytes(32)
    boot = BOARD / 'boot'
    ext = qmk / 'lib/chibios/os/common/ext'
    flags = ['-mcpu=cortex-m4', '-mthumb', '-mfloat-abi=soft', '-mno-unaligned-access',
             '-O2', '-flto', '-ffreestanding', '-ffunction-sections', '-fdata-sections',
             '-fno-unwind-tables', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-nostdlib',
             '-Wl,--gc-sections', '-Wl,-Map=loader.map', '-T', boot/'boot.ld',
             '-I', BOARD/'app', '-I', folder, '-I', ext/'ARM/CMSIS/Core/Include', '-I', ext/'ST/STM32F4xx']
    subprocess.run([compiler, *flags, boot/'start.c', boot/'choose.c', '-lc', '-lgcc', '-o', 'loader.elf'],
                   cwd=folder, env=env, check=True)
    objcopy = Path(compiler).with_name("arm-none-eabi-objcopy")
    subprocess.run([objcopy, '-O', 'binary', 'loader.elf', 'loader.bin'], cwd=folder, env=env, check=True)
    code = (folder/'loader.bin').read_bytes()
    if len(code) > KEY:
        raise ValueError("Loader overlaps boot policy")
    policy = struct.pack('<8sIIII32s32s32s', b'K1BOOT4', epoch, len(a), len(b), int(bool(owner)),
                         digest(a), digest(b), fingerprint)
    record = (folder/'owner.bin').read_bytes() if owner else b''
    loader = ((code.ljust(KEY, b'\xff') + record).ljust(DESCRIPTOR, b'\xff') + policy).ljust(SELF_HASH, b'\xff')
    loader += digest(loader)
    body = loader + b'\xff'*0x4000 + a
    validate(body)
    (folder/'sector0.bin').write_bytes(loader)
    (folder/'alternate.slot').write_bytes(slot_record(b, slot_header(b, epoch, epoch)))
    data = body + suffix[:12]
    return data + struct.pack('<I', zlib.crc32(data) ^ 0xFFFFFFFF)
