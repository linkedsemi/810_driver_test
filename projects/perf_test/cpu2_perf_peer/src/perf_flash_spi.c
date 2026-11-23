/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Flash throughput sweep for the SPI NOR path:
 *   spif3 (SPI filter in master mode) -> spi4 (DW-SPI) -> flash4_0
 *
 * This is the path exercised by projects/spi_spif_test.  The data buffer is
 * moved by 8 bytes for the "unaligned" variants: the DW-SPI write path needs
 * at least 4-byte alignment, so +1 corrupts the first cache line (observed in
 * spi_spif_test); +8 still models a heap buffer that is not cache-line aligned.
 *
 * The read/write/erase dimensions are the ones documented in
 * perf_flash_bench.h (1/4/16/32 KB reads, 256 B page writes, 4 KB sector
 * erase).  The scratch window starts at 2 MiB, above the 1 MiB region used by
 * the standalone spi_spif_test.
 */
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>

#include <spi_filter.h>

#include "perf_flash_bench.h"

#define SPIF_BASE      0x00200000U
#define SPIF_READ_OFF  0U
#define SPIF_WRITE_OFF KB(64)
#define SPIF_ERASE_OFF KB(72)
#define SPIF_SPAN      (SPIF_ERASE_OFF + PERF_FLASH_SECTOR_SIZE)

static const struct device *const spif_dev = DEVICE_DT_GET(DT_ALIAS(spifilter));
static const struct device *const spif_flash_dev = DEVICE_DT_GET(DT_ALIAS(spiflash));

static void *spif_suite_setup(void)
{
	uint8_t tmp[4];

	zassert_true(device_is_ready(spif_dev), "spifilter (spif3) not ready");
	zassert_ok(spif_switch_to_mode(spif_dev, spif_master, spif_pinctrl_master),
		   "switch spif3 to master failed");
	zassert_true(device_is_ready(spif_flash_dev),
		     "spiflash (flash4_0) not ready");

	/* The flash device may have failed its POST_KERNEL init while spif3 was
	 * still a filter.  A read triggers the re-init path enabled by
	 * re-init-support in the overlay, which is also what spi_spif_test
	 * relies on. */
	zassert_ok(flash_read(spif_flash_dev, 0, tmp, sizeof(tmp)),
		   "flash4_0 init read failed");
	zassert_ok(perf_flash_check_region(spif_flash_dev, SPIF_BASE, SPIF_SPAN),
		   "SPI NOR scratch window out of range");

	return NULL;
}

static void spif_suite_teardown(void *data)
{
	ARG_UNUSED(data);
	(void)spif_switch_to_mode(spif_dev, spif_filter, spif_single_passthrough);
}

ZTEST(perf_flash_spi, spif_read_aligned_sweep)
{
	int ret = perf_flash_read_sweep(spif_flash_dev, SPIF_BASE + SPIF_READ_OFF, 0,
					"spif_read_aligned_sweep", 0x51);

	zassert_ok(ret, "SPI NOR aligned read sweep failed: %d", ret);
}

ZTEST(perf_flash_spi, spif_read_unaligned_sweep)
{
	int ret = perf_flash_read_sweep(spif_flash_dev, SPIF_BASE + SPIF_READ_OFF, 8,
					"spif_read_unaligned_sweep", 0x52);

	zassert_ok(ret, "SPI NOR unaligned read sweep failed: %d", ret);
}

ZTEST(perf_flash_spi, spif_write_aligned_page)
{
	int ret = perf_flash_write_page_sweep(spif_flash_dev,
					      SPIF_BASE + SPIF_WRITE_OFF, 0,
					      "spif_write_aligned_page", 0x53);

	zassert_ok(ret, "SPI NOR aligned page write failed: %d", ret);
}

ZTEST(perf_flash_spi, spif_write_unaligned_page)
{
	int ret = perf_flash_write_page_sweep(spif_flash_dev,
					      SPIF_BASE + SPIF_WRITE_OFF, 8,
					      "spif_write_unaligned_page", 0x54);

	zassert_ok(ret, "SPI NOR unaligned page write failed: %d", ret);
}

ZTEST(perf_flash_spi, spif_erase_sector)
{
	int ret = perf_flash_erase_sector(spif_flash_dev, SPIF_BASE + SPIF_ERASE_OFF,
					  "spif_erase_sector");

	zassert_ok(ret, "SPI NOR sector erase failed: %d", ret);
}

ZTEST_SUITE(perf_flash_spi, NULL, spif_suite_setup, NULL, NULL,
	    spif_suite_teardown);
