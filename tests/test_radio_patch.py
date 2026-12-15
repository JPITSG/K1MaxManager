"""Execute the patched TC32 instructions, independently of their disassembler."""
import importlib.util
from pathlib import Path
import struct
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("radio_patch", ROOT / "scripts/patch_radio.py")
radio = importlib.util.module_from_spec(spec)
spec.loader.exec_module(radio)


class TC32:
    """Bounded interpreter for the instruction subset used at the patch sites.

    TC32 encodings: Telink objdump and Ghidra_TELink_TC32's public processor
    specification. This tests actual bytes/branches, not RF or chip peripherals.
    """
    RETURN = 0x20000000
    COUNTER = 0x844610

    def __init__(self, code, units, marker, elapsed=0):
        self.code = code
        self.r = [0] * 16
        self.r[0] = elapsed
        self.r[4] = self.COUNTER
        self.r[14] = self.RETURN
        config = bytearray(22)
        struct.pack_into("<H", config, 1, units)
        config[9:11] = marker
        self.ram = {radio.CONFIG_ADDRESS+i: value for i, value in enumerate(config)}
        self.ram.update({self.COUNTER+8+i: value for i, value in enumerate(struct.pack("<I", elapsed))})
        self.zero = self.carry = False
        self.negative = self.overflow = False
        self.r[13] = 0x84BF00
        self.external = {}
        self.writes = []

    def read(self, address, size):
        if address < len(self.code):
            return int.from_bytes(self.code[address:address+size], "little")
        return sum(self.ram[address+i] << (8*i) for i in range(size))

    def write(self, address, value, size):
        self.writes.append((address, value & ((1 << (size*8))-1), size))
        for i in range(size): self.ram[address+i] = (value >> (i*8)) & 255

    def compare(self, left, right):
        result = (left - right) & 0xFFFFFFFF
        self.zero, self.carry = result == 0, left >= right
        self.negative = bool(result & 0x80000000)
        self.overflow = bool((left ^ right) & (left ^ result) & 0x80000000)

    def run(self, entry, stops):
        pc = entry
        for _ in range(20000):
            if pc in stops:
                return pc
            if pc in self.external:
                self.external[pc](self)
                pc = self.r[14] & ~1
                continue
            op = self.read(pc, 2)
            next_pc = pc+2
            d, s = op & 7, (op >> 3) & 7
            if op & 0xF800 == 0x0800:  # PC-relative word load
                self.r[(op >> 8) & 7] = self.read(((pc+4) & ~3) + (op & 255)*4, 4)
            elif op & 0xF800 == 0x7800:  # form SP-relative pointer
                self.r[(op >> 8) & 7] = self.r[13] + (op & 255)*4
            elif op & 0xFE00 == 0x1000:  # indexed word store
                self.write(self.r[s] + self.r[(op >> 6) & 7], self.r[d], 4)
            elif op & 0xFE00 == 0x1800:  # indexed word load
                self.r[d] = self.read(self.r[s] + self.r[(op >> 6) & 7], 4)
            elif op & 0xFFC0 == 0x0200:  # test bits, no destination
                self.zero = (self.r[d] & self.r[s]) == 0
            elif op & 0xFE00 == 0xEE00:  # subtract small immediate
                left, imm = self.r[s], (op >> 6) & 7
                self.compare(left, imm)
                self.r[d] = (left - imm) & 0xFFFFFFFF
            elif op & 0xF800 == 0xE000:  # arithmetic shift right
                value = self.r[s]
                if value & 0x80000000: value -= 0x100000000
                self.r[d] = (value >> (((op >> 6) & 31) or 32)) & 0xFFFFFFFF
                self.zero, self.negative = not self.r[d], value < 0
            elif op & 0xFE00 == 0x6400:  # push low registers and optional LR
                registers = [i for i in range(8) if op & (1 << i)] + ([14] if op & 0x100 else [])
                self.r[13] -= len(registers)*4
                for i, register in enumerate(registers): self.write(self.r[13]+i*4, self.r[register], 4)
            elif op & 0xFE00 == 0x6C00:  # pop low registers and optional PC
                registers = [i for i in range(8) if op & (1 << i)] + ([15] if op & 0x100 else [])
                for i, register in enumerate(registers):
                    value = self.read(self.r[13]+i*4, 4)
                    if register == 15: next_pc = value & ~1
                    else: self.r[register] = value
                self.r[13] += len(registers)*4
            elif op & 0xFF00 == 0x6000:
                self.r[13] += (-1 if op & 0x80 else 1) * (op & 127)*4
            elif op & 0xF800 == 0x3000:
                self.write(self.r[13]+(op & 255)*4, self.r[(op >> 8) & 7], 4)
            elif op & 0xF800 == 0x3800:
                self.r[(op >> 8) & 7] = self.read(self.r[13]+(op & 255)*4, 4)
            elif op & 0xF800 == 0xA000:
                self.r[(op >> 8) & 7] = op & 255
                self.zero = (op & 255) == 0
            elif op & 0xF800 in (0x4000, 0x2000, 0x5000):
                size = {0x4000: 1, 0x2000: 2, 0x5000: 4}[op & 0xF800]
                self.write(self.r[s]+((op >> 6) & 31)*size, self.r[d], size)
            elif op & 0xFFC0 in (0, 0x0380):
                self.r[d] &= self.r[s] if op & 0xFFC0 == 0 else ~self.r[s]
                self.zero = self.r[d] == 0
            elif op & 0xFE00 == 0xEA00:
                value = self.r[(op >> 6) & 7]
                self.carry = self.r[s] >= value
                self.r[d] = (self.r[s] - value) & 0xFFFFFFFF
                self.zero = self.r[d] == 0
            elif op & 0xFE00 == 0xE800:
                value = self.r[s] + self.r[(op >> 6) & 7]
                self.r[d] = value & 0xFFFFFFFF
                self.zero, self.carry = self.r[d] == 0, value > 0xFFFFFFFF
            elif op & 0xFFC0 == 0x0240:  # negate, including carry for ADC
                value = self.r[s]
                self.r[d] = (-value) & 0xFFFFFFFF
                self.zero, self.carry = self.r[d] == 0, value == 0
            elif op & 0xFFC0 == 0x0180:  # subtract with carry (SBC)
                value = self.r[d] - self.r[s] - int(not self.carry)
                self.r[d] = value & 0xFFFFFFFF
                self.zero, self.carry = self.r[d] == 0, value >= 0
            elif op & 0xFFC0 == 0x0140:
                value = self.r[d] + self.r[s] + int(self.carry)
                self.r[d] = value & 0xFFFFFFFF
                self.zero, self.carry = self.r[d] == 0, value > 0xFFFFFFFF
            elif op & 0xFE00 in (0x1400, 0x1C00):  # indexed byte store/load
                address = (self.r[s] + self.r[(op >> 6) & 7]) & 0xFFFFFFFF
                if op & 0x0800: self.r[d] = self.read(address, 1)
                else: self.write(address, self.r[d], 1)
            elif op & 0xF800 == 0xB000:
                d = (op >> 8) & 7
                self.r[d] = (self.r[d] + (op & 255)) & 0xFFFFFFFF
                self.zero = self.r[d] == 0
            elif op & 0xF800 == 0xB800:
                d = (op >> 8) & 7
                self.compare(self.r[d], op & 255)
                self.r[d] = (self.r[d] - (op & 255)) & 0xFFFFFFFF
            elif op & 0xFF00 == 0x0400:  # high-register add
                d |= (op >> 4) & 8
                self.r[d] = (self.r[d]+self.r[(op >> 3) & 15]) & 0xffffffff
            elif op & 0xFF00 == 0x0600:  # high-register move (including NOP)
                d |= (op >> 4) & 8
                value = self.r[(op >> 3) & 15]
                if d == 15: next_pc = value
                else: self.r[d] = value
            elif op & 0xFF87 == 0x0700:  # branch/exchange register
                next_pc = self.r[(op >> 3) & 15] & ~1
            elif op & 0xF800 == 0x2800:  # halfword load
                self.r[d] = self.read(self.r[s]+((op >> 6) & 31)*2,2)
            elif op & 0xF800 == 0x4800:  # load byte, immediate offset
                self.r[d] = self.read(self.r[s] + ((op >> 6) & 31), 1)
            elif op & 0xF800 == 0x5800:  # load word, immediate offset
                self.r[d] = self.read(self.r[s] + ((op >> 6) & 31)*4, 4)
            elif op & 0xF000 == 0xD000:  # increment-after load/store multiple
                base = (op >> 8) & 7
                registers = [i for i in range(8) if op & (1 << i)]
                assert base not in registers
                address = self.r[base]
                for index, register in enumerate(registers):
                    if op & 0x0800: self.r[register] = self.read(address+4*index, 4)
                    else: self.write(address+4*index, self.r[register], 4)
                self.r[base] = address+4*len(registers)
            elif op & 0xF800 == 0xF000:  # logical shift left, immediate
                self.r[d] = (self.r[s] << ((op >> 6) & 31)) & 0xFFFFFFFF
                self.zero = self.r[d] == 0
                self.negative = bool(self.r[d] & 0x80000000)
            elif op & 0xF800 == 0xF800:  # logical shift right, immediate
                self.r[d] = self.r[s] >> (((op >> 6) & 31) or 32)
                self.zero = self.r[d] == 0
            elif op & 0xFFC0 == 0x0040:  # XOR
                self.r[d] ^= self.r[s]
                self.zero = self.r[d] == 0
            elif op & 0xFFC0 == 0x0300:
                self.r[d] |= self.r[s]
                self.zero = self.r[d] == 0
            elif op & 0xFFC0 == 0x03C0:
                self.r[d] = (~self.r[s]) & 0xFFFFFFFF
                self.zero = self.r[d] == 0
            elif op & 0xF800 == 0xA800:  # compare immediate
                value = self.r[(op >> 8) & 7]
                self.compare(value, op & 255)
            elif op & 0xFFC0 == 0x0280:  # compare registers, unsigned carry
                self.compare(self.r[d], self.r[s])
            elif op & 0xFF00 == 0x0500:  # compare high registers
                left, right = self.r[d | ((op >> 4) & 8)], self.r[(op >> 3) & 15]
                self.compare(left, right)
            elif op & 0xFE00 == 0xEC00:
                self.r[d] = (self.r[s] + ((op >> 6) & 7)) & 0xFFFFFFFF
                self.zero = self.r[d] == 0
            elif op & 0xFF00 in (0xC000, 0xC100, 0xC200, 0xC400, 0xC500, 0xC800, 0xC900, 0xCA00, 0xCC00, 0xCB00, 0xCD00):
                taken = {0xC000: self.zero, 0xC100: not self.zero, 0xC200: self.carry,
                         0xC400: self.negative, 0xC500: not self.negative,
                         0xC800: self.carry and not self.zero, 0xC900: not self.carry or self.zero,
                         0xCA00: self.negative == self.overflow,
                         0xCB00: self.negative != self.overflow,
                         0xCC00: not self.zero and self.negative == self.overflow,
                         0xCD00: self.zero or self.negative != self.overflow}[op & 0xFF00]
                offset = (op & 255) - (256 if op & 128 else 0)
                if taken: next_pc = pc+4+offset*2
            elif op & 0xF800 == 0x9000:  # two-halfword branch with link
                second = self.read(pc+2, 2)
                assert second & 0xF800 == 0x9800
                offset = ((op & 0x7FF) << 12) | ((second & 0x7FF) << 1)
                if offset & 0x400000: offset -= 0x800000
                self.r[14] = pc+4
                next_pc = pc+4+offset
            elif op & 0xF800 == 0x8000:
                offset = (op & 0x7FF) - (0x800 if op & 0x400 else 0)
                next_pc = pc+4+offset*2
            else:
                raise AssertionError(f"Unsupported TC32 instruction {op:04x} at {pc:x}")
            pc = next_pc
        raise AssertionError("TC32 patch did not return within instruction budget")


