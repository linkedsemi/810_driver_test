/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的最小设备替身（只给 tests/host/latch）。
 *
 * core/itest_peer.c 对设备层只有两个需求：取到控制面 mbox 的设备句柄、
 * 问它是否就绪。主机上没有设备树，所以“设备”就是一个由 fixture 提供的
 * 单例（真实收发在 latch_rt.c 的 mbox 替身里，见下）。
 */
#ifndef HOST_STUB_ZEPHYR_DEVICE_H_
#define HOST_STUB_ZEPHYR_DEVICE_H_

#include <stdbool.h>

struct device;

/* mbox 替身设备（latch_rt.c 实现）。 */
const struct device *host_stub_mbox_device(void);

/* 主机上唯一的设备永远就绪。 */
bool device_is_ready(const struct device *dev);

/* 设备树节点的编译期取设备：主机替身只有一个设备，忽略节点标识。 */
#define DEVICE_DT_GET(node) host_stub_mbox_device()

#endif /* HOST_STUB_ZEPHYR_DEVICE_H_ */
