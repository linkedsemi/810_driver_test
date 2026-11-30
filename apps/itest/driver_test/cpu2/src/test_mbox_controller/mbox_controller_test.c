/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * mbox controller（cpu2）—— 双核 MBOX 测试的 controller 半边。
 *
 * 来源：projects/mbox_test/cpu2_controller_mbox_test/src/{mbox_test_controller.c,mbox_cases.c}
 *
 * 三条用例各自独立、自包含（ztest 不保证执行顺序）：
 *   basic     —— RESET 后发 5 条 perf_ch5 + 3 条 perf_ch6，再发一条整 MTU 探针；
 *   invalid   —— 非法参数返回值断言（判据全在本核）；
 *   fifo_full —— PREP 帧 -> 等 target 屏蔽 IRQ 的 ACK -> 突发 depth+2 帧。
 *
 * 旧工程的 result/report 机制已去掉：判定全部改为 ztest 断言。
 * 通道：mbox_ch4 -> perf_ch5，mbox_ch5 -> perf_ch6（平台已有 consumer）。
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/mbox.h>
#include <zephyr/logging/log.h>
#include <zephyr/ztest.h>
#include <errno.h>
#include <string.h>

#include "mbox_test_protocol.h"
#include "ztest_glue.h"
#include "../../glue/echo_peer.h"

LOG_MODULE_REGISTER(mbox_ctrl, LOG_LEVEL_INF);

static const struct mbox_dt_spec mbox_ch2 =
	MBOX_DT_SPEC_GET(DT_NODELABEL(mbox_consumer_espi1), mbox);
static const struct mbox_dt_spec mbox_ch3 =
	MBOX_DT_SPEC_GET(DT_NODELABEL(mbox_consumer_vuart1), mbox);
static const struct mbox_dt_spec mbox_ch4 = MBOX_DT_SPEC_GET(DT_NODELABEL(perf_ch5), mbox);
static const struct mbox_dt_spec mbox_ch5 = MBOX_DT_SPEC_GET(DT_NODELABEL(perf_ch6), mbox);

/* ch4 单帧上限（= mboxes 的 tx_fifo_width cell），MTU 边界的判据来源。 */
#define MBOX_CH4_WIDTH DT_PHA_BY_IDX(DT_NODELABEL(perf_ch5), mboxes, 0, tx_fifo_width)
#define MBOX_CH5_WIDTH DT_PHA_BY_IDX(DT_NODELABEL(perf_ch6), mboxes, 0, tx_fifo_width)

_Static_assert(sizeof(struct mbox_test_msg) == MBOX_CH4_WIDTH,
	       "basic_mtu 用整帧长度打满 ch4；帧长必须等于 ch4 MTU");
_Static_assert(sizeof(struct mbox_test_msg_v2) == MBOX_CH4_WIDTH,
	       "V2 控制帧长度必须等于 ch4 MTU");

/* ------------------------------------------------ V1 数据帧 */

static int send_v1(const struct mbox_dt_spec *spec, uint32_t seq)
{
	struct mbox_test_msg msg = {
		.magic = MBOX_TEST_MAGIC,
		.channel = (uint8_t)spec->channel_id,
		.seq = seq,
	};
	struct mbox_msg m = { .data = &msg, .size = sizeof(msg) };

	for (int i = 0; i < (int)sizeof(msg.payload); i++) {
		msg.payload[i] = (uint8_t)(seq + i);
	}
	return mbox_send_dt(spec, &m);
}

/* ------------------------------------------------ V2 控制帧 */

static int send_v2(const struct mbox_dt_spec *spec, uint8_t op, uint32_t seq,
		   uint8_t status)
{
	struct mbox_test_msg_v2 msg = {
		.magic = MBOX_TEST_MAGIC_V2,
		.op = op,
		.status = status,
		.seq = seq,
	};
	struct mbox_msg m = { .data = &msg, .size = sizeof(msg) };

	return mbox_send_dt(spec, &m);
}

/* ------------------------------------------------ ch5 接收（只用于 fifo 握手） */

