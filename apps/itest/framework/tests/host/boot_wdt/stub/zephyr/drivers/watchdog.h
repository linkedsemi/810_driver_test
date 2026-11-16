#ifndef HOST_STUB_ZEPHYR_DRIVERS_WATCHDOG_H_
#define HOST_STUB_ZEPHYR_DRIVERS_WATCHDOG_H_

/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的最小 WDT API 替身（只给 tests/host/boot_wdt）。
 *
 * 真头里 wdt_disable() 是 __syscall + static inline z_impl_ -> api->disable()。
 * 主机上只保留最终效果：调进设备自己的 disable 实现（boot_wdt_test.c 里那份
 * 按 wdt_iwdg_ls.c 的 iwdt_ls_disable() 建模的替身）。
 */
struct device;

int wdt_disable(const struct device *dev);

#endif /* HOST_STUB_ZEPHYR_DRIVERS_WATCHDOG_H_ */
