/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * app_iwdg 复位服务（cpu2 平台胶水）。
 *
 * 由控制面 ITEST_CTRL_HWRESET(ITEST_HWRESET_APP_IWDG) 调用：装 1 s 超时的
 * app_iwdg 后停在这里不再喂狗，由 APP_IWDT 复位本核。复位原因由下次启动的
 * RESET_INFO 应答带回 cpu1（cpu2 的 HART 复位会清 SRAM，__noinit 自证不可用，
 * 见 KNOWN_ISSUES #150）。
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/watchdog.h>

#define APP_WDT_TIMEOUT_MS 1000

void app_iwdg_reset_main(void)
{
	const struct device *wdt = DEVICE_DT_GET(DT_NODELABEL(app_iwdg));
	struct wdt_timeout_cfg cfg = {
		.flags = WDT_FLAG_RESET_CPU_CORE,
		.window.min = 0,
		.window.max = APP_WDT_TIMEOUT_MS,
	};
	int ch;

	if (!device_is_ready(wdt)) {
		printk("[itest-cpu2] app_iwdg reset: device not ready\n");
		return;
	}

	ch = wdt_install_timeout(wdt, &cfg);
	if (ch < 0) {
		printk("[itest-cpu2] app_iwdg reset: install failed %d\n", ch);
		return;
	}
	if (wdt_setup(wdt, 0) != 0) {
		printk("[itest-cpu2] app_iwdg reset: setup failed\n");
		return;
	}

	printk("[itest-cpu2] app_iwdg armed (%d ms), this hart will reset\n",
	       APP_WDT_TIMEOUT_MS);

	/* Never returns: the watchdog resets this core. */
	k_sleep(K_FOREVER);
}
