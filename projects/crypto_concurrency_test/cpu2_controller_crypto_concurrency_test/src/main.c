/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Crypto concurrency test entry -- cpu2 controller (business core):
 * hardware SHA224/256/384/512 + SM3 (mbedtls hardware ALT).
 */

#include <zephyr/kernel.h>

#include "ztest_glue.h"

void test_main(void)
{
	printk("[CPU2 CRYPTO CONC CTRL] crypto concurrency test started\n");

	zt_init("CTRL");
	zt_run_all();
}
