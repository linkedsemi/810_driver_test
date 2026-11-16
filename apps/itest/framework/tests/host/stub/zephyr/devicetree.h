/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的最小设备树替身（只给 tests/host/latch）。
 *
 * core/itest_peer.c 的 itest_peer_ctrl_init() 整段受
 * `#if DT_NODE_EXISTS(DT_NODELABEL(mbox))` 保护。主机上要跑真代码的控制面，
 * 这个条件就必须成立，所以这里固定报告“有一个 mbox 节点”。
 */
#ifndef HOST_STUB_ZEPHYR_DEVICETREE_H_
#define HOST_STUB_ZEPHYR_DEVICETREE_H_

#define DT_NODELABEL(label) 0
#define DT_NODE_EXISTS(node) 1

#endif /* HOST_STUB_ZEPHYR_DEVICETREE_H_ */
