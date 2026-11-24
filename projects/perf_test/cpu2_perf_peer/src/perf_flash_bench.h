/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared helpers for the flash throughput sweeps (qspi1 / qspi2 / spi-NOR).
 *
 * The pattern is address-derived so a whole region can be verified without a
 * second reference buffer: the same generator writes the data before the
 * measurement and checks the data read back afterwards.
 *
 * The device-level helpers return an errno value instead of asserting, so a
 * caller that holds perf_flash_mutex can release it before reporting.
 */
#ifndef PERF_FLASH_BENCH_H
#define PERF_FLASH_BENCH_H

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/sys/util.h>
#include <stddef.h>
#include <stdint.h>

#define PERF_FLASH_PAGE_SIZE      256U
#define PERF_FLASH_SECTOR_SIZE    4096U
#define PERF_FLASH_PAGES_PER_TEST 16U

/* 256 KB of traffic per measurement keeps the average meaningful even for
 * the 1 KB operation, while the reported time stays a per-call average. */
#define PERF_FLASH_BENCH_BYTES KB(256)

/* Flash data levels requested by the 2026-11 review: byte, page, 1 KB,
 * sector.  Larger sweeps repeat the same transfer cost without new
 * information for this NOR. */
static const size_t perf_flash_read_sizes[] = { 1, 256, KB(1), KB(4) };

static inline uint8_t perf_flash_pat(size_t off, uint8_t seed)
{
	return (uint8_t)(seed + off * 7U + (off >> 3));
}

static inline void perf_flash_fill(uint8_t *buf, size_t len, uint8_t seed)
{
	for (size_t i = 0; i < len; i++) {
		buf[i] = perf_flash_pat(i, seed);
	}
}

/* Returns the first mismatching index, -1 when the whole range matches. */
static inline int perf_flash_diff(const uint8_t *buf, size_t len, uint8_t seed)
{
	for (size_t i = 0; i < len; i++) {
		if (buf[i] != perf_flash_pat(i, seed)) {
			return (int)i;
		}
	}
	return -1;
}

static inline size_t perf_flash_iters(size_t len)
{
	size_t n = MAX(len, 1U);
	size_t iters = (size_t)PERF_FLASH_BENCH_BYTES / n;

	return MAX(iters, 1U);
}

/* -ENODEV if parameters are unavailable, -ENOSPC if the region does not fit. */
int perf_flash_check_region(const struct device *dev, off_t base, size_t span);

/* Erase the pages covering [addr, addr + len). */
int perf_flash_erase_range(const struct device *dev, off_t addr, size_t len);

/*
 * Prepare the read region, then time repeated reads into perf_buf + dst_off.
 * Emits one PERF line per size with bytes=<per-call size> and the average
 * per-call time.
 */
int perf_flash_read_sweep(const struct device *dev, off_t base, size_t dst_off,
			  const char *op, uint8_t seed, size_t max_iters);

/* Read-only sweep: no erase/program before reading.  Used by SPIf, where a
 * read issued right after a program on this path times out (-116); the
 * reference spi_spif_test read sweep is read-only too. */
int perf_flash_read_sweep_ro(const struct device *dev, off_t base, size_t dst_off,
			     const char *op, size_t max_iters);

/* Erase a 4 KB window, then time 16 page-sized (256 B) program calls. */
int perf_flash_write_page_sweep(const struct device *dev, off_t base,
				size_t src_off, const char *op, uint8_t seed);

int perf_flash_erase_sector(const struct device *dev, off_t base, const char *op);

#endif /* PERF_FLASH_BENCH_H */
