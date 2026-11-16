/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * ztest 输出的**本地**后端（次核）。
 *
 * 启用方式：
 *   cpu2/src/CMakeLists.txt：zephyr_include_directories(${CMAKE_CURRENT_SOURCE_DIR}/include)
 * + cpu2/prj.conf：CONFIG_ZTEST_TC_UTIL_USER_OVERRIDE=y
 *
 * 为什么放在应用的 cpu2 层而不是某个测试包里
 * ------------------------------------------
 * 它是**整个次核镜像**的 ztest 输出后端（prj.conf 一开就必须存在），与
 * i3c_target / dma / emmc 装没装无关。只放一个测试包是装什么就有什么的
 * 反例：selection.json 里把那个包关掉，剩下一个"零测试包的最小服务镜像"
 * 也会因为 `tc_util.h` 找不到本头而编不过。所以它属于 cpu2 glue 层，
 * 与 peer_ready.c / peer_control.c 同级。
 *
 * 原理
 * ----
 * ztest 的全部逐项输出（`START - <name>` / ` PASS - <name> in X.XXX seconds` /
 * `====…` / `INFO` / `PROJECT EXECUTION` / 断言行）都经 `tc_util.h` 的
 * `PRINT_DATA` 发射。上游为此留了覆盖点：`CONFIG_ZTEST_TC_UTIL_USER_OVERRIDE`
 * ⇒ `tc_util.h` 在定义 `PRINT_DATA` **之前** include 本头文件，本头的
 * `#define` 抢先命中，ztest 源码零改动即完成换后端。
 *
 * 覆盖点必须对**所有** TU 可见（`ztest.c` 自身也用 PRINT_DATA）⇒ 只能用
 * `zephyr_include_directories()`（挂在 zephyr_interface 上），用
 * `target_include_directories(app …)` 会让 ztest 库编不过。
 *
 * 出口
 * ----
 * 次核只有**一个**日志出口：它自己的 UART5。普通驱动日志、ztest 逐项行和
 * 失败细节全部落在本核串口上，**不经过**对核通道 —— 对核（cpu1）只收结构化
 * 的 case 身份 + PASS/FAIL + 运输完整性，收不到也显示不了这里的文本。
 * 因此这里就是直写本核 console 的 printk，没有第二套转发后端。
 *
 * 现场保留不受影响：`__ASSERT` / `ZEPHYR FATAL ERROR` / 内核 oops 的寄存器
 * 与调用栈走内核自己的 printk，本来就不经 PRINT_DATA。
 */
#ifndef TC_UTIL_USER_OVERRIDE_H
#define TC_UTIL_USER_OVERRIDE_H

#include <zephyr/kernel.h>

#ifndef PRINT_DATA
#define PRINT_DATA(fmt, ...) printk(fmt, ##__VA_ARGS__)
#endif

#endif /* TC_UTIL_USER_OVERRIDE_H */