static struct mbox_test_msg_v2 ctrl_rx_msg;
static volatile uint32_t ctrl_rx_len;
static volatile uint32_t ctrl_rx_ch;

static K_SEM_DEFINE(ctrl_rx_sem, 0, 8);

static void ctrl_rx_cb(const struct device *dev, mbox_channel_id_t ch,
		       void *user_data, struct mbox_msg *msg)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(ch);
	ARG_UNUSED(user_data);

	if (msg == NULL || msg->data == NULL) {
		return;
	}
	if (msg->size > sizeof(ctrl_rx_msg)) {
		return;
	}
	memcpy(&ctrl_rx_msg, msg->data, msg->size);
	ctrl_rx_len = msg->size;
	ctrl_rx_ch = (uint32_t)ch;
	k_sem_give(&ctrl_rx_sem);
}

static void ctrl_rx_setup(void)
{
	(void)mbox_register_callback(mbox_ch5.dev, mbox_ch5.channel_id,
				     ctrl_rx_cb, NULL);
	/* 使能会顺手排空该通道里遗留的旧帧（例如上次 basic 的 ACK）。 */
	(void)mbox_set_enabled(mbox_ch5.dev, mbox_ch5.channel_id, true);
	while (k_sem_take(&ctrl_rx_sem, K_NO_WAIT) == 0) {
		/* 丢掉陈旧帧 */
	}
}

static int wait_v2_ack(uint32_t seq, uint32_t timeout_ms)
{
	int64_t deadline = k_uptime_get() + timeout_ms;

	while (k_uptime_get() < deadline) {
		if (k_sem_take(&ctrl_rx_sem, K_MSEC(50)) != 0) {
			continue;
		}
		if (ctrl_rx_len >= 8 && ctrl_rx_msg.magic == MBOX_TEST_MAGIC_V2 &&
		    ctrl_rx_msg.op == MBOX_V2_OP_ACK &&
		    ctrl_rx_msg.seq == seq) {
			return 0;
		}
	}
	return -ETIMEDOUT;
}

/* ================================================================ case: basic */

ZTEST(mbox_ctrl, basic)
{
	int ch4_failed = 0;
	int ch5_failed = 0;
	int ret;

	zassert_true(device_is_ready(mbox_ch4.dev), "perf_ch5 device not ready");
	zassert_true(device_is_ready(mbox_ch5.dev), "perf_ch6 device not ready");

	/* 每个 case 开头先让 target 清零它自己的记账（ztest 执行顺序不定）。 */
	ret = send_v2(&mbox_ch4, MBOX_V2_OP_RESET, MBOX_V2_CASE_BASIC,
		      MBOX_V2_ST_OK);
	zassert_equal(ret, 0, "reset frame send failed: %d", ret);
	k_msleep(100);

	/* TC1+TC2：perf_ch5 发 5 条。fifo 深度仅 4，必须留出让 target 排空的时间。 */
	for (uint32_t seq = 0; seq < MBOX_BASIC_CH4_COUNT; seq++) {
		ret = send_v1(&mbox_ch4, seq);
		if (ret != 0) {
			LOG_ERR("ch4 send seq=%u failed: %d", seq, ret);
			ch4_failed++;
		}
		k_msleep(100);
	}

	/* TC3：perf_ch6 发 3 条。 */
	for (uint32_t seq = 0; seq < MBOX_BASIC_CH5_COUNT; seq++) {
		ret = send_v1(&mbox_ch5, seq);
		if (ret != 0) {
			LOG_ERR("ch5 send seq=%u failed: %d", seq, ret);
			ch5_failed++;
		}
		k_msleep(100);
	}

	k_msleep(1000);

	/* TC4：整 MTU 满帧必须被接受。用 V2 magic 发送，避免被 target 计入
	 * perf_ch5 的 5 条 basic 契约帧。 */
	ret = send_v2(&mbox_ch4, MBOX_V2_OP_ECHO, MBOX_MTU_PROBE_SEQ,
		      MBOX_V2_ST_OK);
	zassert_equal(ret, 0, "MTU-full frame rejected: %d (size=%u, width=%u)",
		      ret, (unsigned)sizeof(struct mbox_test_msg_v2),
		      (unsigned)MBOX_CH4_WIDTH);

	zassert_equal(ch4_failed, 0, "perf_ch5 send failures=%d/expected %u",
		      ch4_failed, (unsigned)MBOX_BASIC_CH4_COUNT);
	zassert_equal(ch5_failed, 0, "perf_ch6 send failures=%d/expected %u",
		      ch5_failed, (unsigned)MBOX_BASIC_CH5_COUNT);

	LOG_INF("[CTRL] basic: ch4_sent=%u ch5_sent=%u failed=%d/%d",
		(unsigned)MBOX_BASIC_CH4_COUNT, (unsigned)MBOX_BASIC_CH5_COUNT,
		ch4_failed, ch5_failed);
}

