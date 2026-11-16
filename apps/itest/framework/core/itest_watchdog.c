/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Per-test hang watchdog. See itest_watchdog.h for the contract and limits.
 *
 * 默认路径（任务 26 第 4 条）：不杀任何线程。常驻的**deadline 监督线程**
 * 只看“这个套件被允许多久”，越界就自己输出 TIMEOUT + RESET REQUIRED 并
 * 锁存到复位，于是“卡住的组”不必等一个永远不会返回的调用。
 * 强杀（k_thread_abort）只在显式 -DITEST_WATCHDOG_ENABLE 时存在：它会留下
 * 锁与半截外设状态，所以不做默认行为。
 *
 * 锁存位在 itest_gate 里（本模块只负责在越界时**写**它），因为“超时之后
 * 还能不能发新的测试请求”是全局结论，不能只由组运行器一处检查。
 */
#include "itest_watchdog.h"

#include "itest_gate.h"

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <zephyr/ztest_test.h>
#include <string.h>

#define ITEST_WD_POLL_MS 100
#define ITEST_WD_NAME_LEN 32

static const char *current_suite __maybe_unused;
static uint32_t timeout_ms __maybe_unused = ITEST_TEST_TIMEOUT_MS;
static char last_test[ITEST_WD_NAME_LEN] __maybe_unused;
static uint32_t last_change_ms __maybe_unused;
static volatile bool timed_out;

#define ITEST_WD_TIMEOUT_SLOTS 8
static char timeout_suites[ITEST_WD_TIMEOUT_SLOTS][ITEST_WD_NAME_LEN];
static int timeout_suite_count;
static bool ledger_full_warned;

bool itest_watchdog_take_timeout(void)
{
	bool v = timed_out;

	timed_out = false;
	return v;
}

void itest_watchdog_record_timeout(const char *suite)
{
	if (suite == NULL) {
		return;
	}

	for (int i = 0; i < timeout_suite_count; i++) {
		if (strcmp(timeout_suites[i], suite) == 0) {
			return;
		}
	}
	if (timeout_suite_count < ITEST_WD_TIMEOUT_SLOTS) {
		strncpy(timeout_suites[timeout_suite_count], suite,
			ITEST_WD_NAME_LEN - 1);
		timeout_suites[timeout_suite_count][ITEST_WD_NAME_LEN - 1] = '\0';
		timeout_suite_count++;
	} else if (!ledger_full_warned) {
		/* 台账满了以后，再超时的套件不会被记下，`itest summary` 会把它
		 * 显示成“没跑过”而不是“超时”——这比丢一条日志更容易误判，
		 * 所以至少说一次。 */
		ledger_full_warned = true;
		printk("[itest] WARN: timeout ledger full (%d), "
		       "'%s' and later timeouts will not be attributed\n",
		       ITEST_WD_TIMEOUT_SLOTS, suite);
	}
}

bool itest_watchdog_suite_timed_out(const char *suite)
{
	if (suite == NULL) {
		return false;
	}

	for (int i = 0; i < timeout_suite_count; i++) {
		if (strcmp(timeout_suites[i], suite) == 0) {
			return true;
		}
	}
	return false;
}

/* ------------------------------------------------ 主控 deadline（监督面）
 *
 * 这一段**无条件编入**（不再是“默认空实现”）：它不杀任何线程，只按墙钟
 * 时间判断“这一个套件允许跑多久”。为什么必须是独立线程：
 * `z_ztest_run_test_suite()` 卡住时不会返回，放在它后面的时间比较永远
 * 到不了。所以 deadline 在调用**之前**武装，越界由这里输出。
 */
#define ITEST_WD_LATCH_REMIND_MS 30000u

static volatile bool dl_armed;
static volatile bool dl_expired;
static const char *volatile dl_suite;
static volatile uint32_t dl_start_ms;
static volatile uint32_t dl_budget_ms;
static uint32_t latch_note_ms;
static bool wd_started;

void itest_watchdog_arm(const char *suite, uint32_t budget_ms)
{
	dl_suite = suite;
	/* 夹进 [1, ITEST_DEADLINE_CEIL_MS]：监督线程的越界判定是有符号
	 * 32 位差值，预算溢出会变成“永不超时”；这里夹一次，即使调用方
	 * 忘了 clamp 也安全。 */
	dl_budget_ms = itest_deadline_clamp(budget_ms);
	dl_expired = false;
	dl_start_ms = k_uptime_get_32();
	dl_armed = true;
}

void itest_watchdog_disarm(void)
{
	dl_armed = false;
	dl_suite = NULL;
}

bool itest_watchdog_expired(void)
{
	return dl_expired;
}

