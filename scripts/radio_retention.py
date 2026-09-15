"""Connected-idle retention support for the pinned TLSR8253 radio image.

This module emits TC32 instructions through radio_sleep.Code. The memory map,
boot/ADC hooks and validation limits are recorded in docs/radio-retention.md.
No vendor state is relocated; upper .data/.bss is copied into retained SRAM.
"""
STATE = 0x845840
COOKIE = 0x3654524B  # KRT6, committed only after the snapshot is complete.
ADC_RESTORE = STATE + 4
SNAPSHOT = STATE + 0x100
UPPER_START, UPPER_END = 0x848900, 0x849C7C
SNAPSHOT_END = SNAPSHOT + UPPER_END - UPPER_START
assert SNAPSHOT_END <= 0x847A00  # Vendor settings/SPI buffers begin here.

# Only readable/writable configuration, never data ports, W1C status, RF/DMA
# queues or timer counters. Restore OUT before OEN/function to avoid glitches.
GPIO_REGS = []
for group in range(5):
    offsets = (3, 2, 4, 6, 7) if group in (1, 2) else (3, 1, 2, 4, 5, 6, 7)
    GPIO_REGS += [0x800580 + group * 8 + offset for offset in offsets]
GPIO_REGS += list(range(0x8005A8, 0x8005B0)) + [0x8005B5, 0x8005B6, 0x8005B7]
SPI_REGS = [0x800009, 0x80000B, 0x8000E0, 0x8000E1, 0x8000E2, 0x8000E3, 0x80000A]
REGS = GPIO_REGS + SPI_REGS + [0x800640, 0x800641, 0x800642]
ANALOG_REGS = [0xBD, 0xBF, 0xC0, 0xC2]  # PB/PC input enable and drive strength.
REG_SNAPSHOT = STATE + 8
assert REG_SNAPSHOT + len(REGS) + len(ANALOG_REGS) < SNAPSHOT


