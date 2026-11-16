/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的最小日志替身（只给 tests/host/latch）。
 *
 * core/itest_peer.c 用 LOG_MODULE_REGISTER + LOG_ERR 报“回调注册失败”。
 * 主机回归的断言读的是 printk 捕获，日志子系统的输出不进断言，所以这里
 * 整体空实现 —— 只保留宏名与参数形状，让真代码原样编译。
 */
#ifndef HOST_STUB_ZEPHYR_LOGGING_LOG_H_
#define HOST_STUB_ZEPHYR_LOGGING_LOG_H_

#define LOG_LEVEL_ERR 1
#define LOG_LEVEL_INF 3

#define LOG_MODULE_REGISTER(...)
#define LOG_ERR(...)

#endif /* HOST_STUB_ZEPHYR_LOGGING_LOG_H_ */