/* ============================================================== case: invalid */

ZTEST(mbox_ctrl, invalid)
{
	const struct device *dev = mbox_ch4.dev;
	uint32_t maxch = mbox_max_channels_get(dev);
	struct mbox_test_msg_v2 m;
	struct mbox_msg bad_data = { .data = NULL, .size = 16 };
	struct mbox_msg oversize_ch5 = { .data = &m, .size = MBOX_CH4_WIDTH + 1 };
	struct mbox_msg oversize_ch6 = { .data = &m, .size = MBOX_CH5_WIDTH + 1 };
	struct mbox_msg good_msg = { .data = &m, .size = sizeof(m) };
	int ret;

	memset(&m, 0, sizeof(m));
	m.magic = MBOX_TEST_MAGIC_V2;
	m.op = MBOX_V2_OP_ACK;

	zassert_true(maxch > mbox_ch5.channel_id,
		     "max_channels=%u does not cover perf_ch6", maxch);

	/* 1) NULL 消息 */
	ret = mbox_send(dev, mbox_ch4.channel_id, NULL);
	zassert_equal(ret, -EINVAL, "send(NULL msg) ret=%d", ret);

	/* 2) 越界通道 */
	ret = mbox_send(dev, maxch, &good_msg);
	zassert_equal(ret, -EINVAL, "send(bad channel=%u) ret=%d", maxch, ret);

	/* 3) ch4 超长帧 */
	ret = mbox_send(dev, mbox_ch4.channel_id, &oversize_ch5);
	zassert_equal(ret, -EMSGSIZE, "send(oversize ch4) ret=%d", ret);

	/* 4) 非空 size 但 data == NULL */
	ret = mbox_send(dev, mbox_ch4.channel_id, &bad_data);
	zassert_equal(ret, -EMSGSIZE, "send(NULL data) ret=%d", ret);

	/* 5) ch6 超长帧 */
	ret = mbox_send(dev, mbox_ch5.channel_id, &oversize_ch6);
	zassert_equal(ret, -EMSGSIZE, "send(oversize ch6) ret=%d", ret);

	/* 6) 越界通道注册回调 */
	ret = mbox_register_callback(dev, maxch, ctrl_rx_cb, NULL);
	zassert_equal(ret, -EINVAL, "register_callback(bad channel) ret=%d", ret);

	/* 7) 越界通道 set_enabled */
	ret = mbox_set_enabled(dev, maxch, true);
	zassert_equal(ret, -EINVAL, "set_enabled(bad channel) ret=%d", ret);

	/* ---- 只读观察项（不判负；旧 report 的 observe 语义保留为日志）----
	 * 驱动现状：api.mtu_get 未接线，Zephyr 的 per-device mbox_mtu_get()
	 * 返回 -ENOSYS。驱动补齐后这条日志会变化，提示同步改判。 */
	ret = mbox_mtu_get(dev);
	LOG_INF("[CTRL] observe mtu_get: ret=%d (recorded -ENOSYS=%d)", ret,
		-ENOSYS);

	/* 旧工程的 size=0 观察项不再实发：零长度写入会让对端读到 FIFO 里的
	 * 陈旧槽位，可能被误计成 basic 帧并污染后续用例。 */
	LOG_INF("[CTRL] observe zero_size: not exercised in shared image");
}

/* ============================================================ case: fifo_full */

