"""TC32 code emitter for the hash-locked LKBT51 0.2.4 suspend extension.

No proprietary assembler is needed to reproduce the patch. The small instruction
vocabulary below is checked independently by the instruction interpreter tests
and Telink objdump. Addresses and protocol are documented in radio-sleep.md.
"""
import struct
import radio_retention

# Three bytes of existing word-rounded BSS padding. Startup clears the word at
# 0x849c78; the final vendor object ends at 0x849c79 and the next symbol is 9c7c.
PHASE = 0x849C79
OWN_READY = PHASE + 1
UPDATE_STAMP = PHASE + 2  # Last byte of the same cleared BSS word.
GPIO_IN, GPIO_OUT, IRQ_EN = 0x800590, 0x800593, 0x800643
CMD = 0x4C
MAGIC = b"K1PM"


def branch_link(pc, target):
    delta = target - pc - 4
    if delta % 2 or not -0x400000 <= delta < 0x400000:
        raise ValueError("TC32 call out of range")
    return struct.pack("<HH", 0x9000 | ((delta >> 12) & 0x7FF), 0x9800 | ((delta >> 1) & 0x7FF))


class Code:
    def __init__(self, base):
        self.base, self.data, self.labels, self.fixups, self.pool = base, bytearray(), {}, [], []

    @property
    def pc(self): return self.base + len(self.data)
    def op(self, value): self.data.extend(struct.pack("<H", value))
    def label(self, name):
        if name in self.labels: raise ValueError("Duplicate label " + name)
        self.labels[name] = self.pc
    def imm(self, d, value):
        assert 0 <= d < 8 and 0 <= value < 256
        self.op(0xA000 | d << 8 | value)
    def mov(self, d, s): self.op(0x0600 | (d & 8) << 4 | s << 3 | (d & 7))
    def load(self, d, s, offset=0, size=4):
        scale, opcode = {1: (1, 0x4800), 2: (2, 0x2800), 4: (4, 0x5800)}[size]
        assert offset % scale == 0 and 0 <= offset // scale < 32
        self.op(opcode | (offset // scale) << 6 | s << 3 | d)
    def store(self, d, s, offset=0, size=4):
        scale, opcode = {1: (1, 0x4000), 2: (2, 0x2000), 4: (4, 0x5000)}[size]
        assert offset % scale == 0 and 0 <= offset // scale < 32
        self.op(opcode | (offset // scale) << 6 | s << 3 | d)
    def multiple(self, base, mask, load=False):
        assert 0 <= base < 8 and 0 < mask < 256 and not mask & (1 << base)
        self.op((0xD800 if load else 0xD000) | base << 8 | mask)
    def literal(self, d, value):
        self.pool.append((self.pc, d, value)); self.op(0)
    def cmp(self, d, value): self.op(0xA800 | d << 8 | value)
    def cmpreg(self, d, s): self.op(0x0280 | s << 3 | d)
    def bitand(self, d, s): self.op(s << 3 | d)
    def bitor(self, d, s): self.op(0x0300 | s << 3 | d)
    def bic(self, d, s): self.op(0x0380 | s << 3 | d)
    def subreg(self, d, a, b): self.op(0xEA00 | b << 6 | a << 3 | d)
    def add(self, d, value): self.op(0xB000 | d << 8 | value)
    def push(self, mask, lr=True): self.op(0x6400 | (0x100 if lr else 0) | mask)
    def pop(self, mask, pc=True): self.op(0x6C00 | (0x100 if pc else 0) | mask)
    def stack(self, amount):
        assert abs(amount) % 4 == 0
        self.op(0x6000 | (0x80 if amount < 0 else 0) | abs(amount) // 4)
    def stack_store(self, d, offset=0): self.op(0x3000 | d << 8 | offset // 4)
    def stack_load(self, d, offset=0): self.op(0x3800 | d << 8 | offset // 4)
    def ret(self): self.op(0x0770)
    def call(self, target):
        self.fixups.append((self.pc, "call", target)); self.data.extend(b"\0" * 4)
    def jump(self, target, condition=None):
        self.fixups.append((self.pc, condition or "jump", target)); self.op(0)
    def end(self):
        if self.pc % 4: self.op(0x06C0)
        values = {}
        for pc, d, value in self.pool:
            if value not in values:
                values[value] = self.pc
                self.data.extend(struct.pack("<I", value))
            delta = values[value] - ((pc + 4) & ~3)
            assert 0 <= delta <= 1020 and delta % 4 == 0
            struct.pack_into("<H", self.data, pc - self.base, 0x0800 | d << 8 | delta // 4)
        self.pool.clear()
    def finish(self):
        self.end()
        for pc, kind, target in self.fixups:
            if isinstance(target, str): target = self.labels[target]
            if kind == "call": raw = branch_link(pc, target)
            else:
                delta = (target - pc - 4) // 2
                if kind == "jump":
                    assert -1024 <= delta <= 1023
                    value = 0x8000 | (delta & 0x7FF)
                else:
                    assert -128 <= delta <= 127, (hex(pc), kind, hex(target))
                    value = {"eq": 0xC000, "ne": 0xC100, "hi": 0xC800, "ls": 0xC900}[kind] | (delta & 255)
                raw = struct.pack("<H", value)
            self.data[pc-self.base:pc-self.base+len(raw)] = raw
        return bytes(self.data)


# The vendor service's 2B12 attribute (handle 26) is distinct from the
# 2B15 flash identity used by the link test. The eight-byte value occupies
# retained padding after the vendor allocation, never the retention experiment.
RGB_VALUE = 0x845840
RGB_CMD = 0x4D
STAGE_CMD = 0x4E


def update_clock(c):
    # Odd high byte of the 16 MHz hardware tick. Zero means no transfer.
    # Each step of two is 2.097 s. Unsigned subtraction below handles wrap.
    c.literal(3, 0x800740); c.load(0, 3)
    c.op(0xFE00)  # lsr r0, r0, #24
    c.imm(1, 1); c.bitor(0, 1)


def emit_rgb(c, update_wake):
    # GATT write callback, same Telink packet ABI as the LED handler at C770.
    # Require ATT Write Command, exact L2CAP length, handle, version and state.
    # The ATT dispatcher has already checked encrypted read/write permission.
    c.label("rgb_write")
    c.push(0x70); c.mov(4, 0)
    for offset, byte in ((3, 0), (6, 0x52), (7, 26), (8, 0)):
        c.load(0, 4, offset, 1); c.cmp(0, byte); c.jump("rgb_done", "ne")
    # Handle 26 has an eight-byte read value. Its write callback consumes
    # either eight RGB bytes or a 20-byte staging packet (ATT MTU 23).
    c.load(0, 4, 2, 1); c.cmp(0, 23); c.jump("rgb_length", "ne")
    c.load(0, 4, 9, 1); c.cmp(0, 0xD3); c.jump("rgb_done", "ne")
    c.jump("write_gate")
    c.label("rgb_length")
    for offset, byte in ((2, 11), (9, ord('K')), (10, ord('1')), (11, ord('L'))):
        c.load(0, 4, offset, 1); c.cmp(0, byte); c.jump("rgb_done", "ne")
    c.load(0, 4, 12, 1); c.cmp(0, 1); c.jump("rgb_done", "hi")
    c.label("write_gate")
    c.literal(3, PHASE); c.load(0, 3, size=1); c.cmp(0, 2); c.jump("rgb_done", "ne")
    c.literal(3, 0x84462C); c.load(0, 3, size=1); c.cmp(0, 5); c.jump("rgb_done", "ne")
    c.literal(3, 0x8496FA); c.load(0, 3, size=1); c.cmp(0, 0); c.jump("rgb_done", "ne")
    # Only publish into a free SPI transmit buffer. A busy bus means the PC
    # must retry. No wait, polling loop, new timer, or change to HID queues.
    c.literal(5, IRQ_EN); c.load(6, 5, size=1); c.imm(0, 0); c.store(0, 5, size=1)
    if update_wake:
        # Count even an update that races outstanding SPI traffic so the
        # next retry can arrive quickly. No synthetic keyboard/HID traffic.
        c.load(0, 4, 2, 1); c.cmp(0, 23); c.jump("traffic_check", "ne")
        update_clock(c)
        c.literal(3, UPDATE_STAMP); c.store(0, 3, size=1)
        c.label("traffic_check")
    c.call("traffic_idle"); c.cmp(0, 0); c.jump("rgb_unlock", "eq")
    c.load(0, 4, 2, 1); c.cmp(0, 23); c.jump("rgb_publish", "ne")
    # Forward only to the staging receiver. Keep the last cumulative ACK
    # readable while the STM32 processes each new block. Never enter DFU.
    c.stack(-8); c.imm(0, 20); c.stack_store(0)
    c.imm(0, 0); c.imm(1, STAGE_CMD); c.imm(2, 0); c.mov(3, 4); c.add(3, 9)
    c.call(0xA214); c.stack(8); c.jump("rgb_unlock")
    c.label("rgb_publish")
    c.literal(3, RGB_VALUE)
    for i in range(8):
        if i == 2: c.imm(0, ord('P'))
        else: c.load(0, 4, 9+i, 1)
        c.store(0, 3, i, 1)
    # A2 00 4D 00 K1P state nonce. The vendor builder drives the real
    # notification interrupt and provides normal SPI length and checksum.
    c.stack(-8); c.imm(0, 8); c.stack_store(0)
    c.imm(0, 0); c.imm(1, RGB_CMD); c.imm(2, 0); c.call(0xA214); c.stack(8)
    c.label("rgb_unlock"); c.store(6, 5, size=1)
    c.label("rgb_done"); c.imm(0, 0); c.pop(0x70); c.end()

    # Reply from STM32: only complete a pending request for the same
    # target and transaction. The SPI command buffer may be unaligned.
    c.label("rgb_reply")
    c.literal(3, RGB_VALUE)
    c.load(0, 3, 2, 1); c.cmp(0, ord('P')); c.jump("rgb_return", "ne")
    c.load(2, 5, 3, 1); c.cmp(2, ord('A')); c.jump("rgb_compare", "eq")
    c.cmp(2, ord('N')); c.jump("rgb_return", "ne")
    c.label("rgb_compare")
    for i in (0, 1, 3, 4, 5, 6, 7):
        c.load(0, 3, i, 1); c.load(1, 5, i+1, 1); c.cmpreg(0, 1); c.jump("rgb_return", "ne")
    c.store(2, 3, 2, 1)
    c.label("rgb_return"); c.ret(); c.end()

    c.label("stage_reply")
    c.load(0, 5, 1, 1); c.cmp(0, 0xD4); c.jump("stage_return", "ne")
    c.literal(3, RGB_VALUE)
    for i in range(8):
        c.load(0, 5, i+1, 1); c.store(0, 3, i, 1)
    c.label("stage_return"); c.ret(); c.end()


def build(base, *, experimental_retention=False, update_wake=True):
    # The previous layout is also generated by the migration tests.
    update_wake = update_wake and not experimental_retention
    # 0.2.6 failed to wake reliably on hardware after connected idle. Keep its
    # emitter available for research tests, never in the distributed image.
    c = Code(base)
    # Return true only after *all* SPI work is complete. Does not acknowledge
    # interrupts or alter any vendor queue. Caller masks IRQs when necessary.
    c.label("traffic_idle")
    c.push(0x10)
    c.literal(3, GPIO_IN); c.load(0, 3, size=1); c.imm(1, 2); c.bitand(0, 1)
    c.jump("traffic_no", "eq")
    c.literal(3, GPIO_OUT); c.load(0, 3, size=1); c.imm(1, 4); c.bitand(0, 1)
    c.jump("traffic_no", "eq")
    c.literal(3, 0x8000E4); c.load(0, 3, size=1); c.imm(1, 3); c.bitand(0, 1)
    c.jump("traffic_no", "ne")
    c.literal(3, 0x84414C)
    for offset in range(4, 10):
        c.load(0, 3, offset, 1); c.cmp(0, 0); c.jump("traffic_no", "ne")
    c.call(0x14E4); c.pop(0x10)
    c.label("traffic_no"); c.imm(0, 0); c.pop(0x10); c.end()

    # READY shares PC2 with the existing interrupt. We own an assertion only
    # when no vendor reply is pending. Serialize GPIO changes against SPI/RF IRQ.
    c.label("ready")
    c.push(0x70)
    c.literal(4, IRQ_EN); c.load(5, 4, size=1); c.imm(0, 0); c.store(0, 4, size=1)
    c.literal(6, PHASE); c.load(0, 6, size=1); c.cmp(0, 0); c.jump("ready_done", "eq")
    c.call(0x14E4); c.cmp(0, 0); c.jump("ready_vendor", "eq")
    c.literal(3, GPIO_IN); c.load(0, 3, size=1); c.imm(1, 2); c.bitand(0, 1)
    c.jump("ready_release", "ne")
    # A host can observe READY briefly after CS rises but before the SPI ISR.
    # Make a read in that window empty, never a replay of an old ACK/report.
    # Only the TX copy is cleared; authoritative vendor status is untouched.
    c.literal(3, 0x844148); c.load(3, 3); c.imm(0, 0)
    for offset in range(0, 64, 4): c.store(0, 3, offset)
    c.imm(0, 1); c.store(0, 6, 1, 1)
    c.label("ready_assert")
    c.literal(3, GPIO_OUT); c.load(0, 3, size=1); c.imm(1, 4); c.bic(0, 1); c.store(0, 3, size=1)
    c.jump("ready_done")
    c.label("ready_release")
    c.load(0, 6, 1, 1); c.cmp(0, 0); c.jump("ready_done", "eq")
    c.literal(3, GPIO_OUT); c.load(0, 3, size=1); c.imm(1, 4); c.bitor(0, 1); c.store(0, 3, size=1)
    c.label("ready_vendor"); c.imm(0, 0); c.store(0, 6, 1, 1)
    # The read ISR raises INT even while LED/interval status is retained for
    # 300 ms retries. Pending vendor data therefore need not assert READY.
    # Reassert it when selected, preserving the real TX buffer and ownership.
    c.literal(3, GPIO_IN); c.load(0, 3, size=1); c.imm(1, 2); c.bitand(0, 1)
    c.jump("ready_assert", "eq")
    c.label("ready_done"); c.store(5, 4, size=1); c.pop(0x70); c.end()

    c.label("activity")
    c.push(0x10); c.call("ready"); c.call(0xA968); c.mov(4, 0)
    c.cmp(0, 0); c.jump("activity_done", "eq")
    c.literal(3, PHASE); c.load(0, 3, size=1); c.cmp(0, 0); c.jump("activity_done", "eq")
    c.imm(0, 0); c.call(0x11C68); c.imm(0, 0); c.call(0x11C80)
    c.label("activity_done"); c.mov(0, 4); c.pop(0x10); c.end()

    # Run after the vendor SPI ISR. A write does not normally release PC2, so
    # release our synthetic READY separately, preserving genuine notifications.
    c.label("spi_irq")
    c.push(0x30); c.call(0xE90)
    c.literal(4, OWN_READY); c.load(0, 4, size=1); c.cmp(0, 0); c.jump("spi_done", "eq")
    c.imm(0, 0); c.store(0, 4, size=1)
    c.call(0x14E4); c.cmp(0, 0); c.jump("spi_done", "eq")
    c.literal(3, GPIO_OUT); c.load(0, 3, size=1); c.imm(1, 4); c.bitor(0, 1); c.store(0, 3, size=1)
    c.label("spi_done"); c.pop(0x30); c.end()

    c.label("command")
    c.push(0x70); c.mov(4, 0); c.mov(5, 2)
    if not experimental_retention:
        c.cmp(3, 9); c.jump("command_sleep", "ne")
        c.load(6, 5, size=1); c.cmp(6, STAGE_CMD); c.jump("command_rgb", "ne")
        c.call("stage_reply"); c.jump("command_done")
        c.label("command_rgb")
        c.cmp(6, RGB_CMD); c.jump("command_vendor", "ne")
        c.call("rgb_reply"); c.jump("command_done")
        c.label("command_sleep")
    c.cmp(3, 6); c.jump("command_vendor", "ne")
    c.load(6, 5, size=1); c.cmp(6, CMD); c.jump("command_vendor", "ne")
    for offset, byte in enumerate(MAGIC, 1):
        c.load(6, 5, offset, 1); c.cmp(6, byte); c.jump("command_done", "ne")
    c.load(6, 5, 5, 1); c.cmp(6, 2); c.jump("command_done", "hi")
    c.literal(3, PHASE); c.load(0, 3, size=1)
    c.cmp(6, 2); c.jump("command_arm", "ne")
    c.cmp(0, 0); c.jump("command_done", "eq")
    c.label("command_arm")
    c.cmp(6, 1); c.jump("command_write", "ne")
    c.cmp(0, 2); c.jump("command_reply", "eq")  # Never downgrade after a lost response.
    c.label("command_write"); c.store(6, 3, size=1)
    c.label("command_reply")
    c.stack(-8); c.imm(0, 5); c.stack_store(0)
    c.mov(0, 4); c.imm(1, CMD); c.imm(2, 0); c.mov(3, 5); c.add(3, 1)
    c.call(0xA214); c.stack(8)
    c.label("command_done"); c.pop(0x70)
    c.label("command_vendor"); c.mov(0, 4); c.mov(2, 5); c.call(0x9AEC); c.pop(0x70); c.end()

    c.label("policy")
    c.push(0x10); c.call(0xCF2C)  # Preserve inactivity, idle latency and all other modes.
    c.literal(3, PHASE); c.load(0, 3, size=1); c.cmp(0, 2); c.jump("policy_done", "ne")
    c.literal(3, 0x844610); c.load(0, 3, 28, 1); c.cmp(0, 5); c.jump("policy_done", "ne")
    c.imm(0, 0); c.call(0x11C80)
    c.call("traffic_idle"); c.cmp(0, 0); c.jump("policy_done", "eq")
    for address, size in ((0x8496FA, 1), (0x84452C, 4), (0x844714, 4), (0x849788, 4)):
        c.literal(3, address); c.load(0, 3, size=size); c.cmp(0, 0); c.jump("policy_done", "ne")
    # Keep the vendor 50 ms transition guard, including wrap-safe expiry.
    c.literal(3, 0x844610); c.load(0, 3); c.cmp(0, 0); c.jump("policy_allow", "eq")
    c.literal(2, 0x800740); c.load(1, 2); c.subreg(1, 1, 0)
    c.literal(2, 800000); c.cmpreg(1, 2); c.jump("policy_done", "ls")
    c.imm(0, 0); c.store(0, 3); c.jump("policy_done")
    c.label("policy_allow")
    if update_wake:
        c.literal(4, UPDATE_STAMP); c.load(2, 4, size=1); c.cmp(2, 0)
        c.jump("policy_idle_flag", "eq")
        update_clock(c)
        c.subreg(0, 0, 2); c.imm(1, 255); c.bitand(0, 1)
        c.cmp(0, 4); c.jump("policy_active", "ls")
        c.imm(0, 0); c.store(0, 4, size=1)
        c.label("policy_idle_flag")
    c.literal(3, 0x84471C); c.load(0, 3, size=1); c.cmp(0, 0)
    c.jump("policy_active", "eq"); c.imm(0, 30)
    if experimental_retention: c.imm(4, 11)
    c.jump("policy_latency")
    c.label("policy_active"); c.imm(0, 0)
    if experimental_retention: c.imm(4, 3)
    c.label("policy_latency"); c.call(0x11C68)  # Stack resets manual latency after each suspend.
    if experimental_retention: c.mov(0, 4)
    else: c.imm(0, 3)
    c.call(0x11C80)
    c.label("policy_done"); c.pop(0x10); c.end()

    c.label("suspend_enter")
    c.push(0x10)
    c.literal(3, PHASE); c.load(3, 3, size=1); c.cmp(3, 0); c.jump("enter_vendor", "eq")
    # Level LOW is armed even for short windows. CS stays LOW until READY.
    c.literal(0, 0x202); c.imm(1, 0); c.imm(2, 1); c.call(0xEBB4)
    c.imm(0, 16); c.call(0x11C5C); c.pop(0x10)
    c.label("enter_vendor"); c.call(0x15CC); c.pop(0x10); c.end()

    c.label("sleep_gate")
    c.push(0xF0); c.stack(-4)
    c.mov(4, 0); c.mov(5, 1); c.mov(6, 2); c.mov(7, 3)
    c.literal(3, IRQ_EN); c.load(0, 3, size=1); c.stack_store(0); c.imm(0, 0); c.store(0, 3, size=1)
    c.literal(3, PHASE); c.load(0, 3, size=1); c.cmp(0, 0); c.jump("gate_sleep", "eq")
    c.call("traffic_idle"); c.cmp(0, 0); c.jump("gate_done", "eq")
    c.label("gate_sleep")
    if experimental_retention:
        c.cmp(4, 7); c.jump("gate_call", "ne")
        c.call("retention_save"); c.cmp(0, 0); c.jump("gate_done", "eq")
        c.label("gate_call")
    c.mov(0, 4); c.mov(1, 5); c.mov(2, 6); c.mov(3, 7); c.call(0x3BA8)
    # Actual retention restarts at reset and does not return here. If a pending
    # wake aborts entry, invalidate the snapshot before normal processing.
    if experimental_retention:
        c.literal(3, radio_retention.STATE); c.imm(2, 0); c.store(2, 3)
    c.label("gate_done")
    c.literal(3, IRQ_EN); c.stack_load(2); c.store(2, 3, size=1)
    c.stack(4); c.pop(0xF0); c.end()
    if experimental_retention:
        radio_retention.emit(c)
    else:
        emit_rgb(c, update_wake)
    code = c.finish()
    edits = []
    for site, old, new in ((0x11BE, 0xA968, "activity"), (0x1216, 0xA968, "activity"),
                           (0x103C, 0xE90, "spi_irq"), (0xA3E0, 0x9AEC, "command"),
                           (0xD0D2, 0xCF2C, "policy"), (0x37CC, 0x3BA8, "sleep_gate"),
                           (0x9368, 0x93C4, "sleep_gate"), (0xC9BE, 0xC9C8, "sleep_gate")):
        edits.append((site, branch_link(site, old), branch_link(site, c.labels[new])))
    edits.append((0xC994, struct.pack("<I", 0x15CD), struct.pack("<I", c.labels["suspend_enter"] | 1)))
    if experimental_retention:
        edits.extend(radio_retention.edits(c, branch_link))
    else:
        # Keep the existing service, declaration, handles and UUIDs. The
        # vendor permission routine at 16A38 checks bit 5 for encryption.
        before = struct.pack("<BBIIII", 3, 16, 1, 0x16D8B, 0x8496F4, 0)
        after = struct.pack("<BBIIII", 0x23, 16, 8, 0x16D8B, RGB_VALUE, c.labels["rgb_write"] | 1)
        edits.append((0x17AF6, before, after))
    return code, edits, c.labels
