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
#include "ztest_glue.h"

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

/* ---------------------------------------------------------------- 4 KiB CRC */

/* 4096 B pattern 的期望 CRC32（不额外驻留 4 KiB 缓冲）。 */
static uint32_t pattern_crc32(void)
{
	uint32_t crc = ~0u;

	for (uint32_t n = 0; n < MBOX_BIG_CRC_TOTAL; n++) {
		crc ^= MBOX_BIG_CRC_PATTERN(n);
		for (int b = 0; b < 8; b++) {
			crc = (crc >> 1) ^ (0xEDB88320u * (crc & 1u));
		}
	}
	return ~crc;
}

ZTEST(mbox_target, big_payload_crc)
{
	struct mbox_target_big_result r;
	int rc = mbox_target_wait_big(MBOX_TGT_WAIT_MS);

	zassert_equal(rc, 0, "big_crc not completed within %u ms",
		      (unsigned)MBOX_TGT_WAIT_MS);
	mbox_target_get_big(&r);

	ZT_INFO("big_payload_crc", "got=%u,pattern_err=%u,ack_err=%u,crc=0x%08x,stat=%u",
		r.got, r.pattern_err, r.ack_err, r.crc, r.stat);

	zassert_equal(r.got, MBOX_BIG_CRC_TOTAL,
		      "reassembled %u of %u bytes", r.got,
		      (unsigned)MBOX_BIG_CRC_TOTAL);
	zassert_equal(r.pattern_err, 0, "pattern_err=%u", r.pattern_err);
	zassert_equal(r.stat, MBOX_V2_ST_OK, "target verdict stat=%u", r.stat);
	zassert_equal(r.crc, pattern_crc32(),
		      "target crc=0x%08x != pattern crc=0x%08x", r.crc,
		      pattern_crc32());
}

ZTEST(mbox_target, big_crc_chunk_ack)
{
	struct mbox_target_big_result r;
	int rc = mbox_target_wait_big(MBOX_TGT_WAIT_MS);

	zassert_equal(rc, 0, "big_crc not completed within %u ms",
		      (unsigned)MBOX_TGT_WAIT_MS);
	mbox_target_get_big(&r);

	ZT_INFO("big_crc_chunk_ack", "ack_err=%u,got=%u", r.ack_err, r.got);

	zassert_equal(r.ack_err, 0, "ch5 ACK send failures=%u", r.ack_err);
	zassert_equal(r.got, MBOX_BIG_CRC_TOTAL,
		      "only %u of %u bytes received", r.got,
		      (unsigned)MBOX_BIG_CRC_TOTAL);
}

/* ------------------------------------------------------------ consumer probes */

ZTEST(mbox_target, consumer_ch2)
{
	uint32_t count = 0;
	bool ok = false;

	mbox_target_get_probe(0, &count, &ok);
	ZT_INFO("consumer_ch2", "count=%u,ok=%d", count, (int)ok);

	zassert_true(count > 0, "no ECHO frame received on ch2 (espi1)");
	zassert_true(ok, "ch2 ECHO was not ACKed back on the same channel");
}

ZTEST(mbox_target, consumer_ch3)
{
	uint32_t count = 0;
	bool ok = false;

	mbox_target_get_probe(1, &count, &ok);
	ZT_INFO("consumer_ch3", "count=%u,ok=%d", count, (int)ok);

	zassert_true(count > 0, "no ECHO frame received on ch3 (vuart1)");
	zassert_true(ok, "ch3 ECHO was not ACKed back on the same channel");
}

/* -------------------------------------------------------------- RTC sync */

ZTEST(mbox_target, rtc_read_advances)
{
	int32_t advance = -1;
	uint32_t e1 = 0;
	uint32_t e2 = 0;
	uint32_t bad = 0;
	uint32_t count = 0;

	mbox_target_get_rtc(&advance, &e1, &e2, &bad, &count);
	ZT_INFO("rtc_read_advances", "e1=%u,e2=%u,advance_s=%d,bad=%u,count=%u",
		e1, e2, advance, bad, count);

	zassert_true(count > 0, "no RTC timestamp request handled by target");
	zassert_equal(bad, 0, "target RTC read errors=%u", bad);
	zassert_true(advance >= 0 && advance <= 3,
		     "RTC advance %d s out of [0,3] (1 Hz counter expected)",
		     advance);
}

ZTEST_SUITE(mbox_target, NULL, NULL, NULL, NULL, NULL);