ZTEST(mbox_ctrl, fifo_full)
{
	struct mbox_test_msg_v2 m;
	uint32_t ok = 0;
	uint32_t enospc = 0;
	uint32_t other = 0;
	int ret;

	zassert_true(device_is_ready(mbox_ch4.dev), "perf_ch5 device not ready");

	/* 清掉该通道可能遗留的旧帧，并挂上 ch5 的握手接收。 */
	ctrl_rx_setup();

	ret = send_v2(&mbox_ch4, MBOX_V2_OP_RESET, MBOX_V2_CASE_FIFO,
		      MBOX_V2_ST_OK);
	zassert_equal(ret, 0, "reset frame send failed: %d", ret);
	k_msleep(100);

	/* 请 target 屏蔽 ch4 IRQ；收到 ACK 才说明 mask 已生效。 */
	ret = send_v2(&mbox_ch4, MBOX_V2_OP_FIFO_PREP, 0, MBOX_V2_ST_OK);
	zassert_equal(ret, 0, "fifo prep send failed: %d", ret);

	ret = wait_v2_ack(MBOX_FIFO_ACK_SEQ, 3000);
	zassert_equal(ret, 0, "target did not mask IRQ (no FIFO ack)");

	LOG_INF("[CTRL] fifo_full: burst %u msgs (fifo depth=%u)",
		(unsigned)(MBOX_FIFO_DEPTH + 2), (unsigned)MBOX_FIFO_DEPTH);

	for (uint32_t i = 0; i < MBOX_FIFO_DEPTH + 2; i++) {
		memset(&m, 0, sizeof(m));
		m.magic = MBOX_TEST_MAGIC_V2;
		m.op = MBOX_V2_OP_ECHO;
		m.seq = i;

		ret = mbox_send_dt(&mbox_ch4, &(struct mbox_msg){
					   .data = &m, .size = sizeof(m) });
		if (ret == 0) {
			ok++;
		} else if (ret == -ENOSPC) {
			enospc++;
		} else {
			LOG_ERR("[CTRL] burst send[%u] ret=%d", i, ret);
			other++;
		}
	}

	zassert_equal(ok, MBOX_FIFO_DEPTH,
		      "accepted=%u, expect %u (fifo depth)", ok,
		      (unsigned)MBOX_FIFO_DEPTH);
	zassert_equal(enospc, 2, "ENOSPC=%u, expect 2", enospc);
	zassert_equal(other, 0, "other send errors=%u", other);

	/* 等 target 恢复 IRQ 并排空后再返回：否则下一个用例可能在 mask 窗口内
	 * 开始（尤其当 ztest 用例顺序变化时）。这也是 target 侧补排完成的证据。 */
	ret = wait_v2_ack(MBOX_FIFO_DONE_SEQ, 5000);
	zassert_equal(ret, 0, "target did not finish draining after re-enable");
}

/* ================================================== 2026-11-27 扩展用例 */

static uint8_t big[MBOX_BIG_CRC_TOTAL];

static int wait_v2_op(uint8_t op, uint32_t seq, uint32_t timeout_ms,
		      struct mbox_test_msg_v2 *out)
{
	int64_t deadline = k_uptime_get() + timeout_ms;

	while (k_uptime_get() < deadline) {
		if (k_sem_take(&ctrl_rx_sem, K_MSEC(50)) != 0) {
			continue;
		}
		if (ctrl_rx_len >= 8 && ctrl_rx_msg.magic == MBOX_TEST_MAGIC_V2 &&
		    ctrl_rx_msg.op == op && ctrl_rx_msg.seq == seq) {
			if (out != NULL) {
				memcpy(out, &ctrl_rx_msg, sizeof(*out));
			}
			return 0;
		}
	}
	return -ETIMEDOUT;
}

struct big_crc_result {
	uint32_t crc;
	uint32_t tgt_crc;
	uint32_t tgt_stat;
	uint32_t got;
	uint32_t chunk_err;
	uint32_t ack_timeout;
	uint32_t send_fail;
};

