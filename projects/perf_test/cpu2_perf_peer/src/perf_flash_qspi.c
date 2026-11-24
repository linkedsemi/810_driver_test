/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Flash throughput sweeps for the two QSPI NOR paths.
 *
 *   flash1: qspi1 boot flash, rwfs partition (128 KB).  Destructive to rwfs,
 *           safe here because the 2os image runs from RAM.
 *   flash2: qspi2 board NOR, scratch window at 0x20000.
 *
 * Read is measured at 1/4/16/32 KB per call.  Each measurement loops enough
 * calls to move ~256 KB and reports the average per-call time, so PERF's
 * bytes= field is the requested operation size (same convention as the crypto
 * suites).  Write uses the 256 B NOR page (16 pages = 4 KB, erased before the
 * timed part).  Erase uses the 4 KB sector.
 *
 * "Unaligned" moves the data buffer by one byte (perf_buf + 1).  qspi_ls takes
 * dat_offset = buf & 0x3, so this exercises the STIG first-word partial
 * read/write path while the flash address itself stays page/sector aligned.
 *
 * flash2 is also driven by the cpu2 flash-proxy thread (offset 0x10000), so
 * every flash2 test holds perf_flash_mutex for its whole run.
 */
#include <errno.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <zephyr/device.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/drivers/flash.h>

#include "perf_common.h"
#include "perf_buf.h"
#include "perf_flash_bench.h"
#include "perf_flash_lock.h"

/* flash2 scratch window: legacy perf_flash uses 0..32 KB, the cpu2 proxy
 * uses 0x10000..0x11000.  Keep the sweep above both. */
#define QSPI2_BASE     0x00020000U
#define QSPI2_READ_OFF 0U
#define QSPI2_WRITE_OFF KB(64)
#define QSPI2_ERASE_OFF KB(72)
#define QSPI2_SPAN     (QSPI2_ERASE_OFF + PERF_FLASH_SECTOR_SIZE)

/* Same partition-relative split for the 128 KB rwfs partition. */
#define QSPI1_READ_OFF  0U
#define QSPI1_WRITE_OFF KB(64)
#define QSPI1_ERASE_OFF KB(96)

/* ---------------------------------------------------------------- flash1 */

#if !defined(PERF_FLASH_SKIP_DELEGATED)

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

ZTEST(perf_flash_qspi1, flash1_read_sweep)
{
	const struct flash_area *fa;
	int ret;

	zassert_ok(flash_area_open(FIXED_PARTITION_ID(rwfs_partition), &fa),
		   "open rwfs partition");
	zassert_true(fa->fa_size >= QSPI1_WRITE_OFF,
		     "rwfs too small: %u bytes", (unsigned int)fa->fa_size);

	ret = area_read_sweep(fa, QSPI1_READ_OFF, "flash1_read_sweep", 0x31, 0);
	flash_area_close(fa);
	zassert_ok(ret, "flash1 read sweep failed: %d", ret);
}

ZTEST(perf_flash_qspi1, flash1_read_unaligned_sweep)
{
	const struct flash_area *fa;
	int ret;

	zassert_ok(flash_area_open(FIXED_PARTITION_ID(rwfs_partition), &fa),
		   "open rwfs partition");
	zassert_true(fa->fa_size >= QSPI1_WRITE_OFF,
		     "rwfs too small: %u bytes", (unsigned int)fa->fa_size);

	ret = area_read_sweep(fa, QSPI1_READ_OFF, "flash1_read_unaligned_sweep",
			      0x33, 1);
	flash_area_close(fa);
	zassert_ok(ret, "flash1 unaligned read sweep failed: %d", ret);
}

ZTEST(perf_flash_qspi1, flash1_write_page)
{
	const struct flash_area *fa;
	int ret;

	zassert_ok(flash_area_open(FIXED_PARTITION_ID(rwfs_partition), &fa),
		   "open rwfs partition");
	zassert_true(fa->fa_size >= QSPI1_WRITE_OFF + KB(4),
		     "rwfs too small: %u bytes", (unsigned int)fa->fa_size);

	ret = area_write_page_sweep(fa, QSPI1_WRITE_OFF, "flash1_write_page", 0x32, 0);
	flash_area_close(fa);
	zassert_ok(ret, "flash1 page write failed: %d", ret);
}

ZTEST(perf_flash_qspi1, flash1_write_unaligned_page)
{
	const struct flash_area *fa;
	int ret;

	zassert_ok(flash_area_open(FIXED_PARTITION_ID(rwfs_partition), &fa),
		   "open rwfs partition");
	zassert_true(fa->fa_size >= QSPI1_WRITE_OFF + KB(4),
		     "rwfs too small: %u bytes", (unsigned int)fa->fa_size);

	ret = area_write_page_sweep(fa, QSPI1_WRITE_OFF,
				    "flash1_write_unaligned_page", 0x34, 1);
	flash_area_close(fa);
	zassert_ok(ret, "flash1 unaligned page write failed: %d", ret);
}

