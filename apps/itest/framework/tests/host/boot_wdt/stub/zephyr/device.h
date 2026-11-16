#ifndef HOST_STUB_ZEPHYR_DEVICE_H_
#define HOST_STUB_ZEPHYR_DEVICE_H_

/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的最小设备替身（只给 tests/host/boot_wdt）。
 *
 * 被编译的是仓库里那份真的 core/itest_boot_wdt.c，它对设备层只有两个需求：
 * “这个设备就绪了吗”和“把它关了”。主机上没有设备树，所以设备就是一个由
 * fixture 提供的单例，就绪状态由用例控制（见 boot_wdt_test.c 的 dev_ready）。
 */
#include <stdbool.h>

struct device;

bool device_is_ready(const struct device *dev);

#endif /* HOST_STUB_ZEPHYR_DEVICE_H_ */
