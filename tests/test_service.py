"""Service protocol and packaging. Does not register a service or use a device."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'scripts'))
import build_updater
import deploy_manager


class LightingTests(unittest.TestCase):
    def test_solar_schedule(self):
        with tempfile.TemporaryDirectory() as tmp:
            flags=['-O1','-g','-Wall','-Wextra','-Werror']
            if os.environ.get('SANITIZE')=='1':
                flags+=['-fsanitize=address,undefined','-fno-omit-frame-pointer']
            binary=Path(tmp)/'schedule'
            subprocess.run([os.environ.get('CXX','c++'),'-std=c++17',*flags,'-I',ROOT/'updater/service',
                            ROOT/'tests/lighting_schedule.cpp','-o',binary],check=True)
            subprocess.run([binary],check=True)

    def test_device_check(self):
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp)
            src=ROOT/'firmware/k1max_ansi_rgb/app'
            flags=['-O1','-g','-Wall','-Wextra','-Werror']
            if os.environ.get('SANITIZE')=='1':
                flags+=['-fsanitize=address,undefined','-fno-omit-frame-pointer']
            objects=[]
            for unit in (ROOT/'tests/lighting_device.c',src/'ota.c',src/'radio_install.c',src/'solar.c',
                         ROOT/'updater/core/k1_solar.c'):
                obj=d/(unit.stem+'.o')
                subprocess.run([os.environ.get('CC','cc'),'-std=gnu11',*flags,'-I',src,'-c',unit,'-o',obj],check=True)
                objects.append(obj)
            subprocess.run([os.environ.get('CXX','c++'),'-std=c++17',*flags,'-I',ROOT/'updater/service',
                            ROOT/'tests/lighting_probe.cpp',*objects,'-o',d/'probe'],check=True)
            subprocess.run([d/'probe'],check=True)

    def test_windows_service(self):
        try:
            prefix=build_updater.find_toolchain()
        except RuntimeError:
            self.skipTest("MinGW-w64 not installed")
        with tempfile.TemporaryDirectory() as tmp:
            exe=build_updater.build_service(prefix,Path(tmp))
            self.assertTrue(exe.startswith(b'MZ'))
            self.assertIn(b'StartServiceCtrlDispatcherW',exe)
            self.assertIn(b'BluetoothGATTGetCharacteristicValue',exe)
            self.assertIn(b'BluetoothGATTSetCharacteristicValue',exe)
            self.assertIn(build_updater.service_version().encode('utf-16le'),exe)
            for api in (b'CreateServiceW',b'NCryptSignHash',b'WinUsb_Initialize',b'CLEAR-K1',
                        b'RegSetValueExW',b'WritePrivateProfileStringW'):
                self.assertNotIn(api,exe)

    def test_private_deployment_target(self):
        self.assertEqual(build_updater.EXE_NAME,'K1MaxManager.exe')
        with tempfile.TemporaryDirectory() as tmp:
            path=Path(tmp)/'deploy.json'
            path.write_text(json.dumps({'target':'keyboard-build.invalid'}))
            self.assertEqual(deploy_manager.target_config(path),('keyboard-build.invalid','22'))
            for target,port in (('-bad',22),('host:other',22),('host',0),('host',65536),('host',True)):
                path.write_text(json.dumps({'target':target,'port':port}))
                with self.assertRaises(ValueError):
                    deploy_manager.target_config(path)
