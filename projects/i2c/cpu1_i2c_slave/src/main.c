/*
 * Copyright (c) 2026 LinkedSemi
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * 纯 I2C 测试 —— cpu1 slave 侧入口（i2c6，地址 0x58）。
 *
 * 不调用 zt_run_all()：test_main 不得返回（§4.1 dispatcher k_thread_join），
 * 逐项 ztest 由 dispatcher 按 'E' 事件运行（i2c_slave_test.c）。
 */

#include "i2c_slave_test.h"
#include "i2c_test_protocol.h"

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "rlog.h"

LOG_MODULE_REGISTER(i2c_slave_main, LOG_LEVEL_INF);

void test_main(void)
{
	/* 单出口（§6.9.3/§6.11.5）：本核是从核 ⇒ 逐项输出经
	 * tc_util_user_override.h 指向 RLOG，由主核统一打印。 */
	rlog_secondary_init();
	RLOG_ZT_BOOT("TGT");

	LOG_INF("[CPU1 I2C_TGT] slave test started");	/* 角色 banner（harness 依赖） */

	target_test_init();
	target_dispatcher_run();
}
