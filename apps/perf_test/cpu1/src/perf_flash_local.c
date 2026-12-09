/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * flash1 throughput on cpu1 itself (direct qspi1 driver, no flash delegation).
 *
 * The cpu2 suite in perf_flash_qspi.c reaches flash1 through the flash
 * delegation client, so its timings include the mbox round trip and cpu1
 * scheduling.  This suite runs the same read/write/erase workload on the
 * server side (cpu1) so the report can compare proxy vs local.
 *
 * Sectors: the delegated suite owns rwfs offsets 0..100 KB.  This local
 * suite uses the 1 MB window, so both can run during one boot without
 * touching the same sectors.
 *
 * The suite name sorts after perf_matrix_* and before perf_trng, so ztest
 * runs it after the long OTBN matrix (cpu2 is normally idle by then) while
 * still leaving the TRNG measurement independent of this traffic.
 */
#include <errno.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/drivers/flash.h>

#include "perf_common.h"
#include "perf_buf.h"
#include "perf_flash_bench.h"

/* Keep the local window at the start of rwfs (the same 0..100 KB the
 * delegated suite uses).  A +1 MB window lands at ~16 MB, which is at/beyond
 * the usable end of this NOR: write-then-readback came back mismatched
 * (-EIO) even on the RAM variant. */
#define LOCAL_BASE       0U
#define LOCAL_READ_OFF   0U
#define LOCAL_WRITE_OFF  KB(64)
#define LOCAL_ERASE_OFF  KB(96)
#define LOCAL_SPAN       (LOCAL_ERASE_OFF + PERF_FLASH_SECTOR_SIZE)

static int area_erase(const struct flash_area *fa, off_t off, size_t len)
{
	size_t sector_len = ROUND_UP(len, PERF_FLASH_SECTOR_SIZE);

	return flash_area_erase(fa, off, sector_len);
}

static int area_read_sweep(const struct flash_area *fa, off_t base,
			   const char *op, uint8_t seed, size_t buf_off)
{
	uint8_t *buf = perf_buf + buf_off;

	for (size_t s = 0; s < ARRAY_SIZE(perf_flash_read_sizes); s++) {
		size_t size = perf_flash_read_sizes[s];
		size_t iters = perf_flash_iters(size);
		uint64_t t0, t1, total_us;
		int ret;

		ret = area_erase(fa, base, size);
		if (ret != 0) {
			return ret;
		}

		perf_flash_fill(buf, size, seed);
		ret = flash_area_write(fa, base, buf, size);
		if (ret != 0) {
			return ret;
		}

		ret = flash_area_read(fa, base, buf, size);
		if (ret != 0) {
			return ret;
		}

		t0 = k_cycle_get_64();
		for (size_t i = 0; i < iters; i++) {
			ret = flash_area_read(fa, base, buf, size);
			if (ret != 0) {
				return ret;
			}
		}
		t1 = k_cycle_get_64();
		total_us = k_cyc_to_us_floor64(t1 - t0);

		if (perf_flash_diff(buf, size, seed) >= 0) {
			return -EIO;
		}

		perf_bytes("flash", op, size, MAX(total_us / iters, 1ULL));
	}

	return 0;
}

static int area_write_page_sweep(const struct flash_area *fa, off_t base,
				 const char *op, uint8_t seed, size_t buf_off)
{
	const size_t total = PERF_FLASH_PAGE_SIZE * PERF_FLASH_PAGES_PER_TEST;
	uint8_t *src = perf_buf + buf_off;
	uint8_t *rb = perf_buf + KB(8);
	uint64_t t0, t1;
	int ret;

	ret = area_erase(fa, base, total);
	if (ret != 0) {
		return ret;
	}

	perf_flash_fill(src, total, seed);

	t0 = k_cycle_get_64();
	for (size_t p = 0; p < PERF_FLASH_PAGES_PER_TEST; p++) {
		off_t off = (off_t)p * PERF_FLASH_PAGE_SIZE;

		ret = flash_area_write(fa, base + off, src + off,
				       PERF_FLASH_PAGE_SIZE);
		if (ret != 0) {
			return ret;
		}
	}
	t1 = k_cycle_get_64();

	ret = flash_area_read(fa, base, rb, total);
	if (ret != 0) {
		return ret;
	}
	if (perf_flash_diff(rb, total, seed) >= 0) {
		return -EIO;
	}

	perf_bytes("flash", op, total, k_cyc_to_us_floor64(t1 - t0));

	return 0;
}

static int area_erase_sector(const struct flash_area *fa, off_t base,
			     const char *op)
{
	uint64_t t0, t1;
	int ret;

	t0 = k_cycle_get_64();
	ret = flash_area_erase(fa, base, PERF_FLASH_SECTOR_SIZE);
	t1 = k_cycle_get_64();
	if (ret != 0) {
		return ret;
	}

	perf_bytes("flash", op, PERF_FLASH_SECTOR_SIZE,
		   k_cyc_to_us_floor64(t1 - t0));

	return 0;
}

static const struct flash_area *open_local(void)
{
	const struct flash_area *fa;

	zassert_ok(flash_area_open(FIXED_PARTITION_ID(rwfs_partition), &fa),
		   "open rwfs partition");
	zassert_true(fa->fa_size >= LOCAL_BASE + LOCAL_SPAN,
		     "rwfs too small for local window: %u bytes",
		     (unsigned int)fa->fa_size);

	return fa;
}

ZTEST(perf_qspi1_local, flash1_local_read_sweep)
{
	const struct flash_area *fa = open_local();
	int ret;

	ret = area_read_sweep(fa, LOCAL_BASE + LOCAL_READ_OFF,
			      "flash1_local_read_sweep", 0x51, 0);
	flash_area_close(fa);
	zassert_ok(ret, "local flash1 read sweep failed: %d", ret);
}

ZTEST(perf_qspi1_local, flash1_local_read_unaligned_sweep)
{
	const struct flash_area *fa = open_local();
	int ret;

	ret = area_read_sweep(fa, LOCAL_BASE + LOCAL_READ_OFF,
			      "flash1_local_read_unaligned_sweep", 0x53, 1);
	flash_area_close(fa);
	zassert_ok(ret, "local flash1 unaligned read sweep failed: %d", ret);
}

ZTEST(perf_qspi1_local, flash1_local_write_page)
{
	const struct flash_area *fa = open_local();
	int ret;

	ret = area_write_page_sweep(fa, LOCAL_BASE + LOCAL_WRITE_OFF,
				    "flash1_local_write_page", 0x52, 0);
	flash_area_close(fa);
	zassert_ok(ret, "local flash1 page write failed: %d", ret);
}

ZTEST(perf_qspi1_local, flash1_local_write_unaligned_page)
{
	const struct flash_area *fa = open_local();
	int ret;

	ret = area_write_page_sweep(fa, LOCAL_BASE + LOCAL_WRITE_OFF,
				    "flash1_local_write_unaligned_page", 0x54, 1);
	flash_area_close(fa);
	zassert_ok(ret, "local flash1 unaligned page write failed: %d", ret);
}

ZTEST(perf_qspi1_local, flash1_local_erase_sector)
{
	const struct flash_area *fa = open_local();
	int ret;

	ret = area_erase_sector(fa, LOCAL_BASE + LOCAL_ERASE_OFF,
				"flash1_local_erase_sector");
	flash_area_close(fa);
	zassert_ok(ret, "local flash1 sector erase failed: %d", ret);
}

ZTEST_SUITE(perf_qspi1_local, NULL, NULL, NULL, NULL, NULL);
