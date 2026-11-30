/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cpu2-only linker fragment: move read-only data out of the sram_ro (ROM)
 * span into the sram (RAM) span. LMA == VMA in RAM, so the bytes stay part of
 * the contiguous image copied by CPU1 boot_cpu2() and no runtime copy is
 * needed.
 *
 * MUST be inserted at ROM_SECTIONS (before the generic .rodata output section)
 * so it preempts the *( .rodata.* ) wildcard; a snippet placed after that
 * wildcard (RAM_SECTIONS/DATA_SECTIONS) matches nothing.
 *
 * Contents (measured from zephyr.map / object section sizes):
 *   ecp_curves.c.obj      mbedtls P-256/P-384 curve tables   ~5.8 KiB
 *   itest_logic.c.obj     itest logical-case catalog + str     ~20.4 KiB
 *   spif_test.c.obj       spi_spif test strings                ~12.6 KiB
 *   i2cf_test.c.obj       i2cf test strings                    ~10.7 KiB
 */
SECTION_PROLOGUE(.rodata_ram_sram,,)
{
	__rodata_ram_sram_start = .;
	/* mbedtls ECP curve tables (P-256 / P-384 / SM2 subset) */
	KEEP(*libmbedTLSBase.a:ecp_curves.c.obj(.rodata*))
	/* itest framework logical-case catalog (rodata.cases + name strings) */
	KEEP(*libapp.a:itest_logic.c.obj(.rodata*))
	/* large test-package string/table blocks (functional content unchanged) */
	KEEP(*libapp.a:spif_test.c.obj(.rodata*))
	KEEP(*libapp.a:i2cf_test.c.obj(.rodata*))
	. = ALIGN(4);
	__rodata_ram_sram_end = .;
} GROUP_LINK_IN(RAM)

__rodata_ram_sram_size = __rodata_ram_sram_end - __rodata_ram_sram_start;
__rodata_ram_sram_load_start = LOADADDR(.rodata_ram_sram);
