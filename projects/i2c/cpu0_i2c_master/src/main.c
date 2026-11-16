/*
 * Copyright (c) 2026 LinkedSemi
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * 纯 I2C 测试 —— cpu2 master 侧入口（i2c5，从机地址 0x58）。
 *
 * 测试项与断言在 i2c_master_test.c（每项一个 ZTEST）；本文件只负责
 * ztest 运行、单出口转发与收尾判定。
 */

#include "i2c_test_protocol.h"

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/ztest.h>

#include "ztest_glue.h"
#include "rlog.h"
#include "test_results.h"

LOG_MODULE_REGISTER(i2c_master_main, LOG_LEVEL_INF);

void test_main(void)
{
	zt_init("CTRL");

	/* 单出口（SPEC_REFERENCE §6.9.3）：本核是**主核**（唯一串口出口），收下
	 * 从核经 RLOG 送来的行，加**核信封**原样转发（§6.9.4 分拣凭据）。 */
	rlog_primary_init();
	rlog_set_relay_envelope(I2C_TEST_PREFIX, "TGT");

	LOG_INF("[CPU2 I2C_CTRL] master test started");	/* 角色 banner（harness 依赖） */

	zt_run_all();

	/* 等从核 DONE（期间反复 drain，给从核 FIFO 腾空间）。fail-closed：
	 * 没等到 DONE、或接收侧跳号/坏帧/缓冲满 ⇒ 判失败。 */
	bool sec_ok = rlog_wait_secondary_done(RLOG_TX_TIMEOUT_MS);
	bool any_fail = !sec_ok || (rlog_lost() != 0U);

	if (!sec_ok) {
		printk("[CTRL] secondary check FAILED: %s lost=%u\n",
		       rlog_secondary_silent() ? "SECONDARY_SILENT"
					       : "SECONDARY_INCOMPLETE",
		       (unsigned)rlog_lost());
	}
	for (int i = 0; i < TR_MAX_COUNT; i++) {
		if (test_results[i] == TR_FAIL) {
			any_fail = true;
			break;
		}
	}

	printk("PROJECT EXECUTION %s\n", any_fail ? "FAILED" : "SUCCESSFUL");

	/* test_main 不得返回（CLAUDE.md §4.1）：返回会补打一条晚于从核 DONE
	 * 的收尾标记，破坏"完成标记是整条流最后一个"（§6.9.3）。 */
	k_sleep(K_FOREVER);
}
