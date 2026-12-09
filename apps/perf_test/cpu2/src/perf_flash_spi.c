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
#include <zephyr/sys/printk.h>
#include <zephyr/ztest.h>
#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/drivers/dma.h>

#include <spi_filter.h>

#include "perf_flash_bench.h"

#define SPIF_BASE      0x00200000U
#define SPIF_READ_OFF  0U
#define SPIF_WRITE_OFF KB(64)
#define SPIF_ERASE_OFF KB(72)
#define SPIF_SPAN      (SPIF_ERASE_OFF + PERF_FLASH_SECTOR_SIZE)

static const struct device *const spif_dev = DEVICE_DT_GET(DT_ALIAS(spifilter));
static const struct device *const spif_flash_dev = DEVICE_DT_GET(DT_ALIAS(spiflash));

/* The DW DMA channel used by spi4 is left in DW_DMA_ACTIVE after an SPIF
 * transfer (same root cause documented in apps/itest test_dma).  Reclaim it
 * before every spif test, otherwise the next dma_config() fails with -EBUSY
 * and the transfer waits forever. */
static void spif_dma_reclaim(void)
{
	const struct device *dma = DEVICE_DT_GET(DT_NODELABEL(dmac2));

	if (!device_is_ready(dma)) {
		return;
	}
	(void)dma_stop(dma, 6);   /* spi4, see the overlay dmas */
}

/* Diagnostic (spif -116 resource bisection): the DW-SPI RX DMA destination
 * must be a DMA-reachable buffer.  Read into a 32-byte aligned static buffer
 * instead of the suite-setup stack frame, so a stack-address attribute problem
 * can be told apart from a peripheral-resource conflict.  The stack `tmp` is
 * kept only to report its address for the record. */
static uint8_t spif_setup_buf[4] __aligned(32);

/* Diagnostic: read the DW-DMA (dmac2) channel 6 registers right after the spif
 * RX transfer times out.  The spi_dw RX path (drivers/spi/spi_dw.c) only logs
 * "-ETIMEDOUT" and does not dma_stop() the channel, so the registers still hold
 * the stuck transfer: SAR/DAR/CTL say whether it started, DSR/ChEnReg/STATUS
 * say whether it ever completed.  Offsets from
 * zephyr/drivers/dma/dma_dw_common.h (DW_CH_SIZE = 0x58). */
#define PERF_DIAG_DMAC2_BASE   0x40042000UL
#define PERF_DIAG_DW_CH_SIZE   0x58U
#define PERF_DIAG_SPI4_DMA_CH  6U

static uint32_t spif_dma_reg(uint32_t off)
{
	return *(volatile uint32_t *)(uintptr_t)(PERF_DIAG_DMAC2_BASE + off);
}

static void spif_dump_dma_ch6(void)
{
	uint32_t c = PERF_DIAG_SPI4_DMA_CH * PERF_DIAG_DW_CH_SIZE;

	printk("PERF_DIAG dmac2 ch6: SAR=%08x DAR=%08x LLP=%08x "
	       "CTL_LO=%08x CTL_HI=%08x CFG_LO=%08x CFG_HI=%08x DSR=%08x\n",
	       spif_dma_reg(0x0000 + c), spif_dma_reg(0x0008 + c),
	       spif_dma_reg(0x0010 + c), spif_dma_reg(0x0018 + c),
	       spif_dma_reg(0x001C + c), spif_dma_reg(0x0040 + c),
	       spif_dma_reg(0x0044 + c), spif_dma_reg(0x0050 + c));
	printk("PERF_DIAG dmac2: ChEnReg=%08x STATUS_TFR=%08x STATUS_BLOCK=%08x "
	       "STATUS_ERR=%08x RAW_ERR=%08x INTR_STATUS=%08x\n",
	       spif_dma_reg(0x03A0), spif_dma_reg(0x02E8),
	       spif_dma_reg(0x02F0), spif_dma_reg(0x0308),
	       spif_dma_reg(0x02E0), spif_dma_reg(0x0360));
}

static void *spif_suite_setup(void)
{
	uint8_t tmp[4];

	/* qspi2 (flash2) may have left dmac2 ch6 ACTIVE; reclaim it before the
	 * first spi4 transfer, otherwise the init read in this setup fails. */
	spif_dma_reclaim();

	zassert_true(device_is_ready(spif_dev), "spifilter (spif3) not ready");
	zassert_ok(spif_switch_to_mode(spif_dev, spif_master, spif_pinctrl_master),
		   "switch spif3 to master failed");
	zassert_true(device_is_ready(spif_flash_dev),
		     "spiflash (flash4_0) not ready");

	printk("PERF_DIAG spif_setup: stack_tmp=%p static_buf=%p\n",
	       (void *)tmp, (void *)spif_setup_buf);

	/* The flash device may have failed its POST_KERNEL init while spif3 was
	 * still a filter.  A read triggers the re-init path enabled by
	 * re-init-support in the overlay, which is also what spi_spif_test
	 * relies on. */
	int ret = flash_read(spif_flash_dev, 0, spif_setup_buf,
			     sizeof(spif_setup_buf));

	if (ret != 0) {
		printk("PERF_DIAG flash_read(spif) returned %d\n", ret);
		spif_dump_dma_ch6();
	}
	zassert_ok(ret, "flash4_0 init read failed");
	zassert_ok(perf_flash_check_region(spif_flash_dev, SPIF_BASE, SPIF_SPAN),
		   "SPI NOR scratch window out of range");

	return NULL;
}

static void spif_suite_teardown(void *data)
{
	ARG_UNUSED(data);
	(void)spif_switch_to_mode(spif_dev, spif_filter, spif_single_passthrough);
}

ZTEST(perf_0flash_spi, spif_read_aligned_sweep)
{
	int ret = perf_flash_read_sweep_ro(spif_flash_dev,
					   SPIF_BASE + SPIF_READ_OFF, 0,
					   "spif_read_aligned_sweep", 0);

	zassert_ok(ret, "SPI NOR aligned read sweep failed: %d", ret);
}

ZTEST(perf_0flash_spi, spif_read_unaligned_sweep)
{
	int ret = perf_flash_read_sweep_ro(spif_flash_dev,
					   SPIF_BASE + SPIF_READ_OFF, 8,
					   "spif_read_unaligned_sweep", 0);

	zassert_ok(ret, "SPI NOR unaligned read sweep failed: %d", ret);
}

ZTEST(perf_0flash_spi, spif_write_aligned_page)
{
	int ret = perf_flash_write_page_sweep(spif_flash_dev,
					      SPIF_BASE + SPIF_WRITE_OFF, 0,
					      "spif_write_aligned_page", 0x53);

	zassert_ok(ret, "SPI NOR aligned page write failed: %d", ret);
}

ZTEST(perf_0flash_spi, spif_write_unaligned_page)
{
	int ret = perf_flash_write_page_sweep(spif_flash_dev,
					      SPIF_BASE + SPIF_WRITE_OFF, 8,
					      "spif_write_unaligned_page", 0x54);

	zassert_ok(ret, "SPI NOR unaligned page write failed: %d", ret);
}

ZTEST(perf_0flash_spi, spif_erase_sector)
{
	int ret = perf_flash_erase_sector(spif_flash_dev, SPIF_BASE + SPIF_ERASE_OFF,
					  "spif_erase_sector");

	zassert_ok(ret, "SPI NOR sector erase failed: %d", ret);
}

ZTEST_SUITE(perf_0flash_spi, NULL, spif_suite_setup, NULL, NULL,
	    spif_suite_teardown);
