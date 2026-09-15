"""Exercise emitted retention instructions across modeled loss of upper SRAM."""
import unittest
from test_radio_patch import TC32, radio
import test_radio_sleep
import radio_retention as retention
import radio_sleep as sleep

# Research-only: shipping builds must not install these startup/sleep hooks.
EXPERIMENTAL_CODE, _, EXPERIMENTAL_LABELS = sleep.build(radio.EXTENSION+32, experimental_retention=True)


def fixture():
    helper = test_radio_sleep.SleepTests()
    helper.sleep_code = EXPERIMENTAL_CODE
    helper.sleep_labels = EXPERIMENTAL_LABELS
    return helper


class RetentionTests(unittest.TestCase):
    def cpu(self):
        cpu = fixture().cpu()
        cpu.ram[0x84471C] = 1
        cpu.analog = {address: (address ^ 0x5A) for address in retention.ANALOG_REGS}
        cpu.recovery_order = []
        def read_analog(c):
            c.r[0] = c.analog[c.r[0]]
            c.r[1:4] = [0x11111111, 0x22222222, 0x33333333]
        def write_analog(c):
            c.analog[c.r[0]] = c.r[1]
            c.r[:4] = [0, 0x11111111, 0x22222222, 0x33333333]
        cpu.external[0x1858] = read_analog
        cpu.external[0x1898] = write_analog
        def wake(c):
            c.write(0x849C68, c.wake_status, 4)
        cpu.external[0x1E70] = wake
        def adc(c):
            self.assertEqual(c.read(retention.ADC_RESTORE, 4), 1)
            self.assertEqual(c.read(sleep.IRQ_EN, 1), 0)
            c.recovery_order.append('adc')
            c.write(retention.ADC_RESTORE, 0, 4)  # Independently test real tail below.
        cpu.external[0xB90C] = adc
        def ll(c):
            self.assertEqual(c.read(sleep.IRQ_EN, 1), 0)
            c.recovery_order.append('link')
        cpu.external[0x3BAC] = ll
        def reset(c):
            raise RuntimeError('normal reset')
        cpu.external[0x1DBC] = reset
        return cpu

    def run_code(self, cpu, name, args=()):
        cpu.r[14] = TC32.RETURN
        return fixture().run_code(cpu, name, args)

    def snapshot(self, cpu):
        cpu.ram[sleep.IRQ_EN] = 0
        self.assertEqual(self.run_code(cpu, 'retention_save'), 1)
        self.assertEqual(cpu.read(retention.STATE, 4), retention.COOKIE)

    def test_complete_upper_ram_recovery_and_peripherals(self):
        cpu = self.cpu()
        for address in range(retention.UPPER_START, retention.UPPER_END):
            cpu.ram[address] = (address * 37 + 91) & 255
        cpu.ram[sleep.PHASE] = 2
        cpu.ram[sleep.OWN_READY] = 0
        cpu.ram[0x8496FA] = 0
        cpu.write(0x849788, 0, 4)
        for i, address in enumerate(retention.REGS):
            cpu.ram[address] = (i * 7 + 19) & 255
        cpu.ram[sleep.GPIO_OUT] |= 4
        expected_upper = bytes(cpu.ram[i] for i in range(retention.UPPER_START, retention.UPPER_END))
        expected_regs = {i: cpu.ram[i] for i in retention.REGS}
        expected_analog = cpu.analog.copy()
        expected_lower = {i: cpu.ram[i] for i in range(0x844000, retention.STATE)}
        expected_spi = {i: cpu.ram[i] for i in range(0x847A00, 0x848000)}
        self.snapshot(cpu)
        for address in range(0x848000, 0x84A000): cpu.ram[address] = 0xA5
        for address in retention.REGS: cpu.ram[address] = 0
        cpu.analog = {i: 0 for i in expected_analog}
        cpu.wake_status = 0x00000201  # Retention flag and fresh TIMER wake status.
        cpu.ram[sleep.IRQ_EN] = 0
        self.run_code(cpu, 'retention_boot')
        actual = bytearray(cpu.ram[i] for i in range(retention.UPPER_START, retention.UPPER_END))
        index = 0x849C68 - retention.UPPER_START
        self.assertEqual(actual[index:index+4], cpu.wake_status.to_bytes(4, 'little'))
        actual[index:index+4] = expected_upper[index:index+4]
        self.assertEqual(actual, expected_upper)
        self.run_code(cpu, 'retention_recover')
        self.assertEqual(cpu.recovery_order, ['adc', 'link'])
        self.assertEqual({i: cpu.ram[i] for i in retention.REGS}, expected_regs)
        self.assertEqual(cpu.analog, expected_analog)
        self.assertEqual({i: cpu.ram[i] for i in expected_lower}, expected_lower)
        self.assertEqual({i: cpu.ram[i] for i in expected_spi}, expected_spi)
        self.assertEqual(cpu.read(retention.STATE, 4), 0)
        self.assertEqual(cpu.read(sleep.PHASE, 1), 2)

    def test_cold_boot_does_not_restore_stale_snapshot(self):
        cpu = self.cpu(); self.snapshot(cpu)
        cpu.write(retention.UPPER_START, 0x12345678, 4)
        cpu.write(retention.ADC_RESTORE, 1, 4)
        cpu.wake_status = 0
        self.run_code(cpu, 'retention_boot')
        self.assertEqual(cpu.read(retention.UPPER_START, 4), 0x12345678)
        self.assertEqual(cpu.read(retention.STATE, 8), 0)
        for cookie in (0, retention.COOKIE ^ 1, 0xFFFFFFFF):
            cpu = self.cpu(); cpu.wake_status = 1; cpu.write(retention.STATE, cookie, 4)
            with self.assertRaisesRegex(RuntimeError, 'normal reset'):
                self.run_code(cpu, 'retention_boot')

    def test_final_gate_races_and_returned_sleep(self):
        for address, value in ((sleep.PHASE, 1), (0x84462C, 2), (0x84471C, 0), (0x844087, 1)):
            cpu = self.cpu(); cpu.ram[address] = value
            self.assertEqual(self.run_code(cpu, 'retention_save'), 0)
            self.assertEqual(cpu.read(retention.STATE, 4), 0)
        for address, size in ((0x8496FA, 1), (0x84452C, 4), (0x844714, 4), (0x849788, 4)):
            cpu = self.cpu(); cpu.write(address, 1, size)
            self.assertEqual(self.run_code(cpu, 'sleep_gate', (7, 80, 123, 0x1FC1)), 0)
            self.assertEqual(cpu.sleep_calls, [])
        cpu = self.cpu()
        original_read = cpu.external[0x1858]
        def incoming(c):
            original_read(c); c.ram[sleep.GPIO_IN] &= ~2
        cpu.external[0x1858] = incoming
        self.assertEqual(self.run_code(cpu, 'sleep_gate', (7, 80, 0x12345678, 0x1FC1)), 0)
        self.assertEqual(cpu.sleep_calls, [])
        self.assertEqual(cpu.read(retention.STATE, 4), 0)
        self.assertEqual(cpu.read(sleep.IRQ_EN, 1), 1)
        cpu = self.cpu()
        self.assertEqual(self.run_code(cpu, 'sleep_gate', (7, 80, 0x12345678, 0x1FC1)), 8)
        self.assertEqual(cpu.sleep_calls, [((7, 80, 0x12345678, 0x1FC1), 0)])
        self.assertEqual(cpu.read(retention.STATE, 4), 0)

    def test_adc_tail_preserves_filter_and_normal_initialization(self):
        for restoring in (0, 1):
            cpu = self.cpu(); cpu.write(retention.ADC_RESTORE, restoring, 4)
            stack = cpu.r[13]
            cpu.write(stack, 0x1234, 4); cpu.write(stack+4, 0x5678, 4)
            cpu.write(stack+8, TC32.RETURN, 4)
            cpu.r[14] = 0xB9CE
            saved_r4 = cpu.r[4]
            before = {i: cpu.ram[i] for i in range(0x844544, 0x844568)}
            end = cpu.run(EXPERIMENTAL_LABELS['retention_adc_tail'], {TC32.RETURN, 0xB9CE})
            self.assertEqual(end, TC32.RETURN if restoring else 0xB9CE)
            self.assertEqual(cpu.r[13], stack + (12 if restoring else 0))
            self.assertEqual(cpu.r[4:6], [0x1234, 0x5678] if restoring else [saved_r4, 0x844544])
            self.assertEqual(cpu.r[3], 0)
            self.assertEqual(cpu.read(retention.ADC_RESTORE, 4), 0)
            self.assertEqual({i: cpu.ram[i] for i in before}, before)

    def test_maintenance_clocks_survive_repeated_wakes_and_wrap(self):
        for deep in (0, 1):
            cpu = self.cpu(); cpu.write(0x849C60, deep, 4)
            def battery_init(c): c.write(0x844560, 0, 4)
            cpu.external[0xBA18] = battery_init
            for timestamp in (0, 1, 0xFFFFFF00, 0x12340000):
                cpu.write(0x844560, timestamp, 4)
                self.run_code(cpu, 'retention_battery_init')
                self.assertEqual(cpu.read(0x844560, 4), timestamp if deep else 0)
                cpu.r[5] = 0x844118; cpu.r[3] = 0x1235
                cpu.write(cpu.r[13]+4, 0x844087, 4)
                cpu.write(0x844134, timestamp, 4)
                cpu.r[14] = TC32.RETURN
                cpu.run(EXPERIMENTAL_LABELS['retention_maintenance_init'], {TC32.RETURN})
                self.assertEqual(cpu.read(0x844134, 4), timestamp if deep else 0x1235)
                self.assertEqual(cpu.r[1], 0x844087)


if __name__ == '__main__': unittest.main()
