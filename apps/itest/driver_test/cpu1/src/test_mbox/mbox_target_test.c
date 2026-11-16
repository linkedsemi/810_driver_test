/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * mbox target（cpu1）—— 本地 ztest 套件。
 *
 * 执行时序：itest 先让 cpu2 跑完整组 controller 用例（它向我们发帧），
 * 然后才在 cpu1 上启动本套件。因此这里不驱动任何硬件、也不直接读"当前
 * 计数"——只读常驻线程锁存的 case 快照。
 *
 * basic 的四项判据（条数 / pattern / 序号 / 校验错）来自一次完成事件的
 * 原子快照：条数 = 5/3，pattern 与序号错误均为 0。fifo_full 判据是
 * 恢复 IRQ 后补排的帧数 = FIFO 深度且无丢弃。
 */

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <zephyr/logging/log.h>

#include "mbox_test_protocol.h"
#include "mbox_target_state.h"

LOG_MODULE_REGISTER(mbox_tgt_test, LOG_LEVEL_INF);

#define MBOX_TGT_WAIT_MS 10000U

ZTEST(mbox_target, basic)
{
	struct mbox_target_basic_result r;
	int rc = mbox_target_wait_basic(MBOX_TGT_WAIT_MS);

	zassert_equal(rc, 0,
		      "basic contract not completed within %u ms "
		      "(controller did not run or frames were lost)",
		      (unsigned)MBOX_TGT_WAIT_MS);

	mbox_target_get_basic(&r);

	/* 判据 1：条数 */
	zassert_equal(r.rx_ch4, MBOX_BASIC_CH4_COUNT,
		      "perf_ch5 rx=%u, expect %u", r.rx_ch4,
		      (unsigned)MBOX_BASIC_CH4_COUNT);
	zassert_equal(r.rx_ch5, MBOX_BASIC_CH5_COUNT,
		      "perf_ch6 rx=%u, expect %u", r.rx_ch5,
		      (unsigned)MBOX_BASIC_CH5_COUNT);

	/* 判据 2：payload pattern（verify 覆盖 magic/channel/payload） */
	zassert_equal(r.verify_err_ch4, 0, "perf_ch5 verify_err=%u",
		      r.verify_err_ch4);
	zassert_equal(r.verify_err_ch5, 0, "perf_ch6 verify_err=%u",
		      r.verify_err_ch5);

	/* 判据 3：序号连续性 */
	zassert_equal(r.seq_err_ch4, 0, "perf_ch5 seq_err=%u", r.seq_err_ch4);
	zassert_equal(r.seq_err_ch5, 0, "perf_ch6 seq_err=%u", r.seq_err_ch5);

	LOG_INF("[TGT] basic: ch4=%u ch5=%u verify=%u/%u seq=%u/%u",
		r.rx_ch4, r.rx_ch5, r.verify_err_ch4, r.verify_err_ch5,
		r.seq_err_ch4, r.seq_err_ch5);
}

ZTEST(mbox_target, invalid)
{
	/* 异常参数的判据全部在 controller 侧（mbox_send/register/set_enabled
	 * 的返回值），target 侧没有可校验的行为。本用例只声明"待机"，
	 * 不是行为证据；controller 的 invalid 用例失败同样会让本 group 失败。 */
	LOG_INF("[TGT] invalid: criterion lives on controller; target idle");
}

ZTEST(mbox_target, fifo_full)
{
	uint32_t rx = 0, drop = 0;
	int rc = mbox_target_wait_fifo(MBOX_TGT_WAIT_MS);

	zassert_equal(rc, 0,
		      "fifo_full drain sequence not completed within %u ms",
		      (unsigned)MBOX_TGT_WAIT_MS);

	mbox_target_get_fifo(&rx, &drop);

	zassert_equal(rx, MBOX_FIFO_DEPTH,
		      "drained=%u, expect %u", rx,
		      (unsigned)MBOX_FIFO_DEPTH);
	zassert_equal(drop, 0, "drop=%u", drop);

	LOG_INF("[TGT] fifo_full: drained=%u drop=%u", rx, drop);
}

ZTEST_SUITE(mbox_target, NULL, NULL, NULL, NULL, NULL);
