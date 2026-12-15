"""Signed BLE-to-SPI radio installation with real release images and mock peripherals."""
from pathlib import Path
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'scripts'))
import boot
import pack_radio
import patch_radio


@unittest.skipUnless(shutil.which('openssl'), 'OpenSSL required for ephemeral signing')
class RadioInstallTests(unittest.TestCase):
    def test_radio_install(self):
        radio=ROOT/'dist'/patch_radio.OUTPUT_NAME
        factory=ROOT/'dist/k1max_ansi_rgb.bin'
        alternate=ROOT/'build/boot/alternate.slot'
        if not (radio.exists() and factory.exists() and alternate.exists()):
            self.skipTest("Build both release images first")
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp)
            data=pack_radio.pack(radio.read_bytes())
            (d/'packed').write_bytes(data)
            key=subprocess.check_output(['openssl','genrsa','2048'],stderr=subprocess.DEVNULL)
            pub=d/'owner.pem'
            pub.write_bytes(subprocess.check_output(['openssl','rsa','-pubout'],input=key,stderr=subprocess.DEVNULL))
            boot.public_key(pub,d)
            def sign(header):
                (d/'header').write_bytes(header)
                return header+subprocess.check_output(['openssl','dgst','-sha256','-sign','/dev/stdin',d/'header'],input=key)
            for tag in ('install','test'):
                header=struct.pack('<8sHHIIIII32s',b'K1RAD6I' if tag=='install' else b'K1RAD6T',
                                   0x3434,0x0A10,0,len(data),32,31,1,boot.digest(data))
                packet=sign(header)+b''.join(boot.digest(data[i:i+1024]) for i in range(0,len(data),1024)).ljust(3072,b'\0')
                (d/tag).write_bytes(packet+sign(b'K1PAGE5\0'+header[8:32]+boot.digest(packet)))
            core=ROOT/'updater/core'
            app=ROOT/'firmware/k1max_ansi_rgb/app'
            flags=['-std=gnu11','-Wall','-Wextra','-Werror','-O1','-g']
            if os.environ.get('SANITIZE')=='1':
                flags+=['-fsanitize=address,undefined','-fno-omit-frame-pointer']
            subprocess.run([os.environ.get('CC','cc'),*flags,'-I',core,'-I',app,ROOT/'tests/radio_install.c',
                            app/'ota.c',app/'radio_install.c',core/'k1_ota.c',core/'k1_image.c','-o',d/'run'],check=True)
            subprocess.run([d/'run',factory,alternate,d/'packed',radio,d/'owner.bin',d/'install',d/'test'],check=True)
