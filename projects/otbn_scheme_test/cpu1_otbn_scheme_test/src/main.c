/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * OTBN ECDSA/SM2 scheme-layer test entry (cpu1 secure domain).
 *
 * Pure ztest: the banner goes out first (harness role discovery), then
 * zt_init() prints ZT_BOOT and zt_run_all() runs the suites and records the
 * per-item results into the common result table.
 */

#include <zephyr/kernel.h>

#include "ztest_glue.h"

void test_main(void)
{
	printk("[CPU1 OTBN SCHEME] OTBN scheme test started\n");

	zt_init("TGT");
	zt_run_all();
}
