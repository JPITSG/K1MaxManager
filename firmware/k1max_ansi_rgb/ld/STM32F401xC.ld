/* SPDX-License-Identifier: GPL-2.0-or-later
 * Bound all application sections (including initializers) to sectors 0..4.
 * Sector 1 remains QMK EEPROM. Sector 5 has no loadable sections. */
f4xx_flash_size = 128k;
f4xx_ram1_size = 64k;
f4xx_ram2_size = 0;
f4xx_ram4_size = 0;
f4xx_ram5_size = 0;
INCLUDE platforms/chibios/boards/common/ld/stm32f4xx_common.ld
__stage_start__ = ORIGIN(flash2) + LENGTH(flash2);
ASSERT(__stage_start__ == 0x08020000, "K1 staging sector moved")