def instruction_fixture(patched=True):
    code = bytearray(radio.ORIGINAL_SIZE + len(radio.EXTENSION_CODE))
    code[radio.GETTER:radio.GETTER+16] = radio.GETTER_AFTER if patched else radio.GETTER_BEFORE
    code[radio.COMPARISON:radio.COMPARISON+12] = radio.COMPARISON_AFTER if patched else radio.COMPARISON_BEFORE
    code[0xCD96:0xCD9C] = bytes.fromhex("00c993879087")
    struct.pack_into("<I", code, 0xCEB8, radio.CONFIG_ADDRESS)
    code[radio.EXTENSION:radio.EXTENSION+32] = radio.EXTENSION_CODE
    return code


class RadioPatchTests(unittest.TestCase):
    def test_all_timeout_values(self):
        code = instruction_fixture()
        for units in range(65536):
            for marker, multiplier in ((b"\0\0", 1), (radio.MARKER, 2)):
                cpu = TC32(code, units, marker)
                cpu.run(radio.GETTER, {TC32.RETURN})
                self.assertEqual(cpu.r[0], units*multiplier)
                self.assertEqual(cpu.r[4], TC32.COUNTER)

    def test_marker_requires_both_bytes(self):
        code = instruction_fixture()
        for value in range(256):
            for marker in (bytes((value, 0x48)), bytes((0x24, value))):
                cpu = TC32(code, 43200, marker)
                cpu.run(radio.GETTER, {TC32.RETURN})
                self.assertEqual(cpu.r[0], 86400 if marker == radio.MARKER else 43200)

    def test_disconnect_boundary_and_stock_compatibility(self):
        for patched in (False, True):
            code = instruction_fixture(patched)
            for units in (0, 1, 600, 43200, 65535):
                for marker in (b"\0\0", radio.MARKER):
                    threshold = units * (2 if patched and marker == radio.MARKER else 1)
                    for elapsed in {0, max(0,threshold-1), threshold, threshold+1, 65535, 86399, 86400, 0xFFFFFFFF}:
                        cpu = TC32(code, units, marker, elapsed)
                        end = cpu.run(radio.COMPARISON, {0xCCBE, 0xCCC2})
                        self.assertEqual(end, 0xCCBE if elapsed >= threshold else 0xCCC2)
                        self.assertEqual(cpu.r[0], elapsed)

    def test_reject_wrong_images(self):
        for wrong in (b"", bytes(radio.ORIGINAL_SIZE), b"KNLT", bytes(radio.ORIGINAL_SIZE+32)):
            with self.assertRaisesRegex(ValueError, "Unsupported original"):
                radio.patch_image(wrong)

    def test_reject_missing_separate_crc_transfer(self):
        # Reproduce 0.2.4: valid header and CRC, but a full final data packet.
        malformed = bytearray(64)
        malformed[6:8] = b"\x5d\x02"
        malformed[8:12] = b"KNLT"
        struct.pack_into("<I", malformed, 0x18, 68)
        malformed.extend(struct.pack("<I", zlib.crc32(malformed)^0xFFFFFFFF))
        radio.validate_image(malformed)
        for payload_size in (60, 61, 62, 63, 65, 66, 67):
            image = bytearray(malformed[:payload_size])
            struct.pack_into("<I", image, 0x18, len(image)+4)
            image.extend(struct.pack("<I", zlib.crc32(image)^0xFFFFFFFF))
            with self.assertRaisesRegex(ValueError, "separate 4-byte CRC"):
                radio.validate_image(image)

    def test_windows_updater_identity_matches_release(self):
        source = (ROOT / "scripts/KeychronRadioUpdate.cs").read_text()
        self.assertIn('const string ReviewedVersion = "' + radio.REPORTED_VERSION.decode() + '";', source)
        self.assertIn('const string ReviewedSha256 = "' + radio.OUTPUT_SHA256 + '";', source)

    def test_generated_vendor_image(self):
        path = ROOT / "dist" / radio.OUTPUT_NAME
        if not path.exists():
            self.skipTest("Run python3 scripts/patch_radio.py --download to validate the complete image")
        patched = path.read_bytes()
        radio.validate_image(patched)
        self.assertEqual(radio.sha256(patched), radio.OUTPUT_SHA256)
        self.assertEqual(len(patched) % 16, 4)
        code_end = radio.EXTENSION + len(radio.EXTENSION_CODE) + len(radio.SLEEP_CODE)
        self.assertEqual(patched[code_end:-4], b"\xff" * (-code_end % 16))
        # Follow the version data references used by the existing firmware,
        # independently of the patcher's list of edit offsets.
        for pointer in (0x17A28, 0x9FD0, 0xC294):
            address = struct.unpack_from("<I", patched, pointer)[0]
            self.assertEqual(patched[address:address+6], radio.REPORTED_VERSION + b"\0")
        identity = struct.unpack_from("<I", patched, 0xB540)[0]
        self.assertEqual(patched[identity:identity+6], b"KCFWID")
        cursor = identity+6
        fields = {}
        while patched[cursor]:
            tag, size = patched[cursor:cursor+2]
            self.assertLess(cursor+2+size, identity+128)
            fields[tag] = patched[cursor+2:cursor+2+size]
            cursor += 2+size
        self.assertEqual(fields[2], radio.REPORTED_VERSION)
        self.assertNotIn(b"0.2.2", patched)
        # READY changes in 0.2.8; retention remains excluded. Reconstruction
        # below still checks every vendor byte against the pinned original.
        self.assertFalse(any(name.startswith('retention_') for name in radio.SLEEP_LABELS))
        # Recover the original from exactly the documented edits; its pinned
        # digest checks every byte outside the patch sites, header and trailer.
        original = bytearray(patched[:radio.ORIGINAL_SIZE-4])
        original[radio.GETTER:radio.GETTER+16] = radio.GETTER_BEFORE
        original[radio.COMPARISON:radio.COMPARISON+12] = radio.COMPARISON_BEFORE
        for offset, before, after in radio.SLEEP_EDITS:
            self.assertEqual(original[offset:offset+len(after)], after)
            original[offset:offset+len(before)] = before
        for offset in radio.VERSION_OFFSETS:
            original[offset:offset+5] = radio.ORIGINAL_VERSION
        struct.pack_into("<I", original, 0x18, radio.ORIGINAL_SIZE)
        original.extend(struct.pack("<I", zlib.crc32(original)^0xFFFFFFFF))
        self.assertEqual(radio.sha256(original), radio.ORIGINAL_SHA256)
        self.assertEqual(radio.patch_image(original), patched)
        cpu = TC32(patched, 43200, radio.MARKER, 86399)
        self.assertEqual(cpu.run(radio.COMPARISON, {0xCCBE, 0xCCC2}), 0xCCC2)
        cpu = TC32(patched, 43200, radio.MARKER, 86400)
        self.assertEqual(cpu.run(radio.COMPARISON, {0xCCBE, 0xCCC2}), 0xCCBE)
        for offset in (0x18, radio.GETTER, radio.EXTENSION, len(patched)-1):
            damaged = bytearray(patched); damaged[offset] ^= 1
            with self.assertRaises(ValueError): radio.validate_image(damaged)


if __name__ == "__main__":
    unittest.main()
