/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * mbox target（cpu1）—— 常驻接收/应答线程。
 *
 * 为什么必须是 boot 期常驻线程：itest 框架先让 cpu2 跑完自己的整组 controller
 * 用例，然后才在 cpu1 上启动本地 ztest 套件。等本地套件开始再注册回调，cpu2
 * 发出的帧早已丢失。所以回调注册、pattern/序号校验、ACK 回传都在
 * SYS_INIT(APPLICATION, 90) 起的线程里完成（早于 itest_stage 在 99 启动 cpu2），
 * ztest 套件只负责读取"case 完成瞬间锁存的快照"并断言。
 *
 * 通道映射（平台已有 consumer，不新增）：
 *   mbox_ch4 -> perf_ch5（原 mbox_test_ch4，64 B x 4）
 *   mbox_ch5 -> perf_ch6（原 mbox_test_ch5，64 B x 4）
 *
 * 记账分两类：
 *   basic   —— V1 帧（magic 0xABCD），5 条 ch4 + 3 条 ch5；
 *   fifo    —— V2 ECHO 帧（magic 0xABCE），由 FIFO_PREP 请求触发的
 *              屏蔽/恢复窗口内排空的那批。
 * 控制帧（RESET/FIFO_PREP/ACK）都不计入任何一类。
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/mbox.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>
#include <errno.h>
#include <string.h>

#include "mbox_test_protocol.h"
#include "mbox_target_state.h"

LOG_MODULE_REGISTER(mbox_tgt, LOG_LEVEL_INF);

static const struct mbox_dt_spec mbox_ch4 = MBOX_DT_SPEC_GET(DT_NODELABEL(perf_ch5), mbox);
static const struct mbox_dt_spec mbox_ch5 = MBOX_DT_SPEC_GET(DT_NODELABEL(perf_ch6), mbox);

/* 驱动约定：rx 回调上报的 msg.size 恒为该通道 width，故整帧长度 = 结构体长。 */
_Static_assert(sizeof(struct mbox_test_msg) ==
	       DT_PHA_BY_IDX(DT_NODELABEL(perf_ch5), mboxes, 0, rx_fifo_width),
	       "basic 校验要求 perf_ch5 rx width == V1 帧长");

/* ------------------------------------------------ basic 工作计数（ISR 写） */
static volatile uint32_t rx_count_ch4;
static volatile uint32_t rx_count_ch5;
static volatile uint32_t verify_err_ch4;
static volatile uint32_t verify_err_ch5;
static volatile uint32_t seq_err_ch4;
static volatile uint32_t seq_err_ch5;
static volatile uint32_t next_seq_ch4;
static volatile uint32_t next_seq_ch5;

/* ------------------------------------------------ basic 锁存快照（线程写） */
static struct mbox_target_basic_result basic_result;
static bool basic_done;
static bool basic_ack_sent;
/* RESET 到契约锁存之间才接收 basic 帧。锁存后到达的迟到帧（例如 cpu2 平台
 * 的 perf echo 服务把我们在 perf_ch5 上的 ACK 回环到 perf_ch6）不得再污染
 * 本 case 的记账；下一次 basic 的 RESET 会重新置位。 */
static volatile bool basic_accept;

/* ------------------------------------------------ fifo_full 状态 */
static volatile bool fifo_mode;          /* 排空期间为真：V2 ECHO 才计数 */
static volatile uint32_t fifo_rx_count;
static volatile uint32_t fifo_rx_drop;
static bool fifo_done;
static uint32_t fifo_rx_snapshot;
static uint32_t fifo_drop_snapshot;

static K_SEM_DEFINE(fifo_arm_sem, 0, 1);

