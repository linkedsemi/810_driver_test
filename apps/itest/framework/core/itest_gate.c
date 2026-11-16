/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 测试执行许可闸门。契约与入口清单见 itest_gate.h。
 *
 * 这里只有三个状态量：一个 latch 位、一条原因字符串指针、以及"是否已经
 * 打过提醒"的节拍计数（节拍在 itest_watchdog.c 里）。没有解锁路径。
 */
#include "itest_gate.h"

#include <errno.h>

#include <zephyr/kernel.h>

static volatile bool latched;
static const char *latch_why;

bool itest_gate_blocked(void)
{
	return latched;
}

void itest_gate_latch(const char *why)
{
	if (latched) {
		return;
	}
	/* 原因先写、锁存位后置：别的线程看到 latched 时，原因一定已经可读。 */
	latch_why = (why != NULL) ? why : "a suite timed out";
	latched = true;

	printk("[itest] RESET REQUIRED: %s\n", latch_why);
	printk("[itest] further `itest run` groups are refused until the board "
	       "is reset\n");
}

int itest_gate_check(const char *where, const char *what)
{
	const char *w = (where != NULL) ? where : "request";

	if (!latched) {
		return ITEST_GATE_OK;
	}

	/* 每次拒绝都重述一次锁存原因：这条日志往往是复位前最后一条证据，
	 * 只写"被拒绝"而不写"为什么"等于让下一个人再查一遍。 */
	printk("[itest] RESET REQUIRED: %s\n", latch_why);
	if (what != NULL) {
		printk("[itest] REFUSING %s '%s': RESET the board, then run tests "
		       "again\n", w, what);
	} else {
		printk("[itest] REFUSING %s: RESET the board, then run tests again\n",
		       w);
	}

	return -EBUSY;
}
