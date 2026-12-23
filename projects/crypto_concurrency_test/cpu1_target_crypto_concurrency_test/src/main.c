/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Crypto concurrency test entry -- cpu1 target (secure domain):
 * OTBN hash/ECC/RSA/pointops/scheme + hardware AES/SM4 + TRNG.
 */

#include <zephyr/kernel.h>

#include "ztest_glue.h"

void test_main(void)
{
	printk("[CPU1 CRYPTO CONC TGT] crypto concurrency test started\n");

	zt_init("TGT");
	zt_run_all();
}
