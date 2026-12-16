"""Optional device-free Cortex-M4 reset tests on the actual release binary."""
from pathlib import Path
import re
import struct
import subprocess
import unittest

try:
    import unicorn as uc
    from unicorn import arm_const as arm
except ImportError:
    uc = None

ROOT = Path(__file__).resolve().parents[1]
BASE, A, B, ROM = 0x08000000, 0x08008000, 0x08020400, 0x1FFF0000
FLASH_CR, FLASH_SR, KEYR = 0x40023C10, 0x40023C0C, 0x40023C04
WATCHDOG, VTOR, FLAG = 0x40003000, 0xE000ED08, 0x2000FFFC
ATTEMPT = 0x08020000 + 324


@unittest.skipIf(uc is None, "Install unicorn for optional ARM instruction coverage")
class ArmResetTests(unittest.TestCase):
    def setUp(self):
        image = ROOT/'dist/k1max_ansi_rgb.bin'
        alternate = ROOT/'build/boot/alternate.slot'
        if not image.exists() or not alternate.exists():
            self.skipTest("Run ./build.sh first")
        self.factory = image.read_bytes()[:-16]
        self.secondary = alternate.read_bytes()

    def reset(self, expected, slot=b'', *, request=False, bad_app=False, bad_policy=False, capacity=256, fail=False, confirm=False):
        cpu = uc.Uc(uc.UC_ARCH_ARM, uc.UC_MODE_THUMB | uc.UC_MODE_MCLASS)
        cpu.ctl_set_cpu_model(arm.UC_CPU_ARM_CORTEX_M4)
        cpu.mem_map(BASE, 0x40000)
        cpu.mem_map(0x20000000, 0x10000)
        cpu.mem_map(0x40000000, 0x30000)
        cpu.mem_map(0xE000E000, 0x2000)
        cpu.mem_map(ROM, 0x8000)
        cpu.mem_write(BASE, self.factory)
        cpu.mem_write(BASE+0x4000, b'Z'*0x4000)
        cpu.mem_write(BASE+0x20000, slot.ljust(0x20000, b'\xff'))
        cpu.mem_write(ROM, struct.pack('<II', 0x20001000, ROM+0x101))
        cpu.mem_write(0x1FFF7A22, struct.pack('<H', capacity))
        if request:
            cpu.mem_write(FLAG, struct.pack('<I', 0xDEADBEEF))
        if bad_app:
            cpu.mem_write(A+512, b'\x39')
        if bad_policy:
            cpu.mem_write(BASE+0x3F00, b'X')

        # Peripheral boundaries only. The loader itself validates both images,
        # selects a slot, marks a trial and performs the actual MSP/VTOR handoff.
        registers = {FLASH_CR: 1 << 31, FLASH_SR: 0}
        keys, watchdog, writes = [], [], []
        def read_reg(cpu, access, addr, size, value, ctx):
            if addr in registers:
                cpu.mem_write(addr, struct.pack('<I', registers[addr]))

        def write_reg(cpu, access, addr, size, value, ctx):
            if addr == KEYR:
                keys.append(value)
                if keys == [0x45670123, 0xCDEF89AB] and not fail:
                    registers[FLASH_CR] = 0
            elif addr == FLASH_CR:
                self.assertIn(value, (1, 1 << 31))
                registers[FLASH_CR] = value
            elif addr == WATCHDOG:
                watchdog.append(value)

        def program(cpu, access, addr, size, value, ctx):
            self.assertEqual(registers[FLASH_CR], 1)
            writes.append((addr, size, value))

        cpu.hook_add(uc.UC_HOOK_MEM_READ, read_reg, begin=FLASH_SR, end=FLASH_CR)
        cpu.hook_add(uc.UC_HOOK_MEM_WRITE, write_reg, begin=WATCHDOG, end=FLASH_CR)
        cpu.hook_add(uc.UC_HOOK_MEM_WRITE, program, begin=BASE, end=BASE+0x3FFFF)
        sp, entry = struct.unpack('<II', cpu.mem_read(BASE, 8))
        dest_sp, dest = struct.unpack('<II', cpu.mem_read(expected, 8))
        cpu.reg_write(arm.UC_ARM_REG_MSP, sp)
        cpu.emu_start(entry, dest & ~1, count=30000000)
        self.assertEqual(cpu.reg_read(arm.UC_ARM_REG_PC), dest & ~1)
        self.assertEqual(cpu.reg_read(arm.UC_ARM_REG_MSP), dest_sp)
        self.assertEqual(int.from_bytes(cpu.mem_read(VTOR, 4), 'little'), expected)
        self.assertEqual(cpu.mem_read(BASE+0x4000, 0x4000), b'Z'*0x4000)
        trial = expected == B and slot[324] == 255
        self.assertEqual(writes, [(ATTEMPT, 1, 0)] if trial else [])
        self.assertEqual(watchdog, [0xCCCC, 0x5555, 0xAAAA] if trial else [])
        self.assertEqual(registers[FLASH_CR], 1 << 31)
        if expected == ROM:
            self.assertEqual(int.from_bytes(cpu.mem_read(0x40013800, 4), 'little'), 1)
            self.assertEqual(cpu.mem_read(FLAG, 4), bytes(4))
        if confirm:
            self.assertTrue(trial)
            # Run the real secondary app's confirmation function at the
            # boundary where the main loop has completed its startup interval.
            symbols = subprocess.check_output(['nm', ROOT/'build/boot/alternate.elf'], text=True)
            # GCC may give this static function a private name when LTO
            # partitions the application. Require exactly one text symbol.
            entries = re.findall(r'^([0-9a-fA-F]+) [tT] k1_confirm_startup(?:\.lto_priv\.\d+)?$', symbols, re.M)
            self.assertEqual(len(entries), 1)
            func = int(entries[0], 16)
            keys.clear()
            writes.clear()
            def system_reset(cpu, access, addr, size, value, ctx):
                if value & 4:
                    cpu.emu_stop()
            cpu.hook_add(uc.UC_HOOK_MEM_WRITE, system_reset, begin=0xE000ED0C, end=0xE000ED0C)
            cpu.emu_start(func | 1, 0, count=100000)
            self.assertEqual(writes, [(ATTEMPT+1, 1, 0)])
            self.assertEqual(registers[FLASH_CR], 1 << 31)
            self.assertTrue(int.from_bytes(cpu.mem_read(0xE000ED0C,4), 'little') & 4)
        return bytes(cpu.mem_read(BASE+0x20000, len(slot)))

    def test_reset_and_recovery(self):
        self.reset(A)
        import json
        manifest = json.loads((ROOT/'dist/manifest.json').read_text())
        radio = ROOT/'dist'/manifest['radio_requirement']['firmware']
        source = (ROOT/'firmware/k1max_ansi_rgb/app/stage_release.h').read_text()
        def field(name):
            body = source.split(name+'[',1)[1].split('};',1)[0]
            return bytes(int(n, 16) for n in re.findall(r'0x[0-9a-f]+', body))
        if radio.exists():
            self.reset(A, field('stage_manifest') + field('stage_signature') + radio.read_bytes())
        self.reset(A, self.secondary, capacity=128)
        self.reset(A, self.secondary, fail=True)
        self.reset(ROM, self.secondary, request=True)
        self.reset(ROM, bad_app=True)
        self.reset(ROM, bad_policy=True)

    def test_trial_and_revert(self):
        attempted = self.reset(B, self.secondary)
        self.reset(A, attempted)
        confirmed = self.reset(B, self.secondary, confirm=True)
        self.reset(B, confirmed)
        self.reset(A, confirmed[:-11])
        self.reset(B, confirmed, bad_app=True)
