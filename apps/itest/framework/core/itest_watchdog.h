/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Per-test hang watchdog for the integrated runner.
 *
 * **默认只开 deadline 监督**（任务 26 第 4 条）：不杀任何线程，只有一个
 * 常驻监督线程 + 一组 arm/disarm 接口，用来让“卡住的组”在预算到点时被
 * 输出成 TIMEOUT/INCOMPLETE。强杀路径要显式 -DITEST_WATCHDOG_ENABLE。
 *
 * 强杀路径（非默认）的边界：ztest runs each test in a static thread and joins
 * it with K_FOREVER, so one hanging test blocks the shell and every later
 * suite. This monitor finds the ztest thread by the test name it sets, and
 * aborts it after ITEST_TEST_TIMEOUT_MS. Aborting the test thread makes ztest's
 * join return; the suite continues with the next test and the group runner
 * moves on.
 *
 * 为什么默认关强杀：强杀一条用例线程会在它握着的锁/外设状态上留下半截现场，
 * 而逐 case 结果表是在组的末尾统一定稿的 —— 被强杀的那条只会变成一条
 * 无法解释的缺口，并不会因此得到一个可信的 FAIL。
 *
 * 强杀模式的 Limitations:
 *   - a hang in a suite's setup/before (runs on the caller thread) is not
 *     covered;
 *   - a test that disables interrupts or never yields cannot be aborted;
 *   - aborting a test that holds a mutex can leave that mutex locked. This is
 *     a best-effort isolation, not a substitute for fixing the test.
 */
#ifndef ITEST_WATCHDOG_H
#define ITEST_WATCHDOG_H

#include <stdbool.h>
#include <stdint.h>

#ifndef ITEST_TEST_TIMEOUT_MS
#define ITEST_TEST_TIMEOUT_MS 30000u
#endif

void itest_watchdog_start(void);
void itest_watchdog_set_suite(const char *suite);
void itest_watchdog_set_timeout(uint32_t timeout_ms);

/* Returns true once if the previous suite had a test aborted for timeout.
 * ztest's own stats do not count an aborted test, so the runner must add it. */
bool itest_watchdog_take_timeout(void);
void itest_watchdog_record_timeout(const char *suite);
bool itest_watchdog_suite_timed_out(const char *suite);

/* ------------------------------------------- 主控 deadline（独立监督面）
 *
 * 为什么必须独立于同步测试线程：`z_ztest_run_test_suite()` 是阻塞调用，
 * 卡住时**永远不会返回**。所以在它返回之后才比较时间戳的“超时”是个
 * 永不可达的分支。这里反过来：跑之前武装一个预算（arm），由一个常驻
 * 监督线程按墙钟时间（k_uptime_get_32）判越界，与测试线程是否让出 CPU
 * 无关。越界时监督线程自己打印 TIMEOUT —— 即使 shell 线程再也回不来，
 * 串口上也有这条结论。
 *
 * 用户已定的策略（任务 26 第 4 条，任务 29 收敛到公共门禁）：
 *   - 普通断言 FAIL 继续跑；
 *   - 卡住的组由 CPU1 报 TIMEOUT/INCOMPLETE 并**停止**本组；
 *   - 不强杀线程、不重启对核、不续跑；
 *   - 既然卡住的用例无法被安全终止，板上的锁/外设状态已经不可信，
 *     所以越界后由 itest_gate 锁存到复位为止：后续**任何**测试请求
 *     （本地组、run all、单组、CPU2-only 转发、直接 peer START）一律拒绝，
 *     只提示复位。锁存位不在本模块：写入 `itest_gate_latch()`，判定
 *     `itest_gate_check()`（见 itest_gate.h）。
 *
 * 预算来自 catalog 的父组行（`ITEST_CATALOG_PARENTS.budget_ms`，即该父组
 * 成员包 execution.timeout_ms 之和），没有预算时退回 ITEST_TEST_TIMEOUT_MS。
 *
 * **安全上界**：父组预算是一个大数（一个 selection_id 可能装几十个套件），
 * 而监督线程用 32 位有符号差值判越界（`(int32_t)(now - start) >= (int32_t)budget`）。
 * 一旦预算超过 INT32_MAX 就会溢出成负数、监督线程永远不会越界；即使未
 * 溢出，一个离谱的预算（大写错字）也等于把锁存机制关掉。所以 arm 之前
 * 一律用 itest_deadline_clamp() 夹到 ITEST_DEADLINE_CEIL_MS。
 */

/* deadline 的安全上界（ms）。远超任何真实父组预算（分钟级），又远小于
 * INT32_MAX，保证有符号差值判定不会溢出。 */
#define ITEST_DEADLINE_CEIL_MS 600000u

/* 把预算夹进 [1, ITEST_DEADLINE_CEIL_MS]：0 与超上界的值都被夹住，
 * 所以“没配预算”不会退化成无超时。 */
static inline uint32_t itest_deadline_clamp(uint32_t budget_ms)
{
	if (budget_ms == 0u) {
		return (uint32_t)ITEST_TEST_TIMEOUT_MS;
	}
	if (budget_ms > ITEST_DEADLINE_CEIL_MS) {
		return ITEST_DEADLINE_CEIL_MS;
	}
	return budget_ms;
}

void itest_watchdog_arm(const char *suite, uint32_t budget_ms);
void itest_watchdog_disarm(void);

/* 本套件是否已越界（读后不清：结论与日志要能被后到的人看到）。 */
bool itest_watchdog_expired(void);

#endif /* ITEST_WATCHDOG_H */
