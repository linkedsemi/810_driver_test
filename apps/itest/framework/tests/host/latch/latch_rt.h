/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归（超时锁存后的远端绕过）的运行时替身接口。
 *
 * 这一套 fixture 与 tests/host/group 的分工：
 *   group/  —— 真 itest_run.c + 真 watchdog + 真 agg，验本地组 / run all /
 *              单组的门禁（对核面是桩，所以测不到“帧有没有真发出去”）；
 *   latch/  —— 真 itest_peer.c + 真 itest_rsync.c + 真 itest_watchdog.c，
 *              验 CPU2-only 转发、通用 CTRL_START、低层 START_GROUP 这三条
 *              **不经过 itest_run_group()** 的远端路径。
 *
 * 对核面用一条 mbox 替身接通：发送的 32 字节消息被按协议回一个回执
 * （ICTL -> MODE_ACK，ITRM START_GROUP -> START_ACK）。于是“请求成功”
 * 与“帧真的发出去了”都能被计数，而“被门禁拒掉”时两个计数都不许动。
 */
#ifndef HOST_LATCH_RT_H_
#define HOST_LATCH_RT_H_

#include <stdbool.h>
#include <stdint.h>

/* 建共享握手块（必须是 uint32 装得下的低地址）并清计数。
 * 必须在任何 itest_peer_* / itest_rsync_* 调用之前。0 = 成功。 */
int host_latch_init(void);

/* ---------------------------------------------------------------- 日志 */

void host_log_reset(void);
bool host_log_has(const char *needle);
const char *host_log_find_last(const char *needle);
void host_log_dump(void);

/* ------------------------------------------------------------ 通道计数 */

/* 真 itest_peer.c 经 mbox 发出的控制面帧数，按 type 分桶
 * （ITEST_CTRL_START / ITEST_CTRL_TARGET_STATS / ...）。 */
unsigned host_latch_ctrl_tx(uint8_t type);

/* 同上，结果面帧（ITEST_RES_START_GROUP / FINISH / ...）。 */
unsigned host_latch_res_tx(uint8_t type);

#endif /* HOST_LATCH_RT_H_ */
