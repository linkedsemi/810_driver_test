/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Device-level flash throughput helpers shared by the QSPI and SPI NOR
 * sweeps.  See perf_flash_bench.h for the measurement convention.
 */
#include <errno.h>

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>

#include "perf_common.h"
#include "perf_buf.h"
#include "perf_flash_bench.h"

int perf_flash_check_region(const struct device *dev, off_t base, size_t span)
{
	const struct flash_parameters *p = flash_get_parameters(dev);

	if (p == NULL) {
		return -ENODEV;
	}
	if ((size_t)base + span > p->flash_size) {
		return -ENOSPC;
	}

	return 0;
}

int perf_flash_erase_range(const struct device *dev, off_t addr, size_t len)
{
	off_t pos = addr;
	off_t end = addr + (off_t)len;

	while (pos < end) {
		struct flash_pages_info info;
		int ret = flash_get_page_info_by_offs(dev, pos, &info);

		if (ret != 0) {
			return ret;
		}
		ret = flash_erase(dev, info.start_offset, info.size);
		if (ret != 0) {
			return ret;
		}
		pos = info.start_offset + (off_t)info.size;
	}

	return 0;
}

int perf_flash_read_sweep(const struct device *dev, off_t base, size_t dst_off,
			  const char *op, uint8_t seed, size_t max_iters)
{
	for (size_t s = 0; s < ARRAY_SIZE(perf_flash_read_sizes); s++) {
		size_t size = perf_flash_read_sizes[s];
		size_t iters = perf_flash_iters(size);
		uint8_t *dst = perf_buf + dst_off;

		/* Callers on a path that cannot sustain repeated DMA reads
		 * (spif master mode) cap the loop; 0 keeps the byte-derived
		 * default used by the local qspi paths. */
		if (max_iters != 0 && iters > max_iters) {
			iters = max_iters;
		}
		uint64_t t0, t1, total_us;
		int ret;

		ret = perf_flash_erase_range(dev, base, size);
		if (ret != 0) {
			return ret;
		}

		perf_flash_fill(perf_buf, size, seed);
		ret = flash_write(dev, base, perf_buf, size);
		if (ret != 0) {
			return ret;
		}

		/* Warm-up read: keep first-call driver state out of the rate. */
		ret = flash_read(dev, base, dst, size);
		if (ret != 0) {
			return ret;
		}

		t0 = k_cycle_get_64();
		for (size_t i = 0; i < iters; i++) {
			ret = flash_read(dev, base, dst, size);
			if (ret != 0) {
				return ret;
			}
		}
		t1 = k_cycle_get_64();
		total_us = k_cyc_to_us_floor64(t1 - t0);

		if (perf_flash_diff(dst, size, seed) >= 0) {
			return -EIO;
		}

		perf_bytes("flash", op, size, MAX(total_us / iters, 1ULL));
	}

	return 0;
}

int perf_flash_read_sweep_ro(const struct device *dev, off_t base, size_t dst_off,
			     const char *op, size_t max_iters)
{
	for (size_t s = 0; s < ARRAY_SIZE(perf_flash_read_sizes); s++) {
		size_t size = perf_flash_read_sizes[s];
		size_t iters = perf_flash_iters(size);
		uint8_t *dst = perf_buf + dst_off;
		uint64_t t0, t1, total_us;
		int ret;

		if (max_iters != 0 && iters > max_iters) {
			iters = max_iters;
		}

		/* Warm-up read keeps first-call driver state out of the rate. */
		ret = flash_read(dev, base, dst, size);
		if (ret != 0) {
			return ret;
		}

		t0 = k_cycle_get_64();
		for (size_t i = 0; i < iters; i++) {
			ret = flash_read(dev, base, dst, size);
			if (ret != 0) {
				return ret;
			}
		}
		t1 = k_cycle_get_64();
		total_us = k_cyc_to_us_floor64(t1 - t0);

		perf_bytes("flash", op, size, MAX(total_us / iters, 1ULL));
	}

	return 0;
}

int perf_flash_write_page_sweep(const struct device *dev, off_t base,
				size_t src_off, const char *op, uint8_t seed)
{
	const size_t total = PERF_FLASH_PAGE_SIZE * PERF_FLASH_PAGES_PER_TEST;
	uint8_t *src = perf_buf + src_off;
	uint8_t *rb = perf_buf + KB(8);
	uint64_t t0, t1;
	int ret;

	ret = perf_flash_erase_range(dev, base, total);
	if (ret != 0) {
		return ret;
	}

	perf_flash_fill(src, total, seed);

	t0 = k_cycle_get_64();
	for (size_t p = 0; p < PERF_FLASH_PAGES_PER_TEST; p++) {
		off_t off = (off_t)p * PERF_FLASH_PAGE_SIZE;

		ret = flash_write(dev, base + off, src + off, PERF_FLASH_PAGE_SIZE);
		if (ret != 0) {
			return ret;
		}
	}
	t1 = k_cycle_get_64();

	ret = flash_read(dev, base, rb, total);
	if (ret != 0) {
		return ret;
	}
	if (perf_flash_diff(rb, total, seed) >= 0) {
		return -EIO;
	}

	perf_bytes("flash", op, total, k_cyc_to_us_floor64(t1 - t0));

	return 0;
}

int perf_flash_erase_sector(const struct device *dev, off_t base, const char *op)
{
	uint64_t t0, t1;
	int ret;

	t0 = k_cycle_get_64();
	ret = flash_erase(dev, base, PERF_FLASH_SECTOR_SIZE);
	t1 = k_cycle_get_64();
	if (ret != 0) {
		return ret;
	}

	perf_bytes("flash", op, PERF_FLASH_SECTOR_SIZE,
		   k_cyc_to_us_floor64(t1 - t0));

	return 0;
}
