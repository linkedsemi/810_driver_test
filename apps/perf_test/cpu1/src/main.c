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
#include <zephyr/cache.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/sys/crc.h>

#include "platform.h"
#include "soc_boot.h"
#include "soc_common.h"

/* Local equivalent of soc.c boot_cpu2(): zephyr-4.0 now guards the SoC helper
 * with CONFIG_BOOT_CPU2, but this XIP layout must boot cpu2 only here (late,
 * after the flash driver is ready), so keep a test-local implementation. */
static int perf_boot_cpu2(const struct device *flash_dev,
			  uint32_t cpu2_boot_addr)
{
	app_cpu_reset();
	flash_ex_op(flash_dev, FLASH_DRIVER_CLIENT_XIP_INACTIVE, 0, NULL);

	uint32_t exe_addr = cpu2_boot_addr;
#if defined(CONFIG_CPU2_IMAGE_HEADER)
	image_header_t image_header = {};

	if (!(((cpu2_boot_addr >= CACHE1_ADDR) &&
	       (cpu2_boot_addr < (CACHE1_ADDR + QSPI_CACHE_SIZE))) ||
	      ((cpu2_boot_addr >= CACHE2_ADDR) &&
	       (cpu2_boot_addr < (CACHE2_ADDR + QSPI_CACHE_SIZE))))) {
		return -EINVAL;
	}
	flash_read(flash_dev, cpu2_boot_addr - CACHE1_ADDR, &image_header,
		   sizeof(image_header_t));
	if (image_header.test_word[0] != TEST_WORD0 ||
	    image_header.test_word[1] != TEST_WORD1) {
		printk("boot_cpu2: test_word fail\n");
		return -EINVAL;
	}
	uint32_t crc = crc32_ieee((const uint8_t *)&image_header,
				  sizeof(image_header_t) - sizeof(uint32_t));
	if (crc != image_header.header_crc) {
		printk("boot_cpu2: header_crc fail\n");
		return -EINVAL;
	}
	if ((image_header.exe_addr >= SRAM1_ADDR) &&
	    (image_header.exe_addr < (SRAM1_ADDR + SRAM_SIZE))) {
		flash_read(flash_dev,
			   (cpu2_boot_addr - CACHE1_ADDR) + image_header.offset,
			   (uint8_t *)image_header.exe_addr,
			   image_header.length);
		sys_cache_data_flush_range((void *)image_header.exe_addr,
					   image_header.length);
	}
	exe_addr = image_header.exe_addr;
	if (!(((exe_addr >= CACHE1_ADDR) &&
	       (exe_addr < (CACHE1_ADDR + QSPI_CACHE_SIZE))) ||
	      ((exe_addr >= CACHE2_ADDR) &&
	       (exe_addr < (CACHE2_ADDR + QSPI_CACHE_SIZE))) ||
	      ((exe_addr >= SRAM1_ADDR) &&
	       (exe_addr < (SRAM1_ADDR + SRAM_SIZE))))) {
		return -EINVAL;
	}
#endif

	if ((exe_addr >= CACHE1_ADDR) &&
	    (exe_addr < (CACHE1_ADDR + QSPI_CACHE_SIZE))) {
		flash_ex_op(flash_dev, FLASH_DRIVER_CLIENT_XIP_ACTIVE, 0, NULL);
	}

	printk("I: boot_cpu2: address: %#x\n", exe_addr);
	app_cpu_dereset_by_addr(exe_addr);
	app_cpu_reset_hold_clr();
	return 0;
}
#endif

void test_main(void)
{
	printk("[CPU1 PERF] OTBN crypto + TRNG performance test started\n");

#if defined(CONFIG_PERF_BOOT_CPU2_LATE)
	/* Boot the peer once the flash driver is fully initialized. */
	const struct device *flash_dev =
		DEVICE_DT_GET(DT_CHOSEN(zephyr_flash_controller));
	int rc = perf_boot_cpu2(flash_dev, CONFIG_CPU2_BOOT_ADDR);

	printk("[CPU1 PERF] boot_cpu2 rc=%d\n", rc);
#endif

	zt_init("TGT");
	zt_run_all();
}