def emit(c):
    # r0=destination, r1=source. Copy precisely 4,988 bytes. Transfer four words
    # at once to reduce wake overhead; preserve the callee-saved scratch regs.
    c.label("retention_copy")
    c.push(0x70, lr=False)
    # 311 blocks of 16 bytes, followed by 12 bytes.
    c.literal(2, (UPPER_END - UPPER_START) // 16)
    c.label("retention_copy_loop")
    c.multiple(1, 0x78, load=True); c.multiple(0, 0x78)
    c.imm(3, 1); c.subreg(2, 2, 3); c.cmp(2, 0)
    c.jump("retention_copy_loop", "ne")
    for offset in range(0, (UPPER_END - UPPER_START) % 16, 4):
        c.load(3, 1, offset); c.store(3, 0, offset)
    c.pop(0x70, pc=False); c.ret(); c.end()

    # Runs inside sleep_gate with IRQs disabled, only for requested LOW32K.
    c.label("retention_save")
    c.push(0x30)
    c.literal(4, STATE); c.imm(0, 0); c.store(0, 4)
    for address, expected in ((0x849C79, 2), (0x84462C, 5), (0x84471C, 1), (0x844087, 0)):
        c.literal(3, address); c.load(0, 3, size=1); c.cmp(0, expected)
        label = "retention_guard_" + hex(address)
        c.jump(label, "eq"); c.imm(0, 0); c.pop(0x30); c.label(label)
    for address, size in ((0x8496FA, 1), (0x84452C, 4), (0x844714, 4), (0x849788, 4)):
        c.literal(3, address); c.load(0, 3, size=size); c.cmp(0, 0)
        label = "retention_guard_" + hex(address)
        c.jump(label, "eq"); c.imm(0, 0); c.pop(0x30); c.label(label)
    c.literal(0, SNAPSHOT); c.literal(1, UPPER_START); c.call("retention_copy")
    c.literal(5, REG_SNAPSHOT)
    # Keep literals in short pools by splitting the straight-line sections.
    for i, address in enumerate(REGS):
        c.literal(3, address); c.load(0, 3, size=1); c.store(0, 5, size=1); c.add(5, 1)
        if i % 20 == 19:
            label = "retention_save_regs_" + str(i)
            c.jump(label); c.end(); c.label(label)
    for address in ANALOG_REGS:
        c.imm(0, address); c.call(0x1858); c.store(0, 5, size=1); c.add(5, 1)
    # CS may fall during the copy. Abort while the snapshot is still invalid.
    c.call("traffic_idle"); c.cmp(0, 0); c.jump("retention_save_no", "eq")
    c.literal(0, COOKIE); c.store(0, 4); c.imm(0, 1); c.pop(0x30)
    c.label("retention_save_no"); c.imm(0, 0); c.pop(0x30); c.end()

    # cpu_wakeup_init identifies physical retention wake before restoring RAM.
    # Its freshly computed wake-status word must survive the snapshot restore.
    # Normal boot clears our cookie and otherwise follows the original path.
    c.label("retention_boot")
    c.push(0x30); c.call(0x1E70)
    c.literal(4, 0x849C68); c.load(5, 4); c.load(0, 4, size=1)
    c.cmp(0, 0); c.jump("retention_boot_cold", "eq")
    c.literal(3, STATE); c.load(0, 3); c.literal(1, COOKIE); c.cmpreg(0, 1)
    c.jump("retention_boot_invalid", "ne")
    c.literal(0, UPPER_START); c.literal(1, SNAPSHOT); c.call("retention_copy")
    c.store(5, 4); c.pop(0x30)
    c.label("retention_boot_invalid")
    # An uncommitted snapshot cannot reconstruct a connection. Force a normal
    # reboot with the original SDK reset routine, never use uninitialized RAM.
    c.imm(0, 0); c.call(0x1DBC); c.jump("retention_boot_invalid")
    c.label("retention_boot_cold")
    c.literal(3, STATE); c.imm(0, 0); c.store(0, 3); c.store(0, 3, 4)
    c.pop(0x30); c.end()

    # The original user_init_deepRetn calls basic MCU init/RF power before this
    # hook and enables IRQs afterwards. Restore board hardware before READY.
    c.label("retention_recover")
    c.push(0x30)
    c.literal(4, STATE); c.imm(0, 1); c.store(0, 4, 4)
    c.call(0xB90C)  # ADC hardware only: adc_tail bypasses filter re-seeding.
    c.literal(5, REG_SNAPSHOT)
    for i, address in enumerate(REGS):
        c.load(0, 5, size=1); c.literal(3, address); c.store(0, 3, size=1); c.add(5, 1)
        if i % 20 == 19:
            label = "retention_restore_regs_" + str(i)
            c.jump(label); c.end(); c.label(label)
    for address in ANALOG_REGS:
        c.imm(0, address); c.load(1, 5, size=1); c.call(0x1898); c.add(5, 1)
    c.call(0x3BAC)  # Existing link-layer retention recovery, including wake tick.
    c.imm(0, 0); c.store(0, 4); c.pop(0x30); c.end()

    # At B9CA the ADC initializer has finished its hardware writes, but has not
    # cleared the battery filter or performed any new measurements. The hook
    # either returns from B90C's own stack frame, or replays displaced code.
    c.label("retention_adc_tail")
    c.literal(5, ADC_RESTORE); c.load(3, 5); c.cmp(3, 0)
    c.jump("retention_adc_normal", "eq")
    c.imm(3, 0); c.store(3, 5); c.pop(0x30)
    c.label("retention_adc_normal")
    c.literal(5, 0x844544); c.imm(3, 0); c.ret(); c.end()

    # Startup runs again after retention. Keep both maintenance clocks: the
    # outer 80 ms task cadence and the battery task's own one-second timer.
    c.label("retention_battery_init")
    c.push(0x10); c.literal(3, 0x849C60); c.load(0, 3); c.cmp(0, 0)
    c.jump("retention_battery_init_done", "ne"); c.call(0xBA18)
    c.label("retention_battery_init_done"); c.pop(0x10); c.end()

    # Replaces the initial timestamp store plus following stack load. No push:
    # the displaced load must still address main's frame, not a wrapper frame.
    c.label("retention_maintenance_init")
    c.literal(0, 0x849C60); c.load(0, 0); c.cmp(0, 0)
    c.jump("retention_maintenance_keep", "ne"); c.store(3, 5, 28)
    c.label("retention_maintenance_keep"); c.stack_load(1, 4); c.ret(); c.end()


def edits(c, branch_link):
    return [
        (0x10EC, branch_link(0x10EC, 0x1E70), branch_link(0x10EC, c.labels["retention_boot"])),
        (0x168E, branch_link(0x168E, 0x3BAC), branch_link(0x168E, c.labels["retention_recover"])),
        (0xB9CA, bytes.fromhex("110d00a3"), branch_link(0xB9CA, c.labels["retention_adc_tail"])),
        (0x1172, branch_link(0x1172, 0xBA18), branch_link(0x1172, c.labels["retention_battery_init"])),
        (0x1186, bytes.fromhex("eb510139"), branch_link(0x1186, c.labels["retention_maintenance_init"])),
    ]
