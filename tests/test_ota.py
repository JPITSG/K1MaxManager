"""Device-free end-to-end Phase 5 tests with a temporary RSA provider."""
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
import patch_radio


def issue(sign, image, version, base):
    header = boot.slot_header(image, version, base)
    ticket = sign(header)
    pages = b''.join(boot.digest(image[i:i+1024]) for i in range(0,len(image),1024)).ljust(3072,b'\0')
    proof = b'K1PAGE5\0' + header[8:32] + boot.digest(ticket+pages)
    return ticket + pages + sign(proof)


@unittest.skipUnless(shutil.which("openssl"), "OpenSSL required for ephemeral provider")
class InstallTests(unittest.TestCase):
    def test_wireless_install(self):
        factory = ROOT/'dist/k1max_ansi_rgb.bin'
        import json
        manifest = ROOT/'dist/manifest.json'
        if manifest.exists() and 'wireless_setup' in json.loads(manifest.read_text()):
            factory = ROOT/'build/boot/setup/factory.bin'
        alternate = ROOT/'build/boot/alternate.slot'
        radio = ROOT/'dist'/patch_radio.OUTPUT_NAME
        if not (factory.exists() and alternate.exists() and radio.exists()):
            self.skipTest("Build both images first")
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            key = subprocess.check_output(['openssl','genrsa','2048'],stderr=subprocess.DEVNULL)
            pub = d/'owner.pem'
            pub.write_bytes(subprocess.check_output(['openssl','rsa','-pubout'],input=key,stderr=subprocess.DEVNULL))
            boot.public_key(pub,d)
            def sign(data):
                (d/'header').write_bytes(data)
                return data + subprocess.check_output(['openssl','dgst','-sha256','-sign','/dev/stdin',d/'header'], input=key)
            app = alternate.read_bytes()[1024:]
            version = boot.validate(factory.read_bytes()[:-16])
            if factory.name == 'factory.bin':
                self.assertEqual(boot.validate((ROOT/'dist/k1max_ansi_rgb.bin').read_bytes()[:-16]), version+1)
                boot.check_usb_version(app,"0.0.6")
                boot.check_usb_version(factory.read_bytes()[0x8000:-16],"0.0.5")
            (d/'app').write_bytes(app)
            (d/'modulus').write_bytes((d/'owner.bin').read_bytes()[:256][::-1])
            (d/'challenge').write_bytes(sign(b'K1 Max signing self-test'.ljust(64,b'\0')))
            (d/'ticket').write_bytes(issue(sign,app,version+1,version))
            (d/'second').write_bytes(issue(sign,app,version+2,version))
            import phase3_ticket
            import re
            source = phase3_ticket.PUBLIC_HEADER.read_text()
            def field(name):
                body = source.split(name+'[',1)[1].split('};',1)[0]
                return bytes(int(n, 16) for n in re.findall(r'0x[0-9a-f]+', body))
            (d/'previous').write_bytes((field('stage_manifest')+field('stage_signature')+radio.read_bytes()).ljust(131072,b'\xff'))
            core = ROOT/'updater/core'
            board = ROOT/'firmware/k1max_ansi_rgb'
            flags = ['-std=gnu11','-Wall','-Wextra','-Werror','-O1','-g']
            if os.environ.get('SANITIZE') == '1':
                flags += ['-fsanitize=address,undefined','-fno-omit-frame-pointer']
            subprocess.run([os.environ.get('CC','cc'),*flags,'-I',core,'-I',board/'app',ROOT/'tests/ota.c',
                            board/'app/ota.c',board/'app/radio_install.c',board/'boot/choose.c',core/'k1_image.c',core/'k1_owner.c',core/'k1_ota.c',
                            '-o',d/'test'],check=True)
            subprocess.run([d/'test',factory,d/'app',d/'modulus',d/'challenge',d/'ticket',d/'previous',
                            d/'enrolled',d/'result',d/'second'],check=True)
            enrolled = (d/'enrolled').read_bytes()[:-16]
            self.assertEqual(boot.validate(enrolled),version)
            self.assertEqual(enrolled[boot.KEY:boot.KEY+516],(d/'owner.bin').read_bytes())
            self.assertEqual(enrolled[0x4000:],factory.read_bytes()[0x4000:-16])
            self.assertEqual(enrolled[0x3f58:0x3f78],boot.digest((d/'modulus').read_bytes()))
            result = (d/'result').read_bytes()
            self.assertEqual(result[1024:1024+len(app)],app)
            import test_boot_arm as arm
            if arm.uc:
                cpu = arm.ArmResetTests()
                cpu.factory = enrolled
                cpu.reset(arm.B,result)
                trial = result[:324] + b'\xff\xff' + result[326:]
                cpu.reset(arm.B,trial,confirm=True)
                cpu.reset(arm.A,result[:64]+bytes([result[64]^1])+result[65:])
