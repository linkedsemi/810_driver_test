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

#if defined(CONFIG_RTC)
#include <zephyr/drivers/rtc.h>
#endif

#include "mbox_test_protocol.h"
#include "mbox_target_state.h"

LOG_MODULE_REGISTER(mbox_tgt, LOG_LEVEL_INF);

static const struct mbox_dt_spec mbox_ch2 =
	MBOX_DT_SPEC_GET(DT_NODELABEL(mbox_consumer_espi1), mbox);
static const struct mbox_dt_spec mbox_ch3 =
	MBOX_DT_SPEC_GET(DT_NODELABEL(mbox_consumer_vuart1), mbox);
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

/* ------------------------------------------------ 4 KiB 分片 + CRC32 */
static uint8_t big[MBOX_BIG_CRC_TOTAL];
static uint8_t big_frame[MBOX_TEST_V2_MSG_LEN];
static volatile uint8_t big_pending_op;
static volatile bool big_pending;
static volatile bool big_active;
static bool big_done;
static struct mbox_target_big_result big_result;
static K_SEM_DEFINE(big_sem, 0, 1);

/* ------------------------------------------------ consumer ch2/ch3 */
static uint8_t probe_frame[2][sizeof(struct mbox_test_probe)];
static volatile bool probe_pending[2];
static volatile uint32_t probe_count[2];
static volatile bool probe_ok[2];
static K_SEM_DEFINE(probe_sem, 0, 1);

/* ------------------------------------------------ RTC 同步 */
static volatile int32_t rtc_advance = -1;
static volatile uint32_t rtc_e1;
static volatile uint32_t rtc_e2;
static volatile uint32_t rtc_bad;
static volatile uint32_t rtc_count;

