/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 引导看门狗 → Zephyr WDT 设备的交接（任务 185）。
 *
 * 现场：BL2 用 EN=1/RST_EN=1/32 s 启动 SEC_IWDG；主核在 dereset 次核之前用
 * arot_app_wdt_hw_init() 给 APP_IWDG 装 10 s 窗口。两只狗都必须在 shell 可用
 * 之前停掉，否则一次长用例就被它复位。而这些实例的**运行时钟**在 Zephyr 设备
 * 于 POST_KERNEL 初始化（zephyr/drivers/watchdog/wdt_iwdg_ls.c 的 iwdt_init
 * 走 clock_control_on 认领 PD_PER_CLKGx）之后归设备所有。
 *
 * 所以“停狗”有两种语义，选哪一种只取决于**现在谁拥有这只实例的时钟**：
 *
 *   1. 设备已就绪（时钟已被认领）：只清计数器使能 IWDT_CTRL.EN，
 *      绝不动时钟门控。设备随后的 install_timeout / setup / feed / disable
 *      全部落在有效寄存器上。
 *   2. 设备不在或未就绪（没有设备认领时钟）：交给调用方的 teardown 兜底，
 *      即原来的 HAL_IWDG_DeInit 语义（关计数器 + MSP_DeInit 摘时钟门控）。
 *      此时没有设备可被“拆坏”，拆是安全且必要的。
 *
 * 反过来的做法——不看所有权，一律 HAL_IWDG_DeInit——就是 185 的缺陷：
 * itest 的钩子在 APPLICATION 级（0/10），跑在设备 POST_KERNEL 初始化之后，
 * 于是它把设备刚认领的时钟又摘掉，之后所有寄存器访问都是无效访问（回读 0），
 * sec_iwdg 包对 IWDT_LOAD 的白盒断言因此必然失败。
 *
 * 调用约定：
 *   - 可重复调用（复位后重跑初始化、钩子被调两次都成立）：设备仍就绪时
 *     等价于再 disable 一次，驱动的 disable 只写 IWDT_CTRL=0，幂等。
 *   - 设备就绪但 disable 返回错误时，**不**回退到 teardown：绝不因为一次
 *     失败就去摘一个活设备的时钟。
 */
#ifndef ITEST_BOOT_WDT_H
#define ITEST_BOOT_WDT_H

#include <zephyr/device.h>

/*
 * @param wdt_dev  与引导狗同一实例的 Zephyr WDT 设备（端口层用 DT 取）。
 * @param teardown 设备不可用时的兜底（HAL_IWDG_DeInit 语义），可为 NULL。
 *
 * @retval 0       设备就绪，计数器已停，时钟仍归设备所有。
 * @retval -ENODEV 设备不在/未就绪，已调用 teardown（狗已停，外设被拆）。
 * @retval -EINVAL wdt_dev 为空，什么都没做。
 * @retval 其它    wdt_disable() 返回的错误（时钟未动，teardown 未调用）。
 */
int itest_boot_wdt_handoff(const struct device *wdt_dev, void (*teardown)(void));

#endif /* ITEST_BOOT_WDT_H */
