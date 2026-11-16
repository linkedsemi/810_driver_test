/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归：次核（cpu2）运行时的日志分工。
 *
 * 这一份把 core/itest_run.c 按 cpu2 的真实编译条件再编一次
 * （-DITEST_PEER_SECONDARY=1，且**不**定义 ITEST_HAS_PEER_CTRL，与
 * driver_test/cpu2 的 CMakeLists 一致），跑同一份 driver catalog。
 *
 * 钉住的是任务 71 的唯一一条分工：
 *   - 本核（cpu2）的套件行、结果行只出现在本核输出上，带 [itest-cpu2] 标记；
 *   - 不再有任何 "RLOG 中继"行（旧实现会在主核上打 "[rlog] ..."）；
 *   - 不再有 inventory（INV）这类“日志清单”帧，结果协议只带结构化记录；
 *   - 整个过程不开对核会话（HELLO/START/... 计数为 0）：日志没有第二条路径。
 *
 * 失败细节同样只在本核输出：本文件用一条注入的断言失败验证这一点，
 * 判据是“失败行在本地出现”且“没有任何主核标记的行”。
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "group_rt.h"
#include "itest_logic.h"
#include "itest_run.h"

static int fails;

#define CHECK(cond, ...)                                                       \
	do {                                                                   \
		if (!(cond)) {                                                 \
			printf("  FAIL %s:%d: ", __func__, __LINE__);          \
			printf(__VA_ARGS__);                                   \
			printf("\n");                                          \
			fails++;                                               \
		}                                                              \
	} while (0)

/* 与 catalog 对齐的本核注册表。cpu2 真正**可直启**的父组在 catalog 里
 * 只有 adc_temper（cpu 列 = cpu2、没有 dispatch 位）；t01 是 controller
 * 按总线 test-id 派发的被动套件，装进来只为证明“整组都是被动端点时本核
 * 一个都不启动”。名字与用例名必须与 catalog 逐字一致 —— 选择器现在只读
 * 那张表，不再有成员字符串可以“差不多对上”。 */
static const char *const adc_tests[] = {
	"test_adc_read_returns_ok", "test_temperature_in_range",
};

static const struct host_suite_def secondary_suites[] = {
	{ "adc_temper", 2, adc_tests },
	{ "t01", 1, NULL },
};

int main(void)
{
	int rc;

	host_ztest_install(secondary_suites, 2);

	/* --- 1. 本核输出：套件行与结果行都带 [itest-cpu2] ---------------- */
	printf("[1] cpu2 output stays on this core's UART\n");
	host_log_reset();
	rc = itest_run_group("adc_temper");
	CHECK(rc == ITEST_RUN_PASS, "run adc_temper -> %d (expected PASS)", rc);
	CHECK(host_log_has("[itest-cpu2] [cpu2] adc_temper"),
	      "the suite line must be tagged with this core and name the "
	      "suite locally");
	{
		const char *row = host_log_find_last("[itest-cpu2] adc_temper ");

		CHECK(row != NULL && strstr(row, "PASS") != NULL,
		      "the result line must be local too, got: %s",
		      (row != NULL) ? row : "(none)");
	}
	CHECK(host_log_has("[itest-cpu2] ====="),
	      "the group closing line is printed locally");

	/* --- 2. 没有中继、没有日志清单 -------------------------------------- */
	printf("[2] no relay line, no inventory frame\n");
	CHECK(!host_log_has("[rlog]"),
	      "the RLOG relay is gone: nothing may be re-printed for the "
	      "other core");
	CHECK(!host_log_has("INV "),
	      "no inventory (log-list) rows are produced any more");
	CHECK(!host_log_has("[itest] "),
	      "the primary tag must never appear on the secondary core's "
	      "output");

	/* --- 3. 日志没有第二条路径：对核会话一次都没开 -------------------- */
	printf("[3] logging never opens the peer session\n");
	/* 会话计数里允许的只有一次 run_id 分配（次核上那支函数返回 0，它是
	 * 本核的时钟值，不是帧）；任何真实帧都会让它多计：HELLO / START /
	 * FINISH 一次都不能有。 */
	CHECK(host_peer_starts() == 0,
	      "no START may be sent from the core that is being driven (%d)",
	      host_peer_starts());
	CHECK(host_expect_count() == 0u,
	      "FINISH never ran here, so no result stream was shipped (%u)",
	      host_expect_count());
	CHECK(host_rsync_calls() <= 1,
	      "only the run-id allocation may touch the session (%d calls)",
	      host_rsync_calls());

	/* --- 4. 失败细节也在本地 ------------------------------------------- */
	printf("[4] failure details stay local as well\n");
	host_clear_test_mods();
	host_set_test_fail("adc_temper", "test_adc_read_returns_ok");
	host_log_reset();
	rc = itest_run_group("adc_temper");
	CHECK(rc == ITEST_RUN_FAIL, "run adc_temper -> %d (expected FAIL)", rc);
	{
		const char *row = host_log_find_last("[itest-cpu2] adc_temper ");

		CHECK(row != NULL && strstr(row, "FAIL") != NULL,
		      "the FAIL line is printed by the core that failed, got: "
		      "%s", (row != NULL) ? row : "(none)");
	}
	CHECK(!host_log_has("[itest] ") && !host_log_has("[rlog]"),
	      "a failure must not leak through any cross-core log path");
	host_clear_test_mods();

	/* --- 5. 整组都是被动端点：本核一个都不启动 ------------------------ */
	/* `i3c` 这个父组在 cpu2 的 case 行全部带 dispatch 位：它们由 cpu1 的
	 * controller 按总线 test-id 逐条触发。直启只会空等到 deadline，因此
	 * 拒绝并且一帧不发 —— 不能借“没编这个包”把正常形状读成缺包。 */
	printf("[5] a dispatch-only parent group starts nothing here\n");
	host_log_reset();
	rc = itest_run_group("i3c");
	CHECK(rc == -ENOENT, "run i3c on cpu2 -> %d (expected -ENOENT)", rc);
	CHECK(host_ran_times("t01") == 0,
	      "a dispatched endpoint must never be started directly (ran %d)",
	      host_ran_times("t01"));
	CHECK(!host_log_has("[itest-cpu2] [cpu2] t01"),
	      "no suite line may be printed for a dispatched endpoint");
	CHECK(host_log_has("dispatched by the peer's controller"),
	      "the refusal must say why, got: %s",
	      (host_log_find_last("every endpoint") != NULL) ?
		      host_log_find_last("every endpoint") : "(none)");
	CHECK(host_peer_starts() == 0 && host_expect_count() == 0u,
	      "refusing is local: no session (%d) and no result stream (%u)",
	      host_peer_starts(), host_expect_count());

	if (fails != 0) {
		printf("\n--- log of the last scenario ---\n");
		host_log_dump();
	}
	printf("%s: %d failure(s)\n", fails == 0 ? "PASS" : "FAIL", fails);
	return fails == 0 ? 0 : 1;
}
