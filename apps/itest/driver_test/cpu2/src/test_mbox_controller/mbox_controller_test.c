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

LOG_MODULE_REGISTER(mbox_ctrl, LOG_LEVEL_INF);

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

ZTEST_SUITE(mbox_ctrl, NULL, NULL, NULL, NULL, NULL);
