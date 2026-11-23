/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * perf_test cpu1 entry: OTBN crypto (SHA256/SHA512/SM3/RSA) and TRNG
 * throughput.  Pure ztest, one banner line then zt_init/zt_run_all; the
 * native per-item output and the summary go out on cpu1 uart1 (TGT stream).
 */
#include <zephyr/kernel.h>

#include "ztest_glue.h"

void test_main(void)
{
	printk("[CPU1 PERF] OTBN crypto + TRNG performance test started\n");

	zt_init("TGT");
	zt_run_all();
}
