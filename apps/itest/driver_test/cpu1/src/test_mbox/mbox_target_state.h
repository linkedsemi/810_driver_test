/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cpu1 target 侧常驻接收线程与 ztest 套件之间的共享状态。
 *
 * 只读访问器：ztest 用例在 controller 整组跑完之后才执行，因此不能直接读
 * "当前计数"（后续 case 的 RESET 会清掉它），只能读常驻线程在 case 完成
 * 瞬间锁存的快照。快照在每次新 case 的 RESET 帧到达时先清零，保证"本轮
 * 没跑过"不会被上轮的 PASS 冒充。
 */

#ifndef MBOX_TARGET_STATE_H
#define MBOX_TARGET_STATE_H

#include <stdint.h>

struct mbox_target_basic_result {
	uint32_t rx_ch4;
	uint32_t rx_ch5;
	uint32_t verify_err_ch4;
	uint32_t verify_err_ch5;
	uint32_t seq_err_ch4;
	uint32_t seq_err_ch5;
};

/* 等到 basic 契约（5 + 3 帧）完成并被锁存；0 = 完成，-ETIMEDOUT = 超时。 */
int mbox_target_wait_basic(uint32_t timeout_ms);

/* 读取最近一次完成（或被 RESET 清零）的 basic 快照。 */
void mbox_target_get_basic(struct mbox_target_basic_result *out);

/* 等到 fifo_full 的 target 侧序列（屏蔽 -> 恢复 -> 排空）完成。 */
int mbox_target_wait_fifo(uint32_t timeout_ms);

/* 最近一次 fifo 序列排空的帧数与丢弃数。 */
void mbox_target_get_fifo(uint32_t *rx, uint32_t *drop);

#endif /* MBOX_TARGET_STATE_H */
