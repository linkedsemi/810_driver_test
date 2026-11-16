/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * mbox_test 双核协议（itest 平铺包版）。
 *
 * 与 projects/mbox_test/tests/include/mbox_test_protocol.h 的差异：
 *   - 只保留 basic / invalid / fifo_full 三条用例需要的帧；
 *   - V1 帧（magic 0xABCD）仍是 basic 的数据帧；
 *   - V2 帧（magic 0xABCE）用作控制帧：RESET（每 case 起点清零）、
 *     FIFO_PREP（fifo_full 屏蔽窗口握手）、ACK、ECHO（fifo 填充/MTU 探针）。
 *
 * 为什么要区分 V1/V2：basic 的契约是"ch4 恰好 5 条 + ch5 恰好 3 条"，
 * 控制帧与 MTU 满帧探针都不能被 target 计入这 5/3 条。
 */

#ifndef MBOX_TEST_PROTOCOL_H
#define MBOX_TEST_PROTOCOL_H

#include <stdint.h>

#define MBOX_TEST_MAGIC      0xABCD
#define MBOX_TEST_MAX_SIZE   64

/* basic 的帧数契约（controller 发送侧与 target 校验侧共用）。 */
#define MBOX_BASIC_CH4_COUNT 5
#define MBOX_BASIC_CH5_COUNT 3

/* ch4/ch5（平台 perf_ch5/perf_ch6）的 fifo 深度，fifo_full 判据依赖它。 */
#define MBOX_FIFO_DEPTH      4

/* V1 数据帧：basic 用。payload 为 (seq + i) 递增 pattern。 */
struct mbox_test_msg {
	uint16_t magic;
	uint8_t  channel;
	uint8_t  _pad;
	uint32_t seq;
	uint8_t  payload[MBOX_TEST_MAX_SIZE - 8];
} __packed;

static inline int mbox_test_verify(const struct mbox_test_msg *msg, uint8_t ch)
{
	if (msg->magic != MBOX_TEST_MAGIC) {
		return -1;
	}
	if (msg->channel != ch) {
		return -2;
	}
	for (int i = 0; i < (int)sizeof(msg->payload); i++) {
		if (msg->payload[i] != (uint8_t)(msg->seq + i)) {
			return -3;
		}
	}
	return 0;
}

/*
 * ===================== V2 控制帧 =====================
 *
 * 与 ch4/ch5 的 64 B MTU 严格等长，发送时整帧发出。
 */
#define MBOX_TEST_MAGIC_V2    0xABCE

#define MBOX_V2_OP_ECHO       'P'   /* 回环 / fifo 填充 */
#define MBOX_V2_OP_ACK        'A'   /* 目标侧应答 */
#define MBOX_V2_OP_RESET      'R'   /* seq = MBOX_V2_CASE_*，清零该 case 的记账 */
#define MBOX_V2_OP_FIFO_PREP  'M'   /* fifo_full：请求 target 屏蔽 ch4 IRQ */

#define MBOX_V2_ST_OK         0
#define MBOX_V2_ST_ARG        5
#define MBOX_V2_ST_TIMEOUT    4

/* RESET 帧的 seq 字段：本次 run 开始的是哪条用例。 */
#define MBOX_V2_CASE_BASIC    1
#define MBOX_V2_CASE_FIFO     2

/* fifo_full：target 屏蔽 IRQ 后回 ACK，seq 用该标记；controller 以此为
 * 起跑点再发突发，避免"mask 还没生效就开始灌 fifo"的竞态。 */
#define MBOX_FIFO_ACK_SEQ     0x0000F1F0u
/* fifo_full：target 恢复 IRQ 并排空后回第二个 ACK；controller 等到它才返回，
 * 保证后续用例开始时通道已恢复接收（不依赖 ztest 用例顺序）。 */
#define MBOX_FIFO_DONE_SEQ    0x0000F1F1u

/* MTU 满帧探针：V2 ECHO，seq 用该标记；target 的 basic 记账不认它。 */
#define MBOX_MTU_PROBE_SEQ    0x0000FFFFu

#define MBOX_TEST_V2_HDR_LEN  12
#define MBOX_TEST_V2_DATA_LEN 52
#define MBOX_TEST_V2_MSG_LEN  (MBOX_TEST_V2_HDR_LEN + MBOX_TEST_V2_DATA_LEN)

struct mbox_test_msg_v2 {
	uint16_t magic;
	uint8_t  op;
	uint8_t  status;
	uint32_t seq;
	uint32_t aux;
	uint8_t  payload[MBOX_TEST_V2_DATA_LEN];
} __packed;

_Static_assert(sizeof(struct mbox_test_msg_v2) == MBOX_TEST_V2_MSG_LEN,
	       "V2 frame length must equal the ch4/ch5 MTU");
_Static_assert(sizeof(struct mbox_test_msg) == MBOX_TEST_MAX_SIZE,
	       "V1 frame length must equal the channel MTU");

#endif /* MBOX_TEST_PROTOCOL_H */
