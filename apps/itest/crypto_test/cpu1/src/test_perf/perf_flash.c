/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * NOR flash throughput: qspi1 boot flash (test_scratch partition) and qspi2
 * board NOR.
 *
 * Both paths are DESTRUCTIVE to their scratch area.  The qspi1 cases touch
 * only test_scratch (0x080000..0x100000 on the 4 MiB boot flash), the gap
 * between the cpu1 image (ends ~0x051000) and the cpu2 image (starts at
 * 0x100000).  The qspi2 cases use the first 32 KB of the board NOR.
 *
 * Platform prerequisite: the test_scratch_partition child of flash1_partitions
 * is owned by the platform overlay (see NOTES.md); this pack does not add it.
 */
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <zephyr/device.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/drivers/flash.h>
#include <string.h>

#include "perf_common.h"
#include "perf_buf.h"
#include "perf_flash_lock.h"

#define FLASH_SIZE PERF_BUF_SIZE

static void perf_flash_fill(uint8_t seed)
{
	for (size_t i = 0; i < FLASH_SIZE; i++) {
		perf_buf[i] = (uint8_t)(seed + i);
	}
}

/* ---------------------------------------------------- qspi1 (flash_area) */

/* crypto_test cpu1 owns qspi1 directly (the flash delegation client node
 * lives on the cpu2 board), so these cases are local and unconditional.
 * The old perf_test project guarded them with PERF_FLASH_SKIP_DELEGATED
 * because its cpu1 reached qspi1 through the delegation client, which hung
 * (measured 2026-10-29).  That guard is gone here: besides being unnecessary,
 * it made the static case table see only the three flash2 cases, so the three
 * flash1 verdicts would have had no authority-table entry. */

static void meas_flash1_read(void)
{
	const struct flash_area *fa;
	uint64_t t0, t1;

	zassert_equal(flash_area_open(FIXED_PARTITION_ID(test_scratch_partition),
				      &fa),
		      0, "open test_scratch partition");

	t0 = k_cycle_get_64();
	zassert_equal(flash_area_read(fa, 0, perf_buf, FLASH_SIZE), 0,
		      "test_scratch read");
	t1 = k_cycle_get_64();

	flash_area_close(fa);
	perf_bytes("flash", "qspi1_read", FLASH_SIZE,
		   k_cyc_to_us_floor64(t1 - t0));
}

static void meas_flash1_write(void)
{
	const struct flash_area *fa;
	uint64_t t0, t1;

	zassert_equal(flash_area_open(FIXED_PARTITION_ID(test_scratch_partition),
				      &fa),
		      0, "open test_scratch partition");
	zassert_equal(flash_area_erase(fa, 0, FLASH_SIZE), 0,
		      "test_scratch pre-erase");
	perf_flash_fill(0x11);

	t0 = k_cycle_get_64();
	zassert_equal(flash_area_write(fa, 0, perf_buf, FLASH_SIZE), 0,
		      "test_scratch write");
	t1 = k_cycle_get_64();

	flash_area_close(fa);
	perf_bytes("flash", "qspi1_write", FLASH_SIZE,
		   k_cyc_to_us_floor64(t1 - t0));
}

static void meas_flash1_erase(void)
{
	const struct flash_area *fa;
	uint64_t t0, t1;

	zassert_equal(flash_area_open(FIXED_PARTITION_ID(test_scratch_partition),
				      &fa),
		      0, "open test_scratch partition");

	t0 = k_cycle_get_64();
	zassert_equal(flash_area_erase(fa, 0, FLASH_SIZE), 0,
		      "test_scratch erase");
	t1 = k_cycle_get_64();

	flash_area_close(fa);
	perf_bytes("flash", "qspi1_erase", FLASH_SIZE,
		   k_cyc_to_us_floor64(t1 - t0));
}

/* ------------------------------------------------------- qspi2 (flash2) */

static void meas_flash2_read(void)
{
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(flash2));
	uint64_t t0, t1;

	zassert_true(device_is_ready(dev), "flash2 not ready");

	k_mutex_lock(&perf_flash_mutex, K_FOREVER);
	t0 = k_cycle_get_64();
	zassert_equal(flash_read(dev, 0, perf_buf, FLASH_SIZE), 0,
		      "flash2 read");
	t1 = k_cycle_get_64();
	k_mutex_unlock(&perf_flash_mutex);

	perf_bytes("flash", "qspi2_read", FLASH_SIZE,
		   k_cyc_to_us_floor64(t1 - t0));
}

static void meas_flash2_write(void)
{
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(flash2));
	uint64_t t0, t1;

	zassert_true(device_is_ready(dev), "flash2 not ready");

	k_mutex_lock(&perf_flash_mutex, K_FOREVER);
	zassert_equal(flash_erase(dev, 0, FLASH_SIZE), 0, "flash2 pre-erase");
	perf_flash_fill(0x22);
	t0 = k_cycle_get_64();
	zassert_equal(flash_write(dev, 0, perf_buf, FLASH_SIZE), 0,
		      "flash2 write");
	t1 = k_cycle_get_64();
	k_mutex_unlock(&perf_flash_mutex);

	perf_bytes("flash", "qspi2_write", FLASH_SIZE,
		   k_cyc_to_us_floor64(t1 - t0));
}

static void meas_flash2_erase(void)
{
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(flash2));
	uint64_t t0, t1;

	zassert_true(device_is_ready(dev), "flash2 not ready");

	k_mutex_lock(&perf_flash_mutex, K_FOREVER);
	t0 = k_cycle_get_64();
	zassert_equal(flash_erase(dev, 0, FLASH_SIZE), 0, "flash2 erase");
	t1 = k_cycle_get_64();
	k_mutex_unlock(&perf_flash_mutex);

	perf_bytes("flash", "qspi2_erase", FLASH_SIZE,
		   k_cyc_to_us_floor64(t1 - t0));
}

ZTEST(perf_flash, throughput)
{
	meas_flash1_read();
	meas_flash1_write();
	meas_flash1_erase();
	meas_flash2_read();
	meas_flash2_write();
	meas_flash2_erase();
}

ZTEST_SUITE(perf_flash, NULL, NULL, NULL, NULL, NULL);
