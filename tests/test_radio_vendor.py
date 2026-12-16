"""Execute vendor LED, SPI-read, ACK and duplicate handling from the pinned image.

Peripheral transfers and the HID FIFO boundary are modeled. The notification,
read cleanup and command-dispatch instructions themselves are not stubbed.
"""
import unittest
import uuid
import zlib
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

    def test_bluetooth_value_round_trip_and_spi_observation(self):
        cpu = self.cpu()
        # Initialize the actual attribute table from the boot copy literals.
        src, start, end = (cpu.read(p, 4) for p in (0x168, 0x16C, 0x170))
        for offset in range(0, end-start, 4):
            cpu.write(start+offset, cpu.read(src+offset, 4), 4)
        self.call(cpu, 0x94AC)  # vendor service registration
        table = cpu.read(0x845410, 4)
        self.assertEqual(table, 0x848940)
        def value(handle):
            return cpu.read(table + 24*handle + 12, 4)
        for ptr, suffix in ((value(24), '1912'), (value(29)+3, '2b15')):
            self.assertEqual(str(uuid.UUID(int=cpu.read(ptr, 16))), '00010203-0405-0607-0809-0a0b0c0d' + suffix)
        self.assertEqual(cpu.read(value(29), 3), 0x1E16)  # handle 30, read/write-cmd/notify
        self.assertEqual(value(30), 0x844120)
        self.assertEqual(cpu.read(table + 24*30 + 4, 4), 20)
        self.assertEqual(cpu.read(0x4120, 20), 0)
        # Model only the link-layer packet buffers and negotiated ATT MTU.
        packet, response = 0x847000, 0x847100
        cpu.write(0x845454, response, 4)
        cpu.write(0x8453F2, 23, 2)
        def att(opcode, payload=b'', handle=30):
            l2cap = len(payload)+3
            frame = bytes([2, l2cap+4, l2cap, 0, 4, 0, opcode, handle, 0]) + payload
            cpu.write(packet, int.from_bytes(frame, 'little'), len(frame))
            return self.call(cpu, 0x1593C, (0, packet))
        # Exercise the vendor setters with the K1 Max name and USB VID/PID.
        name = b"Keychron K1 Max"
        cpu.write(0x844110, cpu.read(0x4110, 7), 7)
        cpu.write(0x8441A4, len(name), 1)
        cpu.write(0x8441A5, int.from_bytes(name, 'little'), len(name))
        self.call(cpu, 0x94BC)
        self.call(cpu, 0x9678, (0x3434, 0x0A10))
        for handle, expected in ((11, bytes.fromhex("02 34 34 10 0a 02 02")), (13, name), (17, radio.REPORTED_VERSION)):
            self.assertEqual(att(0x0A, handle=handle), response)
            self.assertEqual(cpu.read(response+2, 2), 1+len(expected))
            self.assertEqual(cpu.read(response+7, len(expected)), int.from_bytes(expected, 'little'))
        # On cold boot r5 points at 0x844118. Execute the actual call site
        # and flash-ID routine. Only the flash peripheral is modeled.
        mid = bytes.fromhex("5e 32 14")
        uid = bytes(range(16))
        def flash_read(c):
            data = {0x9F: mid, 0x4B: uid}[c.r[0]]
            self.assertEqual(c.read(c.r[13]+4, 4), len(data))
            c.write(c.read(c.r[13], 4), int.from_bytes(data, 'little'), len(data))
        cpu.external[0x1A68] = flash_read
        cpu.r[5] = cpu.read(0x1420, 4)
        cpu.run(0x1162, {0x116E})
        initial = mid + b'\0' + uid
        self.assertEqual(cpu.read(value(30), 20).to_bytes(20, 'little'), initial)
        self.assertEqual(att(0x0A), response)
        self.assertEqual(cpu.read(response+7, 20).to_bytes(20, 'little'), initial)
        for sent in (b'K1a1', b'K1b2', initial[:4], bytes(range(20)), bytes(reversed(range(20))), bytes(20)):
            self.assertEqual(att(0x52, sent), 0)  # ATT Write Command
            sample = sent + initial[len(sent):]
            self.assertEqual(att(0x0A), response)  # ATT Read Request
            self.assertEqual(cpu.read(response+2, 2), 21)
            self.assertEqual(cpu.read(response+6, 1), 0x0B)
            self.assertEqual(cpu.read(response+7, 20).to_bytes(20, 'little'), sample)
            cpu.ram[0x847B00] = 0x6D
            self.call(cpu, 0xA2A4, (42, 0, 0x847B00, 1))
            spi = cpu.read(0x847F0A, 32).to_bytes(32, 'little')
            self.assertEqual(spi[:4], bytes.fromhex("aa 57 1b e4"))
            self.assertEqual(spi[5:30], bytes((0xA3, 42, 0x6D, 0, 20)) + sample)
            self.assertEqual(int.from_bytes(spi[30:], 'little'), sum(spi[5:30]))
            self.call(cpu, 0xE90)

    def rgb_device(self, encrypted=True):
        cpu = self.cpu()
        src, start, end = (cpu.read(p, 4) for p in (0x168, 0x16C, 0x170))
        for offset in range(0, end-start, 4):
            cpu.write(start+offset, cpu.read(src+offset, 4), 4)
        self.call(cpu, 0x94AC)
        table = cpu.read(0x845410, 4)
        attr = table + 26*24
        self.assertEqual(cpu.read(attr+2, 1), 0x23)
        self.assertEqual(cpu.read(attr+4, 4), 8)
        self.assertEqual(cpu.read(attr+12, 4), sleep.RGB_VALUE)
        self.assertEqual(cpu.read(attr+16, 4), radio.SLEEP_LABELS['rgb_write'] | 1)
        self.assertEqual(str(uuid.UUID(int=cpu.read(cpu.read(attr+8, 4), 16))), '00010203-0405-0607-0809-0a0b0c0d2b12')
        self.assertEqual(cpu.read(sleep.RGB_VALUE-0x840000, 8), 0)
        # Vendor ATT error template loaded with the retained boot image.
        cpu.write(0x845828, cpu.read(0x5828, 11), 11)
        cpu.ram[0x84527E] = int(encrypted)
        cpu.ram[0x84462C] = 5
        cpu.write(0x845454, 0x847100, 4)
        cpu.write(0x8453F2, 23, 2)
        return cpu

    def rgb_att(self, cpu, opcode, data=b''):
        frame = bytes([2, len(data)+7, len(data)+3, 0, 4, 0, opcode, 26, 0]) + data
        cpu.write(0x847000, int.from_bytes(frame, 'little'), len(frame))
        ptr = self.call(cpu, 0x1593C, (0, 0x847000))
        if ptr:
            return cpu.read(ptr+6, cpu.read(ptr+2, 2)).to_bytes(cpu.read(ptr+2, 2), 'little')
        return b''

    def rgb_reply(self, cpu, payload, corrupt=False, cmd=0x4D):
        # Populate one vendor RX slot, including framing and checksum.
        # Execute the normal checksum validator, dispatcher and command hook.
        command = bytes([cmd]) + payload
        length = len(command) + 2
        spi = bytes([0xAA, 0x55, length, length ^ 255, 45]) + command
        spi += (sum(command) ^ int(corrupt)).to_bytes(2, 'little')
        cpu.write(0x8441FC, int.from_bytes(spi, 'little'), len(spi))
        cpu.ram[0x844150] = 1
        cpu.ram[0x844158] = len(spi)
        self.call(cpu, 0xA48C)
        cpu.ram[0x844150] = cpu.ram[0x844158] = 0

    def test_indexed_radio_install(self):
        # Exercise the installed 0.3.1 receive path against the 0.3.2 file.
        # Enter at the indexed DFU boundary and model the flash peripheral.
        cpu = self.rgb_device()
        image = cpu.code
        base = radio.EXTENSION + len(radio.EXTENSION_CODE)
        previous, edits, _ = sleep.build(base, update_wake=False)
        original = bytearray(image[:base]) + previous
        for offset, before, _ in radio.SLEEP_EDITS:
            original[offset:offset+len(before)] = before
        for offset, _, after in edits:
            original[offset:offset+len(after)] = after
        for offset in radio.VERSION_OFFSETS:
            original[offset:offset+5] = b"0.3.1"
        original.extend(b"\xff" * (-len(original) % 16))
        original[0x18:0x1C] = (len(original)+4).to_bytes(4, "little")
        original.extend((zlib.crc32(original) ^ 0xFFFFFFFF).to_bytes(4, "little"))
        self.assertEqual(radio.sha256(original), "af241cc6cec188fc3cd4654143c0215a7221191c2086a940b8e13ba6d6e62e5d")
        cpu.code = original
        cpu.ram[0x8496FA] = cpu.ram[0x8496FB] = 1
        cpu.external[0xDACC] = lambda c: c.r.__setitem__(0, 0)

        def exchange(seq, body):
            n = len(body)+2
            command = bytes([0xAA, 0x56 if body[0] == 0x64 else 0x55, n, n ^ 255, seq])
            command += body + sum(body).to_bytes(2, "little")
            cpu.write(0x8441FC, int.from_bytes(command, "little"), len(command))
            cpu.ram[0x844150] = 1
            cpu.ram[0x844158] = len(command)
            self.call(cpu, 0xA48C)
            cpu.ram[0x844150] = cpu.ram[0x844158] = 0
            data = cpu.read(0x847F00, 64).to_bytes(64, "little")
            self.assertEqual(data[:2], bytes([0xAA, 0x80]))
            self.assertEqual(data[10:12], bytes([0xAA, 0x57]))
            self.assertEqual(data[12] ^ data[13], 255)
            end = 13 + data[12]
            self.assertEqual(sum(data[15:end]), int.from_bytes(data[end:end+2], "little"))
            self.call(cpu, 0xE90)
            cpu.writes.clear()
            return data[15:end]

        crc = 0
        for i in range(0, len(image), 16):
            block = i//16+1
            seq = block%255+1
            chunk = image[i:i+16]
            crc = zlib.crc32(chunk, crc)
            expected = bytes([0xA3, seq, 0x64, 0, block%256]) + (crc ^ 0xFFFFFFFF).to_bytes(4, "little")
            self.assertEqual(exchange(seq, bytes([0x64, 0, block%256])+chunk), expected)
            if block in (1, 256, 257):
                self.assertEqual(exchange(seq, bytes([0x64, 1, block%256])+chunk), expected)
        self.assertEqual(crc, 0xFFFFFFFF)
        self.assertEqual(exchange(31, bytes([0x65])+bytes(8)), bytes([0xA3, 31, 0x65, 0, 0]))

    def test_update_wakes_idle_link_without_hid(self):
        # The real encrypted write and SPI-read ISR run before the next
        # power-policy pass. No key report changes the vendor idle flag.
        cpu = self.rgb_device()
        cpu.external[0xCF2C] = lambda c: None
        cpu.external[0x11C68] = lambda c: setattr(c, 'latency', c.r[0])
        cpu.external[0x11C80] = lambda c: setattr(c, 'mask', c.r[0])
        cpu.ram[0x84471C] = 1

        def policy(tick, expected):
            cpu.write(0x800740, tick & 0xFFFFFFFF, 4)
            cpu.latency = cpu.mask = -1
            self.call(cpu, radio.SLEEP_LABELS['policy'])
            self.assertEqual((cpu.latency, cpu.mask), (expected, 3))
            self.assertEqual(cpu.ram[0x84471C], 1)

        def write(tick):
            cpu.write(0x800740, tick & 0xFFFFFFFF, 4)
            packet = bytes.fromhex("d3 01 00 ff 01 02 03 04") + b"K1-UPDATE-V5"
            self.assertEqual(self.rgb_att(cpu, 0x52, packet), b'')
            self.assertEqual(cpu.read(0x847F0F, 4), 0x004E00A2)
            self.call(cpu, 0xE90)

        start = 0xFE000000
        policy(start, 30)
        write(start)
        policy(start, 0)
        policy(start + 48_000_000, 0)  # across tick wrap
        write(start + 48_000_000)
        policy(start + 96_000_000, 0)
        policy(start + 160_000_000, 30)
        policy(start, 30)  # expiry also clears the stamp
        self.rgb_att(cpu, 0x52, b"K1L\1abcd")
        self.call(cpu, 0xE90)
        policy(start, 30)

    def test_update_stamp_requires_valid_encrypted_link(self):
        packet = bytes.fromhex("d3 01 00 ff 01 02 03 04") + b"K1-UPDATE-V5"
        for addr, value in ((sleep.PHASE, 1), (0x84462C, 0), (0x8496FA, 1), (0x84527E, 0)):
            cpu = self.rgb_device()
            cpu.ram[addr] = value
            self.rgb_att(cpu, 0x52, packet)
            self.assertEqual(cpu.ram[sleep.UPDATE_STAMP], 0)
        cpu = self.rgb_device()
        for bad in (packet[:-1], b"X"+packet[1:]):
            self.rgb_att(cpu, 0x52, bad)
            self.assertEqual(cpu.ram[sleep.UPDATE_STAMP], 0)
        # A busy shared bus can drop the initial write. Retain active
        # latency for the retry even at tick zero, without overwriting SPI.
        cpu.write(0x800740, 0, 4)
        cpu.ram[0x847C01] = 2
        self.rgb_att(cpu, 0x52, packet)
        self.assertEqual(cpu.ram[sleep.UPDATE_STAMP], 1)
        self.assertEqual(cpu.read(0x847F00, 64), 0)

    def test_connected_timeout_change(self):
        # Exercise the live configuration command on an encrypted connection.
        for minutes in (1, 7, 1440, 2184):
            cpu = self.rgb_device()
            config = b'\x02' + (minutes * 30).to_bytes(2, 'little') + bytes.fromhex(
                'b4 00 00 05 00 5a 24 48 01 34 34 10 0a 00 00 00 00 00 00')
            self.rgb_reply(cpu, config, cmd=0x41)
            self.assertEqual(self.call(cpu, 0xCC3C), minutes * 60)
            self.assertEqual(cpu.ram[0x84462C], 5)
            self.assertEqual(cpu.ram[sleep.PHASE], 2)
            reply = bytes.fromhex('d4 b6 00 00 01 02 03 04')
            self.rgb_reply(cpu, reply, cmd=0x4E)
            self.assertEqual(self.rgb_att(cpu, 10), bytes([11]) + reply)

    def test_stage_transport(self):
        cpu = self.rgb_device()
        for packet in (bytes.fromhex('d3 01 ff ff') + bytes(range(16)),
                       bytes.fromhex('d3 01 aa 0f') + bytes(range(0xF0, 0x100))):
            self.assertEqual(self.rgb_att(cpu, 0x52, packet), b'')
            spi = cpu.read(0x847F0A, 31).to_bytes(31, 'little')
            self.assertEqual(spi[:4], bytes.fromhex('aa 57 1a e5'))
            self.assertEqual(spi[5:29], bytes.fromhex('a2 00 4e 00') + packet)
            self.assertEqual(sum(spi[5:29]), int.from_bytes(spi[29:], 'little'))
            self.call(cpu, 0xE90)
            reply = bytes.fromhex('d4 00 ab 0f 01 02 03 04')
            self.rgb_reply(cpu, reply, cmd=0x4E)
            self.assertEqual(self.rgb_att(cpu, 10), bytes([11]) + reply)
        for data in (packet[:-1], packet+b'X', b'X'+packet[1:]):
            cpu = self.rgb_device()
            self.rgb_att(cpu, 0x52, data)
            self.assertEqual(cpu.read(0x847F00, 64), 0)
        for address, val in ((sleep.PHASE, 0), (0x84462C, 0), (0x8496FA, 1),
                             (0x84527E, 0), (0x847C01, 2), (sleep.GPIO_IN, 4)):
            cpu = self.rgb_device()
            cpu.ram[address] = val
            self.rgb_att(cpu, 0x52, packet)
            self.assertEqual(cpu.read(0x847F00, 64), 0)

    def test_rgb_gatt_to_spi_and_back(self):
        for state in (0, 1):
            for outcome in (b'A', b'N'):
                cpu = self.rgb_device()
                tail = bytes((state, 0x80, 0, 0x2B, 0xFF))
                self.assertEqual(self.rgb_att(cpu, 0x52, b'K1L' + tail), b'')
                self.assertEqual(cpu.ram[sleep.IRQ_EN], 1)
                self.assertFalse(cpu.ram[sleep.GPIO_OUT] & 4)
                self.assertEqual(cpu.read(0x847F00, 2), 0x80AA)
                spi = cpu.read(0x847F0A, 19).to_bytes(19, 'little')
                self.assertEqual(spi[:4], bytes.fromhex("aa 57 0e f1"))
                self.assertEqual(spi[5:17], b'\xa2\0\x4d\0K1P' + tail)
                self.assertEqual(int.from_bytes(spi[17:], 'little'), sum(spi[5:17]))
                self.call(cpu, 0xE90)
                self.assertEqual(cpu.ram[0x847C01], 0)
                self.rgb_reply(cpu, b'K1A' + tail, corrupt=True)
                self.assertEqual(self.rgb_att(cpu, 10), b'\x0bK1P' + tail)
                for bad in (b'K1A' + tail[:-1] + b'X', b'K1?' + tail, b'K1A' + bytes([1-state]) + tail[1:]):
                    self.rgb_reply(cpu, bad)
                    self.assertEqual(self.rgb_att(cpu, 10), b'\x0bK1P' + tail)
                self.rgb_reply(cpu, b'K1' + outcome + tail)
                self.assertEqual(self.rgb_att(cpu, 10), b'\x0bK1' + outcome + tail)
                self.rgb_reply(cpu, b'K1N' + tail)
                self.assertEqual(self.rgb_att(cpu, 10), b'\x0bK1' + outcome + tail)

    def test_rgb_gatt_guards(self):
        valid = b'K1L\1abcd'
        self.assertEqual(self.rgb_att(self.rgb_device(encrypted=False), 10), bytes.fromhex('01 0a 1a 00 05'))
        cpu = self.rgb_device()
        cpu.ram[sleep.IRQ_EN] = 0
        self.rgb_att(cpu, 0x52, valid)
        self.assertEqual(cpu.ram[sleep.IRQ_EN], 0)
        for data in (valid[:-1], valid+b'Z', b'K1L\2abcd', b'K1A\1abcd', b'X1L\1abcd'):
            cpu = self.rgb_device()
            self.rgb_att(cpu, 0x52, data)
            self.assertEqual(cpu.read(sleep.RGB_VALUE, 8), 0)
            self.assertEqual(cpu.read(0x847F00, 64), 0)
        for address, val in ((sleep.PHASE, 1), (0x84462C, 4), (0x8496FA, 1), (0x84527E, 0),
                             (sleep.GPIO_IN, 4), (sleep.GPIO_OUT, 0), (0x844150, 1), (0x847C01, 2)):
            cpu = self.rgb_device()
            cpu.ram[address] = val
            cpu.write(0x847F00, 0xdeadbeef, 4)
            self.rgb_att(cpu, 0x52, valid)
            self.assertEqual(cpu.read(sleep.RGB_VALUE, 8), 0, hex(address))
            self.assertEqual(cpu.read(0x847F00, 64), 0xdeadbeef)
            self.assertEqual(cpu.ram[sleep.IRQ_EN], 1)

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