/* 4 KB / 79 片 DATA + 逐片 ACK + DONE/STAT。判据在调用方。 */
static void run_big_crc(struct big_crc_result *res)
{
	struct mbox_test_msg_v2 m;
	struct mbox_test_msg_v2 a;

	memset(res, 0, sizeof(*res));
	res->tgt_stat = MBOX_V2_ST_TIMEOUT;
	ctrl_rx_setup();

	/* 让 target 清空本轮记账并进入 big 模式。 */
	memset(&m, 0, sizeof(m));
	m.magic = MBOX_TEST_MAGIC_V2;
	m.op = MBOX_V2_OP_RESET;
	m.seq = MBOX_V2_CASE_BIG;

	struct mbox_msg reset_msg = { .data = &m, .size = sizeof(m) };

	(void)mbox_send_dt(&mbox_ch4, &reset_msg);
	k_msleep(100);

	for (uint32_t i = 0; i < MBOX_BIG_CRC_TOTAL; i++) {
		big[i] = MBOX_BIG_CRC_PATTERN(i);
	}
	res->crc = mbox_test_crc32(big, MBOX_BIG_CRC_TOTAL, 0);

	for (uint32_t c = 0; c < MBOX_BIG_CRC_CHUNKS; c++) {
		uint32_t off = c * (uint32_t)MBOX_TEST_V2_DATA_LEN;
		uint32_t n = MIN((uint32_t)MBOX_TEST_V2_DATA_LEN,
				 (uint32_t)MBOX_BIG_CRC_TOTAL - off);

		memset(&m, 0, sizeof(m));
		m.magic = MBOX_TEST_MAGIC_V2;
		m.op = MBOX_V2_OP_DATA;
		m.seq = c;
		memcpy(m.payload, &big[off], n);

		struct mbox_msg msg = { .data = &m, .size = sizeof(m) };

		if (mbox_send_dt(&mbox_ch4, &msg) != 0) {
			res->send_fail++;
		}
		if (wait_v2_op(MBOX_V2_OP_ACK, c, 500, NULL) != 0) {
			res->ack_timeout++;
			continue;
		}
		if (ctrl_rx_msg.status != MBOX_V2_ST_OK) {
			res->chunk_err++;
		}
	}

	memset(&m, 0, sizeof(m));
	m.magic = MBOX_TEST_MAGIC_V2;
	m.op = MBOX_V2_OP_DONE;
	m.seq = MBOX_BIG_CRC_CHUNKS;
	m.aux = res->crc;

	struct mbox_msg done = { .data = &m, .size = sizeof(m) };

	(void)mbox_send_dt(&mbox_ch4, &done);

	if (wait_v2_op(MBOX_V2_OP_STAT, MBOX_BIG_CRC_CHUNKS, 5000, &a) == 0) {
		res->tgt_crc = a.aux;
		res->tgt_stat = a.status;
		memcpy(&res->got, &a.payload[0], 4);
	} else {
		res->tgt_stat = MBOX_V2_ST_TIMEOUT;
	}
}

ZTEST(mbox_ctrl, big_payload_crc)
{
	struct big_crc_result r;

	run_big_crc(&r);
	ZT_INFO("big_payload_crc",
		"bytes=%u,tgt_recv=%u,crc=0x%08x,tgt_crc=0x%08x,tgt_st=%u",
		(unsigned)MBOX_BIG_CRC_TOTAL, r.got, r.crc, r.tgt_crc, r.tgt_stat);

	zassert_equal(r.got, MBOX_BIG_CRC_TOTAL,
		      "target reassembled %u of %u bytes", r.got,
		      (unsigned)MBOX_BIG_CRC_TOTAL);
	zassert_equal(r.tgt_stat, MBOX_V2_ST_OK,
		      "target verdict stat=%u", r.tgt_stat);
	zassert_equal(r.tgt_crc, r.crc,
		      "crc mismatch: ctrl=0x%08x tgt=0x%08x", r.crc, r.tgt_crc);
}

