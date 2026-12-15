/* SPDX-License-Identifier: GPL-2.0-or-later */
ENTRY(boot_reset)
MEMORY {
    loader (rx) : ORIGIN = 0x08000000, LENGTH = 0x3F00
}
SECTIONS {
    .vectors : { KEEP(*(.vectors)) } > loader
    .text : { *(.text*) *(.rodata*) } > loader
    .forbidden : { *(.data*) *(.bss*) *(COMMON) } > loader
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment*) *(.note*) }
}
ASSERT(SIZEOF(.forbidden) == 0, "Loader must be stateless before C runtime")