/* ISR：只记账，不打 log。 */
static void mbox_rx_callback(const struct device *dev, mbox_channel_id_t channel,
			      void *user_data, struct mbox_msg *msg)
{
	bool is_ch4 = ((uint32_t)channel == (uint32_t)mbox_ch4.channel_id);
	bool is_ch5 = ((uint32_t)channel == (uint32_t)mbox_ch5.channel_id);
	const void *data;
	uint32_t len;

	ARG_UNUSED(dev);
	ARG_UNUSED(user_data);

	if (!is_ch4 && !is_ch5) {
		return;
	}
	if (msg == NULL || msg->data == NULL) {
		if (is_ch4) {
			verify_err_ch4++;
		} else {
			verify_err_ch5++;
		}
		return;
	}

	data = msg->data;
	len = msg->size;

	/* ---- V2 控制帧：magic 0xABCE ---- */
	if (len >= 8) {
		const struct mbox_test_msg_v2 *v2 = data;

		if (v2->magic == MBOX_TEST_MAGIC_V2) {
			switch (v2->op) {
			case MBOX_V2_OP_RESET:
				if (v2->seq == MBOX_V2_CASE_BASIC) {
					rx_count_ch4 = 0;
					rx_count_ch5 = 0;
					verify_err_ch4 = 0;
					verify_err_ch5 = 0;
					seq_err_ch4 = 0;
					seq_err_ch5 = 0;
					next_seq_ch4 = 0;
					next_seq_ch5 = 0;
					/* 新一轮 basic：清工作计数与旧快照，重新打开接收。 */
					basic_ack_sent = false;
					basic_done = false;
					basic_accept = true;
					memset(&basic_result, 0, sizeof(basic_result));
				} else if (v2->seq == MBOX_V2_CASE_FIFO) {
					fifo_rx_count = 0;
					fifo_rx_drop = 0;
					fifo_rx_snapshot = 0;
					fifo_drop_snapshot = 0;
					fifo_done = false;
				}
				return;
			case MBOX_V2_OP_FIFO_PREP:
				if (is_ch4) {
					k_sem_give(&fifo_arm_sem);
				}
				return;
			case MBOX_V2_OP_ECHO:
				if (fifo_mode && is_ch4) {
					if (len < sizeof(struct mbox_test_msg_v2)) {
						fifo_rx_drop++;
					} else {
						fifo_rx_count++;
					}
				}
				return;
			default:
				return;
			}
		}
	}

	/* ---- V1 basic 数据帧 ---- */
	if (!basic_accept) {
		return; /* 本 case 已锁存或尚未开始 */
	}

	if (len < sizeof(struct mbox_test_msg)) {
		if (is_ch4) {
			verify_err_ch4++;
		} else {
			verify_err_ch5++;
		}
		return;
	}

	const struct mbox_test_msg *m = data;

	if (mbox_test_verify(m, (uint8_t)channel) != 0) {
		if (is_ch4) {
			verify_err_ch4++;
		} else {
			verify_err_ch5++;
		}
	}

	/* 同一通道 TX/RX FIFO 是环形队列，送达序必与发送序一致。 */
	if (is_ch4) {
		if (m->seq != next_seq_ch4) {
			seq_err_ch4++;
		}
		next_seq_ch4 = m->seq + 1;
		rx_count_ch4++;
	} else {
		if (m->seq != next_seq_ch5) {
			seq_err_ch5++;
		}
		next_seq_ch5 = m->seq + 1;
		rx_count_ch5++;
	}
}

/* basic 契约完成则锁存快照并回 ACK。线程上下文调用。 */
static void basic_poll(void)
{
	bool need_ack;

	unsigned int key = irq_lock();

	if (basic_done || rx_count_ch4 < MBOX_BASIC_CH4_COUNT ||
	    rx_count_ch5 < MBOX_BASIC_CH5_COUNT) {
		irq_unlock(key);
		return;
	}

	basic_result.rx_ch4 = rx_count_ch4;
	basic_result.rx_ch5 = rx_count_ch5;
	basic_result.verify_err_ch4 = verify_err_ch4;
	basic_result.verify_err_ch5 = verify_err_ch5;
	basic_result.seq_err_ch4 = seq_err_ch4;
	basic_result.seq_err_ch5 = seq_err_ch5;
	basic_done = true;
	basic_accept = false;
	need_ack = !basic_ack_sent;
	basic_ack_sent = true;

	irq_unlock(key);

	if (need_ack) {
		struct mbox_test_msg ack = {
			.magic = MBOX_TEST_MAGIC,
			.seq = basic_result.rx_ch4,
		};
		struct mbox_msg m;
		int ch;

		memset(ack.payload, 0xAA, sizeof(ack.payload));
		m.data = &ack;
		m.size = sizeof(ack);

		/* ACK 只用于向 controller 表明 target 已收齐；不计入任何判据。 */
		ch = (int)mbox_ch4.channel_id;
		ack.channel = (uint8_t)ch;
		(void)mbox_send_dt(&mbox_ch4, &m);

		ch = (int)mbox_ch5.channel_id;
		ack.channel = (uint8_t)ch;
		ack.seq = basic_result.rx_ch5;
		(void)mbox_send_dt(&mbox_ch5, &m);

		LOG_INF("[TGT] basic ack: ch4=%u ch5=%u", basic_result.rx_ch4,
			basic_result.rx_ch5);
	}
}

