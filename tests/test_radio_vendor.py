"""Execute vendor LED, SPI-read, ACK and duplicate handling from the pinned image.

Peripheral transfers and the HID FIFO boundary are modeled. The notification,
read cleanup and command-dispatch instructions themselves are not stubbed.
"""
import unittest
from test_radio_patch import ROOT, TC32, radio
import radio_sleep as sleep


class VendorRadioTests(unittest.TestCase):
    def cpu(self):
        path = ROOT / "dist" / radio.OUTPUT_NAME
        if not path.exists():
            self.skipTest("Build the radio image to execute the vendor instructions")
        image = path.read_bytes()
        self.assertEqual(radio.sha256(image), radio.OUTPUT_SHA256)
        cpu = TC32(image, 43200, radio.MARKER)
        for start, count in ((0x843000, 0x9000), (0x800000, 0x800)):
            cpu.ram.update({address: 0 for address in range(start, start + count)})
        cpu.write(0x8441EC, 0x847C00, 4)  # Authoritative status registers.
        cpu.write(0x844148, 0x847F00, 4)  # SPI TX copy.
        cpu.write(0x8441F0, 0x847F0A, 4)  # Framed reply after status bytes.
        cpu.ram[0x847C00] = 0xAA
        cpu.ram[0x844528] = 0xFF  # Previous host LED value.
        cpu.ram[sleep.PHASE] = 2
        cpu.ram[sleep.GPIO_IN] = 6
        cpu.ram[sleep.GPIO_OUT] = 4
        cpu.ram[sleep.IRQ_EN] = 1
        cpu.write(0x800740, 1000, 4)
        cpu.external[0xBC04] = lambda c: c.r.__setitem__(0, 0)  # Host index.
        return cpu

    def call(self, cpu, entry, args=()):
        cpu.r[:len(args)] = args
        cpu.r[14] = TC32.RETURN
        stack = cpu.r[13]
        cpu.run(entry, {TC32.RETURN})
        self.assertEqual(cpu.r[13], stack)
        return cpu.r[0]

    def led_notification(self, cpu, leds):
        cpu.ram[0x84460C] = leds
        self.call(cpu, 0xA6C4, (leds,))
        self.assertEqual(cpu.ram[0x847C01] & 2, 2)
        self.assertEqual(cpu.ram[0x847C04] & 31, leds)
        self.assertEqual(cpu.ram[0x8441F5], 2)
        self.assertFalse(cpu.ram[sleep.GPIO_OUT] & 4)

    def test_caps_read_then_next_report_is_ready(self):
        for leds in (0, 2):
            cpu = self.cpu()
            self.led_notification(cpu, leds)
            self.call(cpu, 0xE90)  # Actual vendor ISR after MCU reads status.
            self.assertTrue(cpu.ram[sleep.GPIO_OUT] & 4)
            self.assertEqual(cpu.ram[0x8441F5], 2)
            self.assertEqual(cpu.ram[0x847C01] & 2, 2)
            before = cpu.read(0x847F00, 64)
            cpu.ram[sleep.GPIO_IN] &= ~2  # CS low for immediate typing.
            self.call(cpu, radio.SLEEP_LABELS['ready'])
            self.assertFalse(cpu.ram[sleep.GPIO_OUT] & 4)
            self.assertEqual(cpu.ram[sleep.OWN_READY], 0)
            self.assertEqual(cpu.read(0x847F00, 64), before)
            self.assertEqual(cpu.read(0x800740, 4), 1000)  # No retry timer wait.

    def test_vendor_status_retry_is_300_ms(self):
        cpu = self.cpu()
        self.led_notification(cpu, 2)
        self.call(cpu, 0xE90)
        for elapsed, ready in ((4800000, False), (4800001, True)):
            cpu.write(0x800740, 1001 + elapsed, 4)
            self.call(cpu, 0xA7E8)
            self.assertEqual(not bool(cpu.ram[sleep.GPIO_OUT] & 4), ready)

    def test_led_notification_can_replay_previous_ack(self):
        cpu = self.cpu()
        self.call(cpu, 0xA1EC, (42, 0x11, 0))  # Actual ACK builder.
        self.assertEqual(cpu.read(0x847F10, 3), int.from_bytes(bytes((42, 0x11, 0)), 'little'))
        ack = cpu.read(0x847F0A, 12)
        self.call(cpu, 0xE90)
        self.led_notification(cpu, 2)
        # Status copying preserves the old framed ACK after the first 10 bytes.
        self.assertEqual(cpu.read(0x847F0A, 12), ack)

    def test_rejected_report_requires_new_sequence(self):
        cpu = self.cpu()
        attempts, replies = [], []
        def enqueue(c):
            attempts.append(c.r[0])
            c.r[0] = 3 if len(attempts) == 1 else 0  # First report: FIFO full.
        cpu.external[0xAFC0] = enqueue
        cpu.external[0xA1EC] = lambda c: replies.append(tuple(c.r[:3]))
        cpu.ram[0x847B00] = 0x11
        for sequence in (42, 42, 43):
            self.call(cpu, 0xA2A4, (sequence, 1, 0x847B00, 9))
        self.assertEqual(replies, [(42, 0x11, 3), (42, 0x11, 0), (43, 0x11, 0)])
        self.assertEqual(attempts, [42, 43])  # The duplicate was never enqueued.


if __name__ == '__main__':
    unittest.main()