ZTEST(mbox_ctrl, big_crc_chunk_ack)
{
	struct big_crc_result r;

	run_big_crc(&r);
	ZT_INFO("big_crc_chunk_ack", "chunks=%u,chunk_err=%u,ack_timeout=%u,send_fail=%u",
		(unsigned)MBOX_BIG_CRC_CHUNKS, r.chunk_err, r.ack_timeout,
		r.send_fail);

	zassert_equal(r.chunk_err, 0, "chunk_err=%u", r.chunk_err);
	zassert_equal(r.ack_timeout, 0, "ack_timeout=%u", r.ack_timeout);
	zassert_equal(r.send_fail, 0, "send_fail=%u", r.send_fail);
}

/* consumer ch2/ch3：同通道 ECHO -> ACK（8 B 帧）。 */
static int run_consumer(const struct mbox_dt_spec *spec)
{
	struct mbox_test_probe req = {
		.magic = MBOX_TEST_MAGIC_V2,
		.op = MBOX_V2_OP_ECHO,
		.status = MBOX_V2_ST_OK,
		.seq = (uint32_t)spec->channel_id,
	};
	struct mbox_msg msg = { .data = &req, .size = sizeof(req) };

	/* 清掉 ch5 上可能的陈旧 ACK，避免与 consumer 的 seq 撞车。 */
	ctrl_rx_setup();

	(void)mbox_register_callback(spec->dev, spec->channel_id, ctrl_rx_cb, NULL);
	(void)mbox_set_enabled(spec->dev, spec->channel_id, true);
	while (k_sem_take(&ctrl_rx_sem, K_NO_WAIT) == 0) {
	}

	if (mbox_send_dt(spec, &msg) != 0) {
		return -EIO;
	}
	if (wait_v2_op(MBOX_V2_OP_ACK, req.seq, 5000, NULL) != 0) {
		return -ETIMEDOUT;
	}
	if (ctrl_rx_len != sizeof(req) || ctrl_rx_ch != (uint32_t)spec->channel_id) {
		return -EBADMSG;
	}
	return (ctrl_rx_msg.status == MBOX_V2_ST_OK) ? 0 : -EINVAL;
}

ZTEST(mbox_ctrl, consumer_ch2)
{
	int rc = run_consumer(&mbox_ch2);

	ZT_INFO("consumer_ch2", "ch=%u,size=%u,ret=%d",
		(unsigned)mbox_ch2.channel_id,
		(unsigned)sizeof(struct mbox_test_probe), rc);
	zassert_ok(rc, "consumer ch2 roundtrip failed: %d", rc);
}

ZTEST(mbox_ctrl, consumer_ch3)
{
	int rc = run_consumer(&mbox_ch3);

	ZT_INFO("consumer_ch3", "ch=%u,size=%u,ret=%d",
		(unsigned)mbox_ch3.channel_id,
		(unsigned)sizeof(struct mbox_test_probe), rc);
	zassert_ok(rc, "consumer ch3 roundtrip failed: %d", rc);
}

/* RTC 同步（cpu2 不拥有 RTC）：两轮 TS 请求向 cpu1 取时间戳，
 * 用 target 返回的两轮 epoch 判定"两轮差 ≤2 s / 单调"。
 * 原实现由 cpu2 也打开 &rtc 本地读数；该配置会把 IRQ16 抢到 cpu2 的
 * rtc_ls ISR（alarm_cb=NULL）并清掉 alarm 标志，导致 cpu1 rtc_ls 的
 * alarm_fires 收不到。按"一个外设只归一个核"，RTC 由 cpu1 独占。 */
struct rtc_sync_result {
	uint32_t e_tgt[2];
	int32_t delta;
	int32_t advance;
	uint32_t bad;
	uint32_t tgt_bad;
};