/* fifo_full：屏蔽 ch4 IRQ -> 回 ACK -> 等 controller 灌满 -> 恢复并排空。 */
static void fifo_sequence(void)
{
	struct mbox_test_msg_v2 ack = {
		.magic = MBOX_TEST_MAGIC_V2,
		.op = MBOX_V2_OP_ACK,
		.status = MBOX_V2_ST_OK,
		.seq = MBOX_FIFO_ACK_SEQ,
	};
	struct mbox_msg m = { .data = &ack, .size = sizeof(ack) };
	int rc;

	unsigned int key = irq_lock();

	fifo_mode = true;
	fifo_rx_count = 0;
	fifo_rx_drop = 0;
	irq_unlock(key);

	rc = mbox_set_enabled(mbox_ch4.dev, mbox_ch4.channel_id, false);
	if (rc != 0) {
		LOG_ERR("[TGT] fifo_full: cannot mask ch4 IRQ (%d)", rc);
		key = irq_lock();
		fifo_mode = false;
		irq_unlock(key);
		return;
	}

	/* 只在 mask 生效后才发握手 ACK：controller 收到 ACK 才开始突发。 */
	(void)mbox_send_dt(&mbox_ch5, &m);
	LOG_INF("[TGT] fifo_full: IRQ masked, waiting controller burst");

	k_msleep(1000);

	/* 恢复会触发驱动补排 FIFO 里的 depth 条消息（回调立即被唤起）。 */
	rc = mbox_set_enabled(mbox_ch4.dev, mbox_ch4.channel_id, true);
	k_msleep(100);

	key = irq_lock();
	fifo_mode = false;
	fifo_rx_snapshot = fifo_rx_count;
	fifo_drop_snapshot = fifo_rx_drop;
	fifo_done = true;
	irq_unlock(key);

	/* 第二个 ACK 告诉 controller "已恢复接收并排空"：controller 等它才返回，
	 * 后面的用例不会在 mask 窗口内开始（不依赖 ztest 用例顺序）。 */
	ack.seq = MBOX_FIFO_DONE_SEQ;
	ack.aux = fifo_rx_snapshot;
	(void)mbox_send_dt(&mbox_ch5, &m);

	LOG_INF("[TGT] fifo_full: drained=%u drop=%u rc=%d",
		fifo_rx_snapshot, fifo_drop_snapshot, rc);
}

static void resident_entry(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (;;) {
		if (k_sem_take(&fifo_arm_sem, K_MSEC(50)) == 0) {
			fifo_sequence();
		}
		basic_poll();
	}
}

static K_THREAD_STACK_DEFINE(resident_stack, 1536);
static struct k_thread resident_td;

static int mbox_target_init(void)
{
	int rc;

	if (!device_is_ready(mbox_ch4.dev) || !device_is_ready(mbox_ch5.dev)) {
		LOG_ERR("[TGT] mbox device not ready");
		return 0;
	}

	rc = mbox_register_callback(mbox_ch4.dev, mbox_ch4.channel_id,
				    mbox_rx_callback, NULL);
	if (rc != 0) {
		LOG_ERR("[TGT] register ch4 callback failed: %d", rc);
	}
	rc = mbox_register_callback(mbox_ch5.dev, mbox_ch5.channel_id,
				    mbox_rx_callback, NULL);
	if (rc != 0) {
		LOG_ERR("[TGT] register ch5 callback failed: %d", rc);
	}

	rc = mbox_set_enabled(mbox_ch4.dev, mbox_ch4.channel_id, true);
	if (rc != 0) {
		LOG_ERR("[TGT] enable ch4 failed: %d", rc);
	}
	rc = mbox_set_enabled(mbox_ch5.dev, mbox_ch5.channel_id, true);
	if (rc != 0) {
		LOG_ERR("[TGT] enable ch5 failed: %d", rc);
	}

	k_thread_create(&resident_td, resident_stack,
			K_THREAD_STACK_SIZEOF(resident_stack),
			resident_entry, NULL, NULL, NULL,
			K_PRIO_PREEMPT(8), 0, K_NO_WAIT);

	LOG_INF("[TGT] resident receiver started (perf_ch5/perf_ch6)");
	return 0;
}

/* 早于 itest_stage(APPLICATION,99) 启动 cpu2，注册必须在其之前完成。 */
SYS_INIT(mbox_target_init, APPLICATION, 90);

/* ------------------------------------------------ ztest 侧访问器 */

int mbox_target_wait_basic(uint32_t timeout_ms)
{
	int64_t deadline = k_uptime_get() + timeout_ms;

	for (;;) {
		unsigned int key = irq_lock();
		bool done = basic_done;

		irq_unlock(key);
		if (done) {
			return 0;
		}
		if (k_uptime_get() >= deadline) {
			return -ETIMEDOUT;
		}
		k_msleep(10);
	}
}

void mbox_target_get_basic(struct mbox_target_basic_result *out)
{
	unsigned int key = irq_lock();

	*out = basic_result;
	irq_unlock(key);
}

int mbox_target_wait_fifo(uint32_t timeout_ms)
{
	int64_t deadline = k_uptime_get() + timeout_ms;

	for (;;) {
		unsigned int key = irq_lock();
		bool done = fifo_done;

		irq_unlock(key);
		if (done) {
			return 0;
		}
		if (k_uptime_get() >= deadline) {
			return -ETIMEDOUT;
		}
		k_msleep(10);
	}
}

void mbox_target_get_fifo(uint32_t *rx, uint32_t *drop)
{
	unsigned int key = irq_lock();

	if (rx != NULL) {
		*rx = fifo_rx_snapshot;
	}
	if (drop != NULL) {
		*drop = fifo_drop_snapshot;
	}
	irq_unlock(key);
}
