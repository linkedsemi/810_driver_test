/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * perf_test cpu2 entry: hardware crypto (AES/SM4/SHA256/SHA512/SM3),
 * memory-to-memory DMA and the flash paths (qspi1/qspi2/spif).
 *
 * Pure ztest: the banner goes out on cpu2 uart5 first, then zt_init("CTRL")
 * prints ZT_BOOT and zt_run_all() runs the suites.  The harness captures
 * cpu2's console as the CTRL stream, so every per-item line and the ztest
 * summary stay on this core.
 */
#include <zephyr/kernel.h>

#include "ztest_glue.h"

void test_main(void)
{
	printk("[CPU2 PERF_PEER] hardware crypto + DMA + flash suites started\n");

	zt_init("CTRL");
	zt_run_all();
}
