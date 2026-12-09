/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * perf_test cpu1 entry: OTBN crypto (SHA256/SHA512/SM3/RSA) and TRNG
 * throughput.  Pure ztest, one banner line then zt_init/zt_run_all; the
 * native per-item output and the summary go out on cpu1 uart1 (TGT stream).
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>

#include "ztest_glue.h"

#if defined(CONFIG_PERF_BOOT_CPU2_LATE)
extern int boot_cpu2(const struct device *flash_dev, uint32_t cpu2_boot_addr);
#endif

void test_main(void)
{
	printk("[CPU1 PERF] OTBN crypto + TRNG performance test started\n");

#if defined(CONFIG_PERF_BOOT_CPU2_LATE)
	/* Same as apps/itest/driver_test: boot the peer once the flash driver is
	 * fully initialized.  The SoC's early CONFIG_BOOT_CPU2 path reads the
	 * cpu2 header before that and misses it under the XIP partition. */
	const struct device *flash_dev =
		DEVICE_DT_GET(DT_CHOSEN(zephyr_flash_controller));
	int rc = boot_cpu2(flash_dev, CONFIG_CPU2_BOOT_ADDR);

	printk("[CPU1 PERF] boot_cpu2 rc=%d\n", rc);
#endif

	zt_init("TGT");
	zt_run_all();
}