ZTEST(perf_flash_qspi1, flash1_erase_sector)
{
	const struct flash_area *fa;
	int ret;

	zassert_ok(flash_area_open(FIXED_PARTITION_ID(rwfs_partition), &fa),
		   "open rwfs partition");
	zassert_true(fa->fa_size >= QSPI1_ERASE_OFF + PERF_FLASH_SECTOR_SIZE,
		     "rwfs too small: %u bytes", (unsigned int)fa->fa_size);

	ret = area_erase_sector(fa, QSPI1_ERASE_OFF, "flash1_erase_sector");
	flash_area_close(fa);
	zassert_ok(ret, "flash1 sector erase failed: %d", ret);
}

ZTEST_SUITE(perf_flash_qspi1, NULL, NULL, NULL, NULL, NULL);

#endif /* !PERF_FLASH_SKIP_DELEGATED */

/* ---------------------------------------------------------------- flash2 */

/* qspi2/flash2 may be disabled for the spif -116 resource bisection
 * (PERF_DIAG_QSPI2_OFF in app.overlay).  Guard on the DT status so the device
 * reference and suite are compiled out when flash2 is absent. */
#if DT_NODE_HAS_STATUS(DT_NODELABEL(flash2), okay)

static const struct device *flash2_dev(void)
{
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(flash2));

	zassert_true(device_is_ready(dev), "flash2 not ready");
	return dev;
}

ZTEST(perf_flash_qspi2, flash2_read_aligned_sweep)
{
	const struct device *dev = flash2_dev();
	int ret;

	zassert_ok(perf_flash_check_region(dev, QSPI2_BASE, QSPI2_SPAN),
		   "flash2 region out of range");
	k_mutex_lock(&perf_flash_mutex, K_FOREVER);
	ret = perf_flash_read_sweep(dev, QSPI2_BASE + QSPI2_READ_OFF, 0,
				    "flash2_read_aligned_sweep", 0x41, 0);
	k_mutex_unlock(&perf_flash_mutex);
	zassert_ok(ret, "flash2 aligned read sweep failed: %d", ret);
}

ZTEST(perf_flash_qspi2, flash2_read_unaligned_sweep)
{
	const struct device *dev = flash2_dev();
	int ret;

	zassert_ok(perf_flash_check_region(dev, QSPI2_BASE, QSPI2_SPAN),
		   "flash2 region out of range");
	k_mutex_lock(&perf_flash_mutex, K_FOREVER);
	ret = perf_flash_read_sweep(dev, QSPI2_BASE + QSPI2_READ_OFF, 1,
				    "flash2_read_unaligned_sweep", 0x42, 0);
	k_mutex_unlock(&perf_flash_mutex);
	zassert_ok(ret, "flash2 unaligned read sweep failed: %d", ret);
}

ZTEST(perf_flash_qspi2, flash2_write_aligned_page)
{
	const struct device *dev = flash2_dev();
	int ret;

	zassert_ok(perf_flash_check_region(dev, QSPI2_BASE, QSPI2_SPAN),
		   "flash2 region out of range");
	k_mutex_lock(&perf_flash_mutex, K_FOREVER);
	ret = perf_flash_write_page_sweep(dev, QSPI2_BASE + QSPI2_WRITE_OFF, 0,
					  "flash2_write_aligned_page", 0x43);
	k_mutex_unlock(&perf_flash_mutex);
	zassert_ok(ret, "flash2 aligned page write failed: %d", ret);
}

ZTEST(perf_flash_qspi2, flash2_write_unaligned_page)
{
	const struct device *dev = flash2_dev();
	int ret;

	zassert_ok(perf_flash_check_region(dev, QSPI2_BASE, QSPI2_SPAN),
		   "flash2 region out of range");
	k_mutex_lock(&perf_flash_mutex, K_FOREVER);
	ret = perf_flash_write_page_sweep(dev, QSPI2_BASE + QSPI2_WRITE_OFF, 1,
					  "flash2_write_unaligned_page", 0x44);
	k_mutex_unlock(&perf_flash_mutex);
	zassert_ok(ret, "flash2 unaligned page write failed: %d", ret);
}

ZTEST(perf_flash_qspi2, flash2_erase_sector)
{
	const struct device *dev = flash2_dev();
	int ret;

	zassert_ok(perf_flash_check_region(dev, QSPI2_BASE, QSPI2_SPAN),
		   "flash2 region out of range");
	k_mutex_lock(&perf_flash_mutex, K_FOREVER);
	ret = perf_flash_erase_sector(dev, QSPI2_BASE + QSPI2_ERASE_OFF,
				      "flash2_erase_sector");
	k_mutex_unlock(&perf_flash_mutex);
	zassert_ok(ret, "flash2 sector erase failed: %d", ret);
}

ZTEST_SUITE(perf_flash_qspi2, NULL, NULL, NULL, NULL, NULL);

#endif /* DT_NODE_HAS_STATUS(DT_NODELABEL(flash2), okay) */
