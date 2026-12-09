/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * NOR flash throughput: qspi1 boot flash (rwfs partition) and qspi2 board NOR.
 *
 * Both paths are DESTRUCTIVE to their scratch area.  This project runs 2os
 * from RAM, so qspi1 writes do not touch the running image; they only overwrite
 * the rwfs partition.  qspi2 uses the first 32 KB of the board NOR.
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

/* Basic flash point measurement at one sector; the sweeps cover
 * 1 B / 256 B / 1 KB / 4 KB. */
#define FLASH_SIZE KB(4)

static void perf_flash_fill(uint8_t seed)
{
	for (size_t i = 0; i < FLASH_SIZE; i++) {
		perf_buf[i] = (uint8_t)(seed + i);
	}
}

/* ---------------------------------------------------- qspi1 (flash_area) */

/* In the integrated image this core reaches qspi1 through the flash
 * delegation client, and that path hangs (measured 2026-10-29: the request is
 * never answered, the case waits out the 200 s delegation timeout and is
 * aborted by the 120 s case watchdog).  Keep the three delegated cases out of
 * the integrated build; the standalone perf_test project still covers them
 * (there qspi1 is local). */
#if !defined(PERF_FLASH_SKIP_DELEGATED)

ZTEST(perf_flash, flash1_read)
{
	const struct flash_area *fa;
	uint64_t t0, t1;

	zassert_equal(flash_area_open(FIXED_PARTITION_ID(rwfs_partition), &fa),
		      0, "open rwfs partition");

	t0 = k_cycle_get_64();
	zassert_equal(flash_area_read(fa, 0, perf_buf, FLASH_SIZE), 0,
		      "rwfs read");
	t1 = k_cycle_get_64();

	flash_area_close(fa);
	perf_bytes("flash", "qspi1_read", FLASH_SIZE,
		   k_cyc_to_us_floor64(t1 - t0));
}

ZTEST(perf_flash, flash1_write)
{
	const struct flash_area *fa;
	uint64_t t0, t1;

	zassert_equal(flash_area_open(FIXED_PARTITION_ID(rwfs_partition), &fa),
		      0, "open rwfs partition");
	zassert_equal(flash_area_erase(fa, 0, FLASH_SIZE), 0, "rwfs pre-erase");
	perf_flash_fill(0x11);

	t0 = k_cycle_get_64();
	zassert_equal(flash_area_write(fa, 0, perf_buf, FLASH_SIZE), 0,
		      "rwfs write");
	t1 = k_cycle_get_64();

	flash_area_close(fa);
	perf_bytes("flash", "qspi1_write", FLASH_SIZE,
		   k_cyc_to_us_floor64(t1 - t0));
}

ZTEST(perf_flash, flash1_erase)
{
	const struct flash_area *fa;
	uint64_t t0, t1;

	zassert_equal(flash_area_open(FIXED_PARTITION_ID(rwfs_partition), &fa),
		      0, "open rwfs partition");

	t0 = k_cycle_get_64();
	zassert_equal(flash_area_erase(fa, 0, FLASH_SIZE), 0, "rwfs erase");
	t1 = k_cycle_get_64();

	flash_area_close(fa);
	perf_bytes("flash", "qspi1_erase", FLASH_SIZE,
		   k_cyc_to_us_floor64(t1 - t0));
}

#endif /* !PERF_FLASH_SKIP_DELEGATED */

/* ------------------------------------------------------- qspi2 (flash2) */

/* qspi2/flash2 may be disabled for the spif -116 resource bisection
 * (PERF_DIAG_QSPI2_OFF in app.overlay).  Guard on the DT status so the device
 * reference is compiled out when flash2 is absent, instead of failing to
 * link against a non-instantiated device. */
#if DT_NODE_HAS_STATUS(DT_NODELABEL(flash2), okay)

ZTEST(perf_flash, flash2_read)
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

ZTEST(perf_flash, flash2_write)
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

ZTEST(perf_flash, flash2_erase)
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

#endif /* DT_NODE_HAS_STATUS(DT_NODELABEL(flash2), okay) */

ZTEST_SUITE(perf_flash, NULL, NULL, NULL, NULL, NULL);
