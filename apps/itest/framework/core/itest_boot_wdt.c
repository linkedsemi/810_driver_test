/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 引导看门狗交接。契约与两种所有权见 itest_boot_wdt.h。
 *
 * 这里只有一条判据：设备就绪 = 时钟已被 Zephyr 设备认领 -> 只走驱动的
 * disable（写 IWDT_CTRL=0）；否则没人认领 -> 才允许走 teardown 拆外设。
 */
#include <errno.h>
#include <stddef.h>

#include <zephyr/device.h>
#include <zephyr/drivers/watchdog.h>

#include "itest_boot_wdt.h"

int itest_boot_wdt_handoff(const struct device *wdt_dev, void (*teardown)(void))
{
        if (wdt_dev == NULL) {
                return -EINVAL;
        }

        if (!device_is_ready(wdt_dev)) {
                /* 没有设备认领这只实例的时钟（驱动未编入 / 初始化失败 /
                 * 节点本来就没开）：此时拆外设不会影响任何活设备，
                 * 而狗必须先停掉，否则长用例必被复位。 */
                if (teardown != NULL) {
                        teardown();
                }
                return -ENODEV;
        }

        /* 设备已认领时钟：只清计数器使能，时钟门控保持设备所有。
         * disable 失败也不回退到 teardown —— 摘掉活设备的时钟比留着狗更糟。 */
        return wdt_disable(wdt_dev);
}
