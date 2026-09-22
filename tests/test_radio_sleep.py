"""Execute the emitted suspend code with modeled vendor/peripheral boundaries."""
import struct
import unittest
from test_radio_patch import TC32, instruction_fixture, radio
import radio_sleep as sleep


class SleepTests(unittest.TestCase):
    sleep_code = radio.SLEEP_CODE
    sleep_labels = radio.SLEEP_LABELS
    idle_mask = 3

    def cpu(self, phase=2):
        code = instruction_fixture()
        code[radio.EXTENSION+32:] = self.sleep_code
        cpu = TC32(code, 43200, radio.MARKER)
        for start, count in ((0x844000, 0x6000), (0x800000, 0x800)):
            cpu.ram.update({address: 0 for address in range(start, start+count)})
        cpu.ram[sleep.PHASE] = phase
        cpu.ram[sleep.IRQ_EN] = 1
        cpu.ram[sleep.GPIO_IN] = 6
        cpu.ram[sleep.GPIO_OUT] = 4
        cpu.ram[0x84462C] = 5
        cpu.write(0x844148, 0x847F00, 4)
        cpu.calls, cpu.sleep_calls, cpu.reply, cpu.vendor_command = [], [], None, None
        cpu.activity, cpu.mask, cpu.latency = 0, 0, 0xFFFF
        def boundary(address, function):
            def invoke(c):
                c.calls.append(address)
                result = function(c)
                c.r[0] = 0 if result is None else result
                c.r[1:4] = [0x11111111, 0x22222222, 0x33333333]
            cpu.external[address] = invoke
        def tx_idle(c):
            ptr = c.read(0x8441EC, 4)
            return int(not (ptr and c.read(ptr+1, 1)) and not c.read(0x8441F5, 1))
        boundary(0x14E4, tx_idle)
        boundary(0xA968, lambda c: c.activity)
        boundary(0xE90, lambda c: None)
        def policy(c):
            c.mask = 0  # Active path in vendor CF2C.
            if c.r[0]: c.ram[0x84471C] = 0
        boundary(0xCF2C, policy)
        boundary(0x11C68, lambda c: setattr(c, 'latency', c.r[0]))
        boundary(0x11C80, lambda c: setattr(c, 'mask', c.r[0]))
        boundary(0xEBB4, lambda c: setattr(c, 'pad_wake', tuple(c.r[:3])))
        boundary(0x11C5C, lambda c: setattr(c, 'wake_source', c.r[0]))
        boundary(0x15CC, lambda c: setattr(c, 'legacy_enter', tuple(c.r[:3])))
        boundary(0x9AEC, lambda c: setattr(c, 'vendor_command', tuple(c.r[:4])))
        def reply(c):
            length = c.read(c.r[13], 4)
            c.reply = tuple(c.r[:3]) + (bytes(c.read(c.r[3]+i, 1) for i in range(length)),)
        boundary(0xA214, reply)
        def suspend(c):
            c.sleep_calls.append((tuple(c.r[:4]), c.read(sleep.IRQ_EN, 1)))
            return 8
        boundary(0x3BA8, suspend)
        return cpu

    def run_code(self, cpu, name, args=()):
        cpu.r[:len(args)] = args
        cpu.r[4:13] = [0x44000000+i for i in range(9)]
        saved, stack = cpu.r[4:13].copy(), cpu.r[13]
        cpu.run(self.sleep_labels[name], {TC32.RETURN})
        self.assertEqual(cpu.r[4:13], saved)
        self.assertEqual(cpu.r[13], stack)
        return cpu.r[0]

    def test_active_suspend_and_idle_latency(self):
        for idle in (0, 1):
            cpu = self.cpu(); cpu.ram[0x84471C] = idle
            self.run_code(cpu, 'policy', (0,))
            self.assertEqual((cpu.mask, cpu.latency), (self.idle_mask if idle else 3, 30 if idle else 0))
        cpu = self.cpu(); cpu.ram[0x84471C] = 1
        self.run_code(cpu, 'policy', (1,))
        self.assertEqual((cpu.mask, cpu.latency), (3, 0))
        # Original routine is always called; no new policy for older MCU/2.4G.
        for phase, state in ((0, 5), (1, 5), (2, 2), (2, 4)):
            cpu = self.cpu(phase); cpu.ram[0x84462C] = state
            self.run_code(cpu, 'policy', (0,))
            self.assertEqual(cpu.mask, 0)
            self.assertEqual(cpu.calls, [0xCF2C])

    def test_busy_guards_and_transition_rollover(self):
        conditions = [(sleep.GPIO_IN, 0, 1), (sleep.GPIO_OUT, 0, 1), (0x8000E4, 1, 1),
                      (0x8000E4, 2, 1), (0x8441F5, 1, 1), (0x8496FA, 1, 1),
                      (0x84452C, 1, 4), (0x844714, 1, 4), (0x849788, 1, 4)]
        conditions += [(0x84414C+i, 1, 1) for i in range(4, 10)]
        for address, value, size in conditions:
            cpu = self.cpu(); cpu.write(address, value, size)
            self.run_code(cpu, 'policy', (0,)); self.assertEqual(cpu.mask, 0, hex(address))
        cpu = self.cpu(); cpu.write(0x8441EC, 0x844160, 4); cpu.ram[0x844161] = 0x80
        self.run_code(cpu, 'policy', (0,)); self.assertEqual(cpu.mask, 0)
        for elapsed, cleared in ((799999, False), (800000, False), (800001, True)):
            cpu = self.cpu(); start = 0xFFFFFF00
            cpu.write(0x844610, start, 4); cpu.write(0x800740, (start+elapsed)&0xFFFFFFFF, 4)
            self.run_code(cpu, 'policy', (0,))
            self.assertEqual(cpu.mask, 0)
            self.assertEqual(cpu.read(0x844610, 4), 0 if cleared else start)

    def test_ready_and_real_notifications(self):
        for phase in (0, 1, 2):
            cpu = self.cpu(phase); cpu.ram[sleep.GPIO_IN] = 4
            self.run_code(cpu, 'ready')
            self.assertEqual(cpu.read(sleep.GPIO_OUT, 1), 0 if phase else 4)
            self.assertEqual(cpu.read(sleep.OWN_READY, 1), int(bool(phase)))
            self.assertEqual(cpu.read(sleep.IRQ_EN, 1), 1)
            if phase: self.assertEqual(cpu.read(0x847F00, 64), 0)
        cpu = self.cpu(); cpu.ram[sleep.OWN_READY] = 1; cpu.ram[sleep.GPIO_OUT] = 0
        self.run_code(cpu, 'ready')
        self.assertEqual(cpu.read(sleep.GPIO_OUT, 1), 4)
        for helper in ('ready', 'spi_irq'):
            cpu = self.cpu(); cpu.ram[sleep.OWN_READY] = 1; cpu.ram[sleep.GPIO_OUT] = 0
            cpu.ram[0x8441F5] = 1
            self.run_code(cpu, helper)
            self.assertEqual(cpu.read(sleep.GPIO_OUT, 1), 0)  # Never clear real data.
            self.assertEqual(cpu.read(sleep.OWN_READY, 1), 0)
        cpu = self.cpu(); cpu.ram[sleep.OWN_READY] = 1; cpu.ram[sleep.GPIO_OUT] = 0
        self.run_code(cpu, 'spi_irq'); self.assertEqual(cpu.read(sleep.GPIO_OUT, 1), 4)

    def test_ready_after_reading_retained_status(self):
        # Reading a vendor LED/interval notification raises INT before its
        # repeat counter expires. Pending status does not imply INT is low.
        for pending in ('status', 'repeat'):
            for selected in (False, True):
                cpu = self.cpu()
                cpu.ram[sleep.GPIO_IN] = 4 if selected else 6
                if pending == 'status':
                    cpu.write(0x8441EC, 0x844160, 4)
                    cpu.ram[0x844161] = 2
                else:
                    cpu.ram[0x8441F5] = 2
                cpu.write(0x847F00, int.from_bytes(bytes(range(64)), 'little'), 64)
                before = cpu.read(0x847F00, 64)
                self.run_code(cpu, 'ready')
                self.assertEqual(cpu.read(sleep.GPIO_OUT, 1), 0 if selected else 4)
                self.assertEqual(cpu.read(sleep.OWN_READY, 1), 0)
                self.assertEqual(cpu.read(0x847F00, 64), before)

    def test_new_activity_precedes_controller_sleep(self):
        cpu = self.cpu(); cpu.activity = 1; cpu.mask = 3; cpu.latency = 30
        result = self.run_code(cpu, 'activity')
        self.assertEqual((result, cpu.mask, cpu.latency), (1, 0, 0))
        cpu = self.cpu(0); cpu.activity = 7
        self.assertEqual(self.run_code(cpu, 'activity'), 7)
        self.assertNotIn(0x11C68, cpu.calls)

    def test_entry_and_final_gate(self):
        for phase in (0, 1, 2):
            cpu = self.cpu(phase); self.run_code(cpu, 'suspend_enter', (14, 7, 9))
            if phase:
                self.assertEqual(cpu.pad_wake, (0x202, 0, 1))
                self.assertEqual(cpu.wake_source, 16)
            else: self.assertEqual(cpu.legacy_enter, (14, 7, 9))
            for irq in (0, 1):
                cpu = self.cpu(phase); cpu.ram[sleep.IRQ_EN] = irq
                args = (0, 80, 0x12345678, 0x1FC1)
                self.assertEqual(self.run_code(cpu, 'sleep_gate', args), 8)
                self.assertEqual(cpu.sleep_calls, [(args, 0)])
                self.assertEqual(cpu.read(sleep.IRQ_EN, 1), irq)
        for address, value in ((sleep.GPIO_IN, 0), (0x8000E4, 1), (0x844150, 1), (sleep.GPIO_OUT, 0)):
            cpu = self.cpu(); cpu.ram[address] = value
            self.assertEqual(self.run_code(cpu, 'sleep_gate', (0, 80, 123, 0x1FC1)), 0)
            self.assertFalse(cpu.sleep_calls)
            self.assertEqual(cpu.read(sleep.IRQ_EN, 1), 1)

    def command(self, phase, request, sn=42):
        cpu = self.cpu(phase); ptr = 0x844300
        for i, value in enumerate(request): cpu.ram[ptr+i] = value
        self.run_code(cpu, 'command', (sn, 1, ptr, len(request)))
        return cpu

    def test_two_stage_negotiation_and_malformed_commands(self):
        for before, request, after, ack in ((0, 1, 1, True), (0, 2, 0, False),
                                           (1, 2, 2, True), (2, 1, 2, True), (2, 2, 2, True),
                                           (2, 0, 0, True), (0, 3, 0, False)):
            cpu = self.command(before, bytes([0x4C])+b'K1PM'+bytes([request]))
            self.assertEqual(cpu.read(sleep.PHASE, 1), after)
            self.assertEqual(cpu.reply, (42, 0x4C, 0, b'K1PM'+bytes([request])) if ack else None)
        for index in range(1, 5):
            request = bytearray(b'\x4cK1PM\x02'); request[index] ^= 1
            cpu = self.command(1, request)
            self.assertIsNone(cpu.reply); self.assertEqual(cpu.read(sleep.PHASE, 1), 1)
        for request in (b'\x41'+bytes(22), b'\x40', b'\x4cK1PM\x02x', b'\x4cK1PM'):
            cpu = self.command(0, request)
            self.assertEqual(cpu.vendor_command, (42, 1, 0x844300, len(request)))
            self.assertIsNone(cpu.reply)

    def test_patch_sites_and_bss_padding(self):
        path = radio.ROOT/'dist'/radio.OUTPUT_NAME
        if not path.exists(): self.skipTest('Build the radio image first')
        data = path.read_bytes()
        self.assertEqual(struct.unpack_from('<I', data, 0x140)[0], sleep.PHASE)
        self.assertEqual(data[0xF0:0xFA], bytes.fromhex('910202ca085004b1fa87'))
        # The last vendor object is written as a byte; phase/READY occupy only
        # padding before the existing next-symbol references, which stay intact.
        self.assertEqual(data[0xF04C:0xF04E], bytes.fromhex('1a40'))
        for offset in (0x1631C, 0x169DC):
            self.assertEqual(struct.unpack_from('<I', data, offset)[0], sleep.PHASE+3)