/* 监督线程：只看两个数（起始时间、预算），不碰测试线程、不持锁。 */
static void supervise_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	while (true) {
		if (dl_armed && !dl_expired &&
		    (int32_t)(k_uptime_get_32() - dl_start_ms) >=
			    (int32_t)dl_budget_ms) {
			const char *suite = dl_suite;

			dl_expired = true;
			/* 套件若还能返回，runner 会经 take_timeout() 看到这一位，
			 * 把本组判成 TIMEOUT/INCOMPLETE 并停下；返回不了也已经有
			 * 下面这条独立输出，不必等 shell。 */
			timed_out = true;
			itest_watchdog_record_timeout(suite);
			printk("[itest] TIMEOUT suite '%s' exceeded %u ms "
			       "(runner has not returned)\n",
			       (suite != NULL) ? suite : "?",
			       (unsigned int)dl_budget_ms);
			printk("[itest]        the stuck case cannot be terminated safely; "
			       "this group stops here\n");
			/* 锁存就是“从这一刻起，任何新的测试请求都不许发”——
			 * 写入口只有 itest_gate，读侧由各入口经 itest_gate_check()
			 * 统一判定（本地组/run all/CPU2-only/直接 peer START）。 */
			itest_gate_latch("a suite timed out");
		} else if (itest_gate_blocked()) {
			if ((k_uptime_get_32() - latch_note_ms) >=
				   ITEST_WD_LATCH_REMIND_MS) {
				latch_note_ms = k_uptime_get_32();
				printk("[itest] still latched: reset the board before running "
				       "another group\n");
			}
		} else {
			/* 未锁存时把节拍对齐到当前时刻：提醒从锁存那一刻起算。 */
			latch_note_ms = k_uptime_get_32();
		}

		k_msleep(ITEST_WD_POLL_MS);
	}
}

#if defined(ITEST_WATCHDOG_ENABLE)
/* 显式开启时的强杀监控（默认关闭；任务 26 第 4 条明确不恢复默认强杀）。
 * 与 deadline 监督线程并存：一个负责“让组结束”，一个负责“把结束不了
 * 的组报出来”。 */
static bool is_current_test(const char *name)
{
	struct ztest_unit_test *t = NULL;

	if (current_suite == NULL || name == NULL || name[0] == '\0') {
		return false;
	}

	while ((t = z_ztest_get_next_test(current_suite, t)) != NULL) {
		/* k_thread_name_set() keeps at most CONFIG_THREAD_MAX_NAME_LEN-1
		 * characters, so a test whose name is longer than that never
		 * matched with strcmp() and the watchdog silently skipped it. */
		if (t->name != NULL &&
		    strncmp(t->name, name, CONFIG_THREAD_MAX_NAME_LEN - 1) == 0) {
			return true;
		}
	}
	return false;
}

struct find_ctx {
	const struct k_thread *thread;
	char name[ITEST_WD_NAME_LEN];
};

static void find_cb(const struct k_thread *thread, void *user_data)
{
	struct find_ctx *ctx = user_data;
	const char *name = k_thread_name_get(thread);

	if (is_current_test(name)) {
		ctx->thread = thread;
		strncpy(ctx->name, name, sizeof(ctx->name) - 1);
		ctx->name[sizeof(ctx->name) - 1] = '\0';
	}
}

static void monitor_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	while (true) {
		struct find_ctx ctx = {0};

		if (current_suite != NULL) {
			k_thread_foreach(find_cb, &ctx);
		}

		if (ctx.thread == NULL) {
			last_test[0] = '\0';
		} else if (strcmp(ctx.name, last_test) != 0) {
			strncpy(last_test, ctx.name, sizeof(last_test) - 1);
			last_test[sizeof(last_test) - 1] = '\0';
			last_change_ms = k_uptime_get_32();
		} else if ((k_uptime_get_32() - last_change_ms) > timeout_ms) {
			printk("[itest] TIMEOUT %s::%s after %u ms, aborting test thread\n",
			       current_suite, last_test, timeout_ms);
			timed_out = true;
			k_thread_abort((struct k_thread *)ctx.thread);
			last_test[0] = '\0';
		}

		k_msleep(ITEST_WD_POLL_MS);
	}
}

static K_THREAD_STACK_DEFINE(wd_kill_stack, 1024);
static struct k_thread wd_kill_thread_data;
#endif /* ITEST_WATCHDOG_ENABLE */

static K_THREAD_STACK_DEFINE(wd_stack, 1024);
static struct k_thread wd_thread_data;

void itest_watchdog_start(void)
{
	if (wd_started) {
		return;
	}
	wd_started = true;

	k_thread_create(&wd_thread_data, wd_stack, K_THREAD_STACK_SIZEOF(wd_stack),
			supervise_thread, NULL, NULL, NULL,
			K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	k_thread_name_set(&wd_thread_data, "itest_dl");

#if defined(ITEST_WATCHDOG_ENABLE)
	k_thread_create(&wd_kill_thread_data, wd_kill_stack,
			K_THREAD_STACK_SIZEOF(wd_kill_stack),
			monitor_thread, NULL, NULL, NULL,
			K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	k_thread_name_set(&wd_kill_thread_data, "itest_wd");
#endif
}

void itest_watchdog_set_suite(const char *suite)
{
	current_suite = suite;
	last_test[0] = '\0';
}

void itest_watchdog_set_timeout(uint32_t ms)
{
	timeout_ms = ms;
}

static int itest_watchdog_init(void)
{
	itest_watchdog_start();
	return 0;
}
SYS_INIT(itest_watchdog_init, APPLICATION, 50);
