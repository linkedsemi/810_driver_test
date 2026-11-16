/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归 3/5：**匿名**多套件父组（对应 fixtures/anon）。
 *
 * 这一份不引用任何真实外设 / 协议 / 包名：父组 anvil / beacon，成员套件
 * s_one..s_four，用例 w1/w2。它要证明的是“框架里没有任何按名字的特判”：
 *
 *   A. 分类、归属、可选性全部来自 catalog 的三列（group / klass / flags），
 *      与名字字符串无关 —— 这里换成完全陌生的名字，结论逐条一致；
 *   B. 一个父组把 peer + manual 三个套件折成 7 条逻辑 case：点名它就必须
 *      跑完全部三个套件；批量只启动其中 peer 的那一个，于是这个父组本轮
 *      **只能**是 INCOMPLETE（部分覆盖不是通过）；
 *   C. 分数按逻辑 case 计（7 / 2），与套件个数（3 / 1）无关；
 *   D. 选择面只认 selection_id：套件名 `s_one` 不是可执行单元，`anvil]`
 *      不匹配，被关闭的 `ghost` 只是 NOT ENABLED —— 三者都零执行零发送。
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "group_rt.h"
#include "itest_logic.h"
#include "itest_res_proto.h"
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

#define CHECK_NO_HISTORY(where)                                                \
	CHECK(!host_log_has("earlier run") &&                                  \
		      !host_log_has("not-in-this-run") &&                      \
		      !host_log_has("never run") && !host_log_has("run #"),    \
	      "%s: history wording came back", where)

static const char *const s_one_tests[] = { "w1", "w2", "w3" };
static const char *const s_two_tests[] = { "w1", "w2" };
static const char *const s_three_tests[] = { "w1", "w2" };
static const char *const s_four_tests[] = { "w1", "w2" };

static const struct host_suite_def anon_suites[] = {
	{ "s_one", 3, s_one_tests },
	{ "s_two", 2, s_two_tests },
	{ "s_three", 2, s_three_tests },
	{ "s_four", 2, s_four_tests },
};

/* ------------------------------------------------------------ catalog 视图 */

static const struct itest_group *G(uint16_t i)
{
	return itest_logic_group(i);
}

static const struct itest_parent *P(uint16_t i)
{
	return itest_logic_parent(i);
}

static const struct itest_case *C(uint16_t i)
{
	return itest_logic_case(i);
}

static int gidx(const char *label)
{
	for (uint16_t i = 0; i < itest_logic_group_count(); i++) {
		if (strcmp(G(i)->label, label) == 0) {
			return (int)i;
		}
	}
	printf("fixture: no group '%s'\n", label);
	fails++;
	return 0;
}

static const struct itest_logic_latest *latest_of(const char *label)
{
	return itest_logic_latest((uint16_t)gidx(label));
}

static uint8_t verdict_of(const char *label)
{
	return latest_of(label)->verdict;
}

static const char *row_of(const char *label)
{
	char needle[64];

	snprintf(needle, sizeof(needle), "[itest]   %-26s", label);
	return host_log_find_last(needle);
}

static bool row_is(const char *label, const char *token)
{
	const char *row = row_of(label);

	return row != NULL && strstr(row, token) != NULL;
}

static const char *logical_row_of(const char *key)
{
	char needle[64];

	snprintf(needle, sizeof(needle), "[itest]     %-24s", key);
	return host_log_find_last(needle);
}

static bool logical_row_is(const char *key, const char *token)
{
	const char *row = logical_row_of(key);

	return row != NULL && strstr(row, token) != NULL;
}

static const char *suite_row_of(const char *suite)
{
	char needle[64];

	snprintf(needle, sizeof(needle), "[itest] %-28s", suite);
	return host_log_find_last(needle);
}

static bool suite_row_is(const char *suite, const char *token)
{
	const char *row = suite_row_of(suite);

	return row != NULL && strstr(row, token) != NULL;
}