/* ISR：只记账，不打 log。 */
static void mbox_rx_callback(const struct device *dev, mbox_channel_id_t channel,
			      void *user_data, struct mbox_msg *msg)
{
	bool is_ch2 = ((uint32_t)channel == (uint32_t)mbox_ch2.channel_id);
	bool is_ch3 = ((uint32_t)channel == (uint32_t)mbox_ch3.channel_id);
	bool is_ch4 = ((uint32_t)channel == (uint32_t)mbox_ch4.channel_id);
	bool is_ch5 = ((uint32_t)channel == (uint32_t)mbox_ch5.channel_id);
	const void *data;
	uint32_t len;

	ARG_UNUSED(dev);
	ARG_UNUSED(user_data);

	/* consumer_ch2/ch3：8 B 最小帧，先收进单槽，由常驻线程回 ACK。 */
	if (is_ch2 || is_ch3) {
		int idx = is_ch2 ? 0 : 1;

		if (msg == NULL || msg->data == NULL ||
		    msg->size < sizeof(struct mbox_test_probe)) {
			probe_ok[idx] = false;
			return;
		}
		memcpy(probe_frame[idx], msg->data, sizeof(struct mbox_test_probe));
		probe_pending[idx] = true;
		k_sem_give(&probe_sem);
		return;
	}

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
				} else if (v2->seq == MBOX_V2_CASE_BIG) {
					big_active = true;
					big_done = false;
					memset(big, 0, sizeof(big));
					memset(&big_result, 0, sizeof(big_result));
					big_result.stat = MBOX_V2_ST_TIMEOUT;
				} else if (v2->seq == MBOX_V2_CASE_RTC) {
					rtc_advance = -1;
					rtc_e1 = 0;
					rtc_e2 = 0;
					rtc_bad = 0;
					rtc_count = 0;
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
			case MBOX_V2_OP_DATA:
			case MBOX_V2_OP_DONE:
				if (is_ch4 && big_active) {
					memcpy(big_frame, data,
					       MIN(len, (uint32_t)sizeof(big_frame)));
					big_pending_op = v2->op;
					big_pending = true;
					k_sem_give(&big_sem);
				}
				return;
			case MBOX_V2_OP_TS:
				if (is_ch4) {
					memcpy(big_frame, data,
					       MIN(len, (uint32_t)sizeof(big_frame)));
					big_pending_op = v2->op;
					big_pending = true;
					k_sem_give(&big_sem);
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

/* ---------------------------------------------------------------- big CRC */

static int send_v2_ch5(const struct mbox_test_msg_v2 *m)
{
	struct mbox_msg msg = { .data = (void *)m, .size = sizeof(*m) };

	return mbox_send_dt(&mbox_ch5, &msg);
}

static void rtc_process(const struct mbox_test_msg_v2 *req);

static void big_process(void)
{
	struct mbox_test_msg_v2 m;
	uint8_t op;

	unsigned int key = irq_lock();

	if (!big_pending) {
		irq_unlock(key);
		return;
	}
	memcpy(&m, big_frame, sizeof(m));
	op = big_pending_op;
	big_pending = false;
	irq_unlock(key);

	if (op == MBOX_V2_OP_DATA) {
		uint32_t off = m.seq * (uint32_t)MBOX_TEST_V2_DATA_LEN;
		struct mbox_test_msg_v2 ack = {
			.magic = MBOX_TEST_MAGIC_V2,
			.op = MBOX_V2_OP_ACK,
			.seq = m.seq,
		};

		if (off >= MBOX_BIG_CRC_TOTAL) {
			big_result.stat = MBOX_V2_ST_SEQ;
			return;
		}

		uint32_t n = MIN((uint32_t)MBOX_TEST_V2_DATA_LEN,
				 (uint32_t)MBOX_BIG_CRC_TOTAL - off);

		memcpy(&big[off], m.payload, n);
		for (uint32_t i = 0; i < n; i++) {
			if (big[off + i] != MBOX_BIG_CRC_PATTERN(off + i)) {
				big_result.pattern_err++;
			}
		}
		big_result.got += n;
		/* ACK status 用布尔化结果，避免 pattern_err>255 时 uint8 截断为 0。 */
		ack.status = (big_result.pattern_err != 0) ? MBOX_V2_ST_PATTERN
							   : MBOX_V2_ST_OK;
		ack.aux = big_result.got;
		if (send_v2_ch5(&ack) != 0) {
			big_result.ack_err++;
		}
	} else if (op == MBOX_V2_OP_DONE) {
		struct mbox_test_msg_v2 stat = {
			.magic = MBOX_TEST_MAGIC_V2,
			.op = MBOX_V2_OP_STAT,
			.seq = MBOX_BIG_CRC_CHUNKS,
		};
		uint32_t crc = mbox_test_crc32(big, MBOX_BIG_CRC_TOTAL, 0);
		uint32_t verdict = MBOX_V2_ST_OK;

		if (big_result.got != MBOX_BIG_CRC_TOTAL) {
			verdict = MBOX_V2_ST_SEQ;
		} else if (big_result.pattern_err != 0) {
			verdict = MBOX_V2_ST_PATTERN;
		}

		stat.status = (uint8_t)verdict;
		stat.aux = crc;
		memcpy(&stat.payload[0], &big_result.got, 4);
		memcpy(&stat.payload[4], &big_result.pattern_err, 4);
		memcpy(&stat.payload[8], &big_result.ack_err, 4);
		(void)send_v2_ch5(&stat);

		key = irq_lock();
		big_result.crc = crc;
		big_result.stat = verdict;
		big_done = true;
		big_active = false;
		irq_unlock(key);
	} else if (op == MBOX_V2_OP_TS) {
		rtc_process(&m);
	}
}

/* ------------------------------------------------------------ consumer probes */

static void probe_process(void)
{
	for (int idx = 0; idx < 2; idx++) {
		uint8_t frame[sizeof(struct mbox_test_probe)];
		const struct mbox_dt_spec *spec = (idx == 0) ? &mbox_ch2 : &mbox_ch3;
		struct mbox_test_probe ack;
		bool valid;

		unsigned int key = irq_lock();

		if (!probe_pending[idx]) {
			irq_unlock(key);
			continue;
		}
		memcpy(frame, probe_frame[idx], sizeof(frame));
		probe_pending[idx] = false;
		irq_unlock(key);

		const struct mbox_test_probe *req = (const void *)frame;

		valid = (req->magic == MBOX_TEST_MAGIC_V2) &&
			(req->op == MBOX_V2_OP_ECHO);
		ack.magic = MBOX_TEST_MAGIC_V2;
		ack.op = MBOX_V2_OP_ACK;
		ack.status = valid ? MBOX_V2_ST_OK : MBOX_V2_ST_ARG;
		ack.seq = req->seq;

		struct mbox_msg msg = { .data = &ack, .size = sizeof(ack) };
		int rc = mbox_send_dt(spec, &msg);

		probe_count[idx]++;
		probe_ok[idx] = (rc == 0) && valid;
	}
}

/* -------------------------------------------------------------- RTC sync */

#if defined(CONFIG_RTC)
static uint32_t rtc_epoch(const struct rtc_time *tm)
{
	return mbox_test_epoch(tm->tm_year + 1900, tm->tm_mon, tm->tm_mday,
			       tm->tm_hour, tm->tm_min, tm->tm_sec);
}
#endif

static void rtc_process(const struct mbox_test_msg_v2 *req)
{
	struct mbox_test_msg_v2 ack = {
		.magic = MBOX_TEST_MAGIC_V2,
		.op = MBOX_V2_OP_TS,
		.seq = req->seq,
	};
	uint32_t e1 = 0;
	uint32_t e2 = 0;
	uint32_t bad = 0;
	int32_t advance = -1;

#if defined(CONFIG_RTC)
	const struct device *rtc = DEVICE_DT_GET(DT_NODELABEL(rtc));
	struct rtc_time tm;

	if (!device_is_ready(rtc)) {
		bad++;
	} else {
		if (rtc_get_time(rtc, &tm) != 0) {
			bad++;
		} else {
			e1 = rtc_epoch(&tm);
		}
		k_msleep(300);
		if (rtc_get_time(rtc, &tm) != 0) {
			bad++;
		} else {
			e2 = rtc_epoch(&tm);
			advance = (int32_t)e2 - (int32_t)e1;
		}
	}
#else
	bad++;
#endif

	ack.status = (uint8_t)bad;
	ack.aux = e1;
	memcpy(&ack.payload[0], &advance, 4);
	(void)send_v2_ch5(&ack);

	rtc_advance = advance;
	rtc_e1 = e1;
	rtc_e2 = e2;
	rtc_bad = bad;
	rtc_count++;
}

static void resident_entry(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (;;) {
		if (k_sem_take(&big_sem, K_MSEC(50)) == 0) {
			big_process();
		}
		if (k_sem_take(&fifo_arm_sem, K_NO_WAIT) == 0) {
			fifo_sequence();
		}
		if (k_sem_take(&probe_sem, K_NO_WAIT) == 0) {
			probe_process();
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

	/* consumer_ch2/ch3（espi1 / vuart1）：本镜像无其它 consumer 使用。 */
	rc = mbox_register_callback(mbox_ch2.dev, mbox_ch2.channel_id,
				    mbox_rx_callback, NULL);
	if (rc != 0) {
		LOG_ERR("[TGT] register ch2 callback failed: %d", rc);
	}
	rc = mbox_register_callback(mbox_ch3.dev, mbox_ch3.channel_id,
				    mbox_rx_callback, NULL);
	if (rc != 0) {
		LOG_ERR("[TGT] register ch3 callback failed: %d", rc);
	}

	rc = mbox_set_enabled(mbox_ch4.dev, mbox_ch4.channel_id, true);
	if (rc != 0) {
		LOG_ERR("[TGT] enable ch4 failed: %d", rc);
	}
	rc = mbox_set_enabled(mbox_ch5.dev, mbox_ch5.channel_id, true);
	if (rc != 0) {
		LOG_ERR("[TGT] enable ch5 failed: %d", rc);
	}
	rc = mbox_set_enabled(mbox_ch2.dev, mbox_ch2.channel_id, true);
	if (rc != 0) {
		LOG_ERR("[TGT] enable ch2 failed: %d", rc);
	}
	rc = mbox_set_enabled(mbox_ch3.dev, mbox_ch3.channel_id, true);
	if (rc != 0) {
		LOG_ERR("[TGT] enable ch3 failed: %d", rc);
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

int mbox_target_wait_big(uint32_t timeout_ms)
{
	int64_t deadline = k_uptime_get() + timeout_ms;

	for (;;) {
		unsigned int key = irq_lock();
		bool done = big_done;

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

void mbox_target_get_big(struct mbox_target_big_result *out)
{
	unsigned int key = irq_lock();

	*out = big_result;
	irq_unlock(key);
}

void mbox_target_get_probe(int idx, uint32_t *count, bool *ok)
{
	unsigned int key = irq_lock();

	if (idx < 0 || idx > 1) {
		irq_unlock(key);
		if (count != NULL) {
			*count = 0;
		}
		if (ok != NULL) {
			*ok = false;
		}
		return;
	}
	if (count != NULL) {
		*count = probe_count[idx];
	}
	if (ok != NULL) {
		*ok = probe_ok[idx];
	}
	irq_unlock(key);
}

void mbox_target_get_rtc(int32_t *advance, uint32_t *e1, uint32_t *e2,
			 uint32_t *bad, uint32_t *count)
{
	unsigned int key = irq_lock();

	if (advance != NULL) {
		*advance = rtc_advance;
	}
	if (e1 != NULL) {
		*e1 = rtc_e1;
	}
	if (e2 != NULL) {
		*e2 = rtc_e2;
	}
	if (bad != NULL) {
		*bad = rtc_bad;
	}
	if (count != NULL) {
		*count = rtc_count;
	}
	irq_unlock(key);
}
