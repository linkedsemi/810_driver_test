/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Boot reset reason latch. See itest_reset.h for why this exists.
 */
#include <zephyr/kernel.h>

#include "itest_reset.h"

/* soc_reset.h lives in the SoC directory, which Zephyr puts on the include
 * path for every image of this SoC. */
#include "soc_reset.h"

static uint32_t cached_reason;
static bool cached_valid;

void itest_reset_init(void)
{
	if (cached_valid) {
		return;
	}

	/* Do NOT call reset_reason_init() here.
	 *
	 * soc/linkedsemi/lsqsh/soc.c already calls it from soc_early_init_hook()
	 * at PRE_KERNEL_1, which on this SoC runs before any APPLICATION hook.
	 * That call reads the hardware latches, stores the answer in the `static
	 * reset_reason` inside soc_reset_reason.c, and then CLEARS the latches.
	 * Calling it a second time therefore overwrites the good value with
	 * NO_RESET_REASON and re-reads a latch that is already gone -- every boot
	 * then reported reason 0 (measured 2026-10-28 on both cores, including
	 * after real watchdog resets).  Reading the cached value is correct and
	 * needs no ordering care. */
	cached_reason = reset_reason_get();
	cached_valid = true;
}

uint32_t itest_reset_reason(void)
{
	return cached_reason;
}

bool itest_reset_valid(void)
{
	return cached_valid;
}

const char *itest_reset_name(uint32_t reason)
{
	switch (reason) {
	case NO_RESET_REASON:
		return "NO_RESET_REASON";
	case PWR_FULL_RESET:
		return "PWR_FULL_RESET";
	case SOFT_FULL_RESET:
		return "SOFT_FULL_RESET";
	case CPU_FULL_RESET:
		return "CPU_FULL_RESET";
	case SYS_IWDT_FULL_RESET:
		return "SYS_IWDT_FULL_RESET";
	case EXT_FULL_RESET:
		return "EXT_FULL_RESET";
	case SEC_IWDT_HART_RESET:
		return "SEC_IWDT_HART_RESET";
	case SEC_WWDT_HART_RESET:
		return "SEC_WWDT_HART_RESET";
	case SOFT_HART_RESET:
		return "SOFT_HART_RESET";
	case APP_IWDT_HART_RESET:
		return "APP_IWDT_HART_RESET";
	case APP_WWDT_HART_RESET:
		return "APP_WWDT_HART_RESET";
	case EMUL_SOFT_RESET:
		return "EMUL_SOFT_RESET";
	default:
		return "UNKNOWN";
	}
}

bool itest_reset_is_watchdog(uint32_t reason)
{
	switch (reason) {
	case SYS_IWDT_FULL_RESET:
	case SEC_IWDT_HART_RESET:
	case SEC_WWDT_HART_RESET:
	case APP_IWDT_HART_RESET:
	case APP_WWDT_HART_RESET:
		return true;
	default:
		return false;
	}
}

/* 本镜像的身份标签，由 CMake 注入（cpu1 带 selection hash，cpu2 固定）。
 * 同一个 selection.json 可以按核装出不同镜像，共用同一份 shell、同一串
 * 启动日志，只有带 controller 的那份能驱动对核，不打印身份就无法从控制台
 * 判断“我现在跑的到底是哪一份”。 */
#ifndef ITEST_IMAGE_ID
#define ITEST_IMAGE_ID "driver_test (selection unknown)"
#endif

void itest_reset_print(const char *core)
{
	printk("[itest] %s boot: reset_reason=%u (%s%s)\n",
	       (core != NULL) ? core : "?",
	       (unsigned int)cached_reason,
	       itest_reset_name(cached_reason),
	       itest_reset_is_watchdog(cached_reason) ? ", watchdog" : "");
	printk("[itest] %s image: %s\n",
	       (core != NULL) ? core : "?", ITEST_IMAGE_ID);
}