/* 本父组 7 条逻辑 case 在最近快照里的分布。 */
static void tally_logical(const char *label, unsigned *rows, unsigned *pass,
			  unsigned *fail, unsigned *other)
{
	int g = gidx(label);

	*rows = 0;
	*pass = 0;
	*fail = 0;
	*other = 0;
	for (uint16_t l = 0; l < itest_logic_logical_count(); l++) {
		const struct itest_logic_logical_state *ls;

		if (itest_logic_logical(l)->group != (uint16_t)g) {
			continue;
		}
		(*rows)++;
		ls = itest_logic_logical_latest(l);
		if (ls != NULL && ls->verdict == ITEST_LOGIC_PASS) {
			(*pass)++;
		} else if (ls != NULL && ls->verdict == ITEST_LOGIC_FAIL) {
			(*fail)++;
		} else {
			(*other)++;
		}
	}
}

static void feed_clean(void)
{
	host_clear_test_mods();
	host_set_feed_mode(HOST_FEED_PASS);
	host_set_feed_fail_case(0u);
	host_set_feed_crc_corrupt(false);
	host_set_finish_rc(0);
	host_set_rsync_hello_rc(0);
	host_set_rsync_start_rc(0);
	host_set_hello_identity(true);
}

int main(void)
{
	host_ztest_install(anon_suites,
			   (unsigned)(sizeof(anon_suites) / sizeof(anon_suites[0])));
	feed_clean();

	/* --- 1. 匿名形状：一父组三套件 --------------------------------- */
	printf("[1] anonymous catalog: anvil folds 3 suites, beacon 1\n");
	{
		unsigned rows = 0, pass = 0, fail = 0, other = 0;
		int p = itest_logic_parent_of_group((uint16_t)gidx("anvil"));
		const struct itest_parent *pc;

		CHECK(itest_logic_group_count() == 2,
		      "2 parent groups (got %u)",
		      (unsigned)itest_logic_group_count());
		CHECK(itest_logic_parent_count() == 2,
		      "2 parent contracts (got %u)",
		      (unsigned)itest_logic_parent_count());
		CHECK(itest_logic_logical_count() == 9,
		      "9 logical rows (got %u)",
		      (unsigned)itest_logic_logical_count());
		CHECK(itest_logic_case_count() == 9,
		      "9 endpoint rows (got %u)",
		      (unsigned)itest_logic_case_count());

		CHECK(p == 0, "anvil must be the first parent (got %d)", p);
		pc = P((uint16_t)p);
		CHECK(pc->selector == 0x52b0u,
		      "anvil selector 0x%04x (want 0x52b0)",
		      (unsigned)pc->selector);
		CHECK(pc->logical_cases == 7u && pc->endpoints == 7u,
		      "anvil: 7 logical / 7 endpoints declared (%u / %u)",
		      (unsigned)pc->logical_cases, (unsigned)pc->endpoints);
		CHECK(itest_logic_logical_count_of_group(pc->group) == 7u,
		      "the table has 7 logical rows for anvil (got %u)",
		      (unsigned)itest_logic_logical_count_of_group(pc->group));
		/* 预算也是表里的数字（60 s），不是任何常量/名字推断。 */
		CHECK(pc->budget_ms == 60000u &&
			      itest_logic_group_budget(pc->group) == 60000u,
		      "the group budget comes from the table (got %u)",
		      (unsigned)pc->budget_ms);
		/* 父组名与成员套件名毫无关系：名字不参与归属。 */
		CHECK(strcmp(G(pc->group)->label, "s_one") != 0 &&
			      strcmp(G(pc->group)->label, "s_two") != 0 &&
			      strcmp(G(pc->group)->label, "s_three") != 0,
		      "a parent label is never one of its member suites");
		CHECK(strcmp(G(pc->group)->command, "anvil") == 0,
		      "the command column is the selection_id (got '%s')",
		      G(pc->group)->command);
		CHECK(itest_logic_group_mask(pc->group) == ITEST_CAT_CPU1,
		      "a cpu1-only group (mask 0x%x)",
		      (unsigned)itest_logic_group_mask(pc->group));

		tally_logical("anvil", &rows, &pass, &fail, &other);
		CHECK(rows == 7, "anvil owns exactly 7 logical rows (got %u)",
		      rows);
		CHECK(latest_of("anvil")->run == 0u,
		      "no snapshot before the first run");

		/* 每个执行端都要能靠 (group, key) 归到唯一一条逻辑 case。 */
		for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
			unsigned hits = 0;
			const char *core =
				(C(i)->cpu == ITEST_CAT_CPU2) ? "cpu2" : "cpu1";
			uint32_t want = itest_res_case_id(ITEST_APP_ID_STR, core,
							  C(i)->suite,
							  C(i)->test);

			CHECK(want == C(i)->id,
			      "case %s/%s: table 0x%08x, computed 0x%08x",
			      C(i)->suite, C(i)->test,
			      (unsigned int)C(i)->id, (unsigned int)want);
			for (uint16_t l = 0; l < itest_logic_logical_count();
			     l++) {
				if (itest_logic_logical(l)->group == C(i)->group &&
				    strcmp(itest_logic_logical(l)->key,
					   C(i)->key) == 0) {
					hits++;
				}
			}
			CHECK(hits == 1u,
			      "endpoint %s/%s must map to exactly one logical "
			      "case (got %u)", C(i)->suite, C(i)->test, hits);
		}
	}

	/* --- 2. 分类只来自 klass 列 ------------------------------------- */
	printf("[2] class / ownership come from the table, not from names\n");
	CHECK(itest_logic_name_state("anvil") == ITEST_NAME_LOCAL,
	      "anvil is owned by this core");
	CHECK(itest_logic_name_state("beacon") == ITEST_NAME_LOCAL,
	      "beacon is owned by this core");
	CHECK(itest_logic_name_state("s_one") == ITEST_NAME_UNKNOWN,
	      "a member suite is not a selection_id");
	CHECK(itest_logic_name_state("ghost") == ITEST_NAME_DISABLED,
	      "a name closed by the selection reads DISABLED");
	CHECK(itest_run_local_matches("anvil"),
	      "the parent selection_id runs here");
	CHECK(!itest_run_local_matches("s_one"),
	      "a suite name is not an executable unit");
	CHECK(!itest_run_local_matches("anvil]"),
	      "a trailing ']' must not match");
	/* 同一个套件在 catalog 里是 peer：批量会启动它。 */
	CHECK(itest_logic_case_of_suite("s_one") != NULL &&
		      strcmp(itest_logic_case_of_suite("s_one")->klass,
			     "peer") == 0,
	      "s_one's class comes from its case row");
	CHECK(itest_logic_case_of_suite("s_two") != NULL &&
		      strcmp(itest_logic_case_of_suite("s_two")->klass,
			     "manual") == 0,
	      "s_two's class comes from its case row");

	/* --- 3. 批量：只启动 peer/safe 成员，父组只能是 INCOMPLETE ------ */
	printf("[3] run all: peer+safe members run, the manual ones only "
	       "point at the parent\n");
	host_log_reset();
	{
		int starts = host_peer_starts();
		int rc = itest_run_group("all");

		/* anvil 本轮只跑了 s_one（7 条里的 3 条），所以整批不是 PASS：
		 * “部分覆盖”不能被读成通过。 */
		CHECK(rc == ITEST_RUN_INCOMPLETE,
		      "run all -> %d (expected INCOMPLETE)", rc);
		CHECK(host_peer_starts() == starts &&
			      host_start_selector() == 0u,
		      "a local-only batch must not send START_GROUP");
	}
	CHECK(host_ran_times("s_one") == 1 && host_ran_times("s_four") == 1,
	      "the peer and safe suites run once each");
	CHECK(host_ran_times("s_two") == 0 && host_ran_times("s_three") == 0,
	      "manual suites must not start in a batch");
	CHECK(host_log_count_of("manual: 'itest run anvil'") == 2,
	      "each manual suite must point at its parent (saw %d)",
	      host_log_count_of("manual: 'itest run anvil'"));
	CHECK(verdict_of("anvil") == ITEST_LOGIC_INCOMPLETE,
	      "a partially covered parent is INCOMPLETE (got %u)",
	      verdict_of("anvil"));
	CHECK(verdict_of("beacon") == ITEST_LOGIC_PASS,
	      "the fully covered parent is PASS (got %u)",
	      verdict_of("beacon"));
	itest_run_summary();
	CHECK(row_is("anvil", "INCOMPLETE") && row_is("anvil", "3/7"),
	      "anvil must read INCOMPLETE 3/7, got: %s",
	      (row_of("anvil") != NULL) ? row_of("anvil") : "(none)");
	CHECK(row_is("beacon", "PASS") && row_is("beacon", "2/2"),
	      "beacon must read PASS 2/2, got: %s",
	      (row_of("beacon") != NULL) ? row_of("beacon") : "(none)");
	CHECK(
		logical_row_is("s_two/w1", "INCOMPLETE") &&
			logical_row_is("s_two/w1", "reason=missing result"),
		"the cases the batch never started must say missing result, "
		"got: %s",
		(logical_row_of("s_two/w1") != NULL) ?
			logical_row_of("s_two/w1") : "(none)");
	CHECK_NO_HISTORY("after the batch");

	/* --- 4. 点名父组：三套件跑全，7/7 ------------------------------- */
	printf("[4] run anvil: all three suites, 3/3 + 2/2 + 2/2 = 7/7\n");
	host_log_reset();
	{
		int calls = host_rsync_calls();
		int rc = itest_run_group("anvil");

		CHECK(rc == ITEST_RUN_PASS, "run anvil -> %d (expected PASS)",
		      rc);
		CHECK(host_peer_starts() == 0,
		      "no peer row in this fixture: no START_GROUP");
		CHECK(host_rsync_calls() - calls <= 1,
		      "no peer session for a local-only group");
	}
	CHECK(host_ran_times("s_one") >= 1 && host_ran_times("s_two") == 1 &&
		      host_ran_times("s_three") == 1,
	      "all three member suites must run exactly once");
	CHECK(suite_row_is("s_one", "PASS (3/3)"),
	      "s_one must report 3/3, got: %s",
	      (suite_row_of("s_one") != NULL) ? suite_row_of("s_one") :
						"(none)");
	CHECK(suite_row_is("s_two", "PASS (2/2)") &&
		      suite_row_is("s_three", "PASS (2/2)"),
	      "both manual suites must report their real case counts");
	CHECK(host_log_has("===== 'anvil' done -> PASS ====="),
	      "a single parent run closes with its own line");
	{
		unsigned rows = 0, pass = 0, fail = 0, other = 0;

		tally_logical("anvil", &rows, &pass, &fail, &other);
		CHECK(rows == 7 && pass == 7 && fail == 0 && other == 0,
		      "the snapshot must cover all 7 logical cases with PASS "
		      "(rows %u / pass %u / fail %u / other %u)", rows, pass,
		      fail, other);
	}
	CHECK(latest_of("anvil")->total == 7u,
	      "the denominator is 7 logical cases, not 3 suites (got %u)",
	      (unsigned)latest_of("anvil")->total);
	itest_run_summary();
	CHECK(row_is("anvil", "PASS") && row_is("anvil", "7/7"),
	      "anvil must read PASS 7/7, got: %s",
	      (row_of("anvil") != NULL) ? row_of("anvil") : "(none)");
	CHECK(host_log_has("summary: pass=2 fail=0 incomplete=0 not run=0"),
	      "both parents are PASS (got: %s)",
	      (host_log_find_last("summary:") != NULL) ?
		      host_log_find_last("summary:") : "(none)");
	CHECK_NO_HISTORY("after a full group");

	/* --- 5. 一条失败：6/7，只展开那一条 ---------------------------- */
	printf("[5] one failure -> 6/7, only that logical case expanded\n");
	host_set_test_fail("s_three", "w2");
	host_log_reset();
	{
		int rc = itest_run_group("anvil");

		CHECK(rc == ITEST_RUN_FAIL, "run anvil -> %d (expected FAIL)",
		      rc);
	}
	itest_run_summary();
	CHECK(row_is("anvil", "FAIL") && row_is("anvil", "6/7"),
	      "the FAIL row must show 6/7, got: %s",
	      (row_of("anvil") != NULL) ? row_of("anvil") : "(none)");
	CHECK(row_is("anvil", "cpu1=fail"),
	      "the endpoint status must be shown, got: %s",
	      (row_of("anvil") != NULL) ? row_of("anvil") : "(none)");
	CHECK(logical_row_is("s_three/w2", "FAIL") &&
		      logical_row_is("s_three/w2", "reason=assertion failed") &&
		      logical_row_is("s_three/w2", "suite=s_three"),
	      "the failing logical case must be expanded, got: %s",
	      (logical_row_of("s_three/w2") != NULL) ?
		      logical_row_of("s_three/w2") : "(none)");
	CHECK(logical_row_of("s_three/w1") == NULL &&
		      logical_row_of("s_one/w1") == NULL,
	      "the neighbouring logical cases must stay unexpanded");
	CHECK(host_log_count_of("[itest]     ") == 1,
	      "exactly one expanded logical row (saw %d)",
	      host_log_count_of("[itest]     "));
	feed_clean();

	/* --- 6. 选择面：套件名 / 尾随方括号 / 关闭名 零执行零发送 -------- */
	printf("[6] suite name, trailing ']', closed name: nothing runs\n");
	{
		static const char *const bad[] = {
			"s_one", "anvil]", "anvi", "ghost", "beacon/s_four",
		};

		for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
			int calls = host_rsync_calls();
			int starts = host_peer_starts();
			int ran = host_ran_count();
			int rc;

			host_log_reset();
			rc = itest_run_group(bad[i]);
			CHECK(rc == -ENOENT, "run %s -> %d (expected -ENOENT)",
			      bad[i], rc);
			CHECK(host_log_has("NOT AVAILABLE"),
			      "%s must be answered with NOT AVAILABLE",
			      bad[i]);
			CHECK(host_rsync_calls() == calls &&
				      host_peer_starts() == starts,
			      "%s must not touch the peer session", bad[i]);
			CHECK(host_ran_count() == ran,
			      "%s must not run any suite", bad[i]);
		}
	}

	/* --- 7. 快照不跨批累积 ---------------------------------------- */
	printf("[7] snapshots are replaced, never stitched\n");
	{
		uint32_t run_before = latest_of("anvil")->run;

		itest_run_group("beacon");
		CHECK(latest_of("anvil")->run == run_before &&
			      latest_of("anvil")->pass == 6u &&
			      latest_of("anvil")->total == 7u,
		      "an unrelated run must keep anvil's snapshot (%u/%u, "
		      "run %u -> %u)", (unsigned)latest_of("anvil")->pass,
		      (unsigned)latest_of("anvil")->total,
		      (unsigned)run_before,
		      (unsigned)latest_of("anvil")->run);

		CHECK(itest_run_group("anvil") == ITEST_RUN_PASS,
		      "re-run anvil -> PASS");
		CHECK(latest_of("anvil")->run != run_before,
		      "a new run must produce a new snapshot");
		CHECK(latest_of("anvil")->pass == 7u &&
			      latest_of("anvil")->total == 7u,
		      "the re-run must overwrite, not accumulate (got %u/%u)",
		      (unsigned)latest_of("anvil")->pass,
		      (unsigned)latest_of("anvil")->total);
	}
	CHECK_NO_HISTORY("after the overwrite");

	if (fails != 0) {
		printf("\n--- log of the last scenario ---\n");
		host_log_dump();
	}
	printf("%s: %d failure(s)\n", fails == 0 ? "PASS" : "FAIL", fails);
	return fails == 0 ? 0 : 1;
}