static void run_rtc_sync(struct rtc_sync_result *res)
{
	struct mbox_test_msg_v2 m;
	struct mbox_test_msg_v2 a;

	memset(res, 0, sizeof(*res));
	res->advance = -1;

	ctrl_rx_setup();

	/* 让 target 清空上一轮的 RTC 快照。 */
	memset(&m, 0, sizeof(m));
	m.magic = MBOX_TEST_MAGIC_V2;
	m.op = MBOX_V2_OP_RESET;
	m.seq = MBOX_V2_CASE_RTC;

	struct mbox_msg reset_msg = { .data = &m, .size = sizeof(m) };

	(void)mbox_send_dt(&mbox_ch4, &reset_msg);
	k_msleep(100);

	for (uint32_t r = 0; r < 2; r++) {
		memset(&m, 0, sizeof(m));
		m.magic = MBOX_TEST_MAGIC_V2;
		m.op = MBOX_V2_OP_TS;
		m.seq = r + 1;

		struct mbox_msg msg = { .data = &m, .size = sizeof(m) };

		if (mbox_send_dt(&mbox_ch4, &msg) != 0) {
			res->bad++;
			continue;
		}
		if (wait_v2_op(MBOX_V2_OP_TS, r + 1, 3000, &a) != 0) {
			res->bad++;
			continue;
		}
		res->e_tgt[r] = a.aux;
		res->tgt_bad |= a.status;
		if (r == 0) {
			memcpy(&res->advance, &a.payload[0], 4);
		}
	}

	res->delta = (int32_t)res->e_tgt[1] - (int32_t)res->e_tgt[0];
}

ZTEST(mbox_ctrl, rtc_sync_delta)
{
	struct rtc_sync_result r;

	run_rtc_sync(&r);
	ZT_INFO("rtc_sync_delta", "e_tgt1=%u,e_tgt2=%u,delta_s=%d,frame_bad=%u,tgt_bad=%u",
		r.e_tgt[0], r.e_tgt[1], (int)r.delta, r.bad, r.tgt_bad);

	zassert_equal(r.bad, 0, "frame_bad=%u", r.bad);
	zassert_equal(r.tgt_bad, 0, "target reported bad=%u", r.tgt_bad);
	/* 两轮都由 target 同一 RTC 给出：差应在 [0,2] s（1 Hz 计数，不倒退） */
	zassert_true(r.delta >= 0 && r.delta <= 2,
		     "two-round target RTC delta %d s out of [0,2]", (int)r.delta);
}

ZTEST(mbox_ctrl, rtc_sync_monotonic)
{
	struct rtc_sync_result r;

	run_rtc_sync(&r);
	ZT_INFO("rtc_sync_monotonic", "e_tgt1=%u,e_tgt2=%u,frame_bad=%u",
		r.e_tgt[0], r.e_tgt[1], r.bad);

	zassert_equal(r.bad, 0, "frame_bad=%u", r.bad);
	zassert_equal(r.tgt_bad, 0, "target reported bad=%u", r.tgt_bad);
	zassert_true((int32_t)r.e_tgt[1] >= (int32_t)r.e_tgt[0],
		     "target epoch not monotonic: %u -> %u", r.e_tgt[0],
		     r.e_tgt[1]);
}

ZTEST(mbox_ctrl, rtc_read_advances)
{
	struct rtc_sync_result r;

	run_rtc_sync(&r);
	ZT_INFO("rtc_read_advances", "tgt_advance_s=%d,frame_bad=%u,tgt_bad=%u",
		(int)r.advance, r.bad, r.tgt_bad);

	zassert_equal(r.bad, 0, "frame_bad=%u", r.bad);
	zassert_equal(r.tgt_bad, 0, "target reported bad=%u", r.tgt_bad);
	zassert_true(r.advance >= 0 && r.advance <= 3,
		     "target RTC advance %d s out of [0,3]", (int)r.advance);
}

/* mbox 组期间停掉 cpu2 echo_peer：它独占 perf_ch5 RX 并向 perf_ch6 回环，
 * 会与 4 KB/ACK 和 RTC 用例的 ch4/ch5 收发竞争。停止/恢复幂等，teardown
 * 在用例失败后也会执行。 */
static void *mbox_ctrl_setup(void)
{
	(void)echo_peer_stop();
	return NULL;
}

static void mbox_ctrl_teardown(void *data)
{
	ARG_UNUSED(data);
	(void)echo_peer_resume();
}

ZTEST_SUITE(mbox_ctrl, NULL, mbox_ctrl_setup, NULL, NULL, mbox_ctrl_teardown);
