"""Factory package, owner key and recoverable slot tests."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'scripts'))
import boot

BINARY = ROOT/'dist/k1max_ansi_rgb.bin'
SLOT = ROOT/'build/boot/alternate.slot'


class BootTests(unittest.TestCase):
    def setUp(self):
        if not BINARY.exists() or not SLOT.exists():
            self.skipTest("Run ./build.sh first for both application links")
        self.image = BINARY.read_bytes()[:-16]
        self.version = boot.validate(self.image)

    def test_factory_validation(self):
        for offset in (0, 4, 1024, boot.DESCRIPTOR, boot.SELF_HASH, 0x4000, 0x8000, 0x8004, len(self.image)-1):
            image = bytearray(self.image)
            image[offset] ^= 1
            with self.assertRaises(ValueError):
                boot.validate(image)
        b = SLOT.read_bytes()
        self.assertEqual(b[320:324], b'K1GO')
        self.assertEqual(b[324:1024], bytes([255])*700)
        self.assertEqual(b[:64], boot.slot_header(b[1024:], self.version, self.version))
        self.assertEqual(boot.digest(b[1024:]), self.image[0x3F38:0x3F58])

    def selector(self, folder, extra=(), fixtures=()):
        exe = folder/'boot'
        options = ['-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror']
        if os.environ.get('SANITIZE') == '1':
            options += ['-fsanitize=address,undefined', '-fno-omit-frame-pointer']
        board = ROOT/'firmware/k1max_ansi_rgb'
        subprocess.run([os.environ.get('CC', 'cc'), *options, *extra, '-I', folder, '-I', board/'app',
                        '-I', board/'boot', board/'boot/choose.c', ROOT/'tests/boot.c', '-o', exe], check=True)
        subprocess.run([exe, BINARY, SLOT, *fixtures], check=True)

    def test_interrupted_install(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.selector(Path(tmp))

    @unittest.skipUnless(shutil.which('openssl'), 'OpenSSL needed for owner key test')
    def test_separate_owner_key(self):
        # Ephemeral test data only. No private key goes into either artifact.
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            key = subprocess.check_output(['openssl', 'genrsa', '2048'], stderr=subprocess.DEVNULL)
            pub = folder/'public.pem'
            pub.write_bytes(subprocess.check_output(['openssl', 'rsa', '-pubout'], input=key, stderr=subprocess.DEVNULL))
            boot.public_key(pub, folder)
            app = SLOT.read_bytes()[1024:]
            header = boot.slot_header(app, self.version+1, self.version)
            path = folder/'header'
            path.write_bytes(header)
            signature = subprocess.check_output(['openssl','dgst','-sha256','-sign','/dev/stdin',path], input=key)
            signed = folder/'test.slot'
            signed.write_bytes(boot.slot_record(app, header, signature))
            self.selector(folder, fixtures=[signed])
            self.selector(folder, ['-DK1_OWNER_KEY'], [signed])
