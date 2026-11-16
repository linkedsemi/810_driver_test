/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归 2/4：默认 crypto 选择面（对应 crypto_test cpu1）。
 *
 * 跑的是固件真代码：core/itest_run.c + core/itest_logic.c +
 * core/itest_casecap.c + core/itest_watchdog.c + 判定层 common/itest_res_agg.c。
 * 全部输入只有一张生成表 fixtures/crypto/itest_catalog.h（2 条父组 /
 * 10 条执行端 / 3 项 selection 关闭名）。这个选择面的形状与 driver 相反：
 *
 *   - 对核一行 case 都没有（合法的 0/0）：不开结果会话、不要求对核 PASS；
 *   - 同一个包的七个成员套件折叠成**一个父组**（selection_id = mbedtls，
 *     自身就是唯一可执行单元），组内 9 条逻辑 case；
 *   - 折叠只由父组的成员清单决定，框架里没有按包名/套件名硬编码；
 *   - 批量（`run all`）按 class 列跳过 manual 成员，所以它只能给出
 *     “8/9、INCOMPLETE”这种诚实的分数；`itest run mbedtls` 才整组跑完；
 *   - slow 包是第二个父组，用来注入“卡住”：预算内 TIMEOUT、本组
 *     INCOMPLETE、随后锁存。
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

/* 本核注册的套件。hash / cipher 是多用例套件：case_id 按 <suite>/<test>
 * 算，测试名必须与生成表逐字一致；其余是单用例套件，运行期把 token
 * 规范化为 "*"，名字不影响 id。 */
static const char *const hash_tests[] = { "startup", "vector" };
static const char *const cipher_tests[] = { "encrypt", "decrypt" };

static const struct host_suite_def crypto_suites[] = {
	{ "hash", 2, hash_tests },
	{ "cipher", 2, cipher_tests },
	{ "ecc", 1, NULL },
	{ "rsa", 1, NULL },
	{ "mbedtls_thread_safety", 1, NULL },
	{ "robustness", 1, NULL },
	{ "mbedtls_long", 1, NULL },
	{ "slow_suite", 1, NULL },
};

/* ------------------------------------------------------------ catalog 视图 */

enum {
	G_MBEDTLS = 0, /* 七个成员折叠成一条父组 */
	G_SLOW = 1,    /* 超时注入 */
};

static const struct itest_group *G(uint16_t i)
{
	return itest_logic_group(i);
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

static uint8_t verdict_of(const char *label)
{
	return itest_logic_latest((uint16_t)gidx(label))->verdict;
}

static const struct itest_logic_latest *latest_of(const char *label)
{
	return itest_logic_latest((uint16_t)gidx(label));
}

/* 一条父组在 list / summary 里的那行（label 后按 %-26s 补空格）。 */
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

/* 展开行：只给 FAIL / INCOMPLETE 的逻辑 case（比父组行多缩进两格）。 */
static const char *logical_row_of(const char *key)
{
	char needle[64];

	snprintf(needle, sizeof(needle), "[itest]     %-24s", key);
	return host_log_find_last(needle);
}

static bool logical_row_has(const char *key, const char *token)
{
	const char *row = logical_row_of(key);

	return row != NULL && strstr(row, token) != NULL;
}

/* 父组行数：3 空格缩进的行数减 5 空格缩进的展开行数（contains 语义下的
 * 差集）。 */
static int rows_in_log(void)
{
	return host_log_count_of("[itest]   ") -
	       host_log_count_of("[itest]     ");
}

/* 本父组的执行端条数（从 catalog 数，不看运行时）。 */
static unsigned endpoints_of(uint16_t g)
{
	unsigned n = 0;

	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		if (C(i)->group == g) {
			n++;
		}
	}
	return n;
}

int main(void)
{
	host_ztest_install(crypto_suites,
			   (unsigned)(sizeof(crypto_suites) /
				      sizeof(crypto_suites[0])));

	/* --- 1. 表形状：一包折叠成一个父组、对核零行 ------------------- */
	printf("[1] 2 parent groups / 10 case rows / no peer row (legal 0/0)\n");
	{
		unsigned peer_rows = 0;
		unsigned keyed = 0;
		unsigned members = 0;

		CHECK(itest_logic_group_count() == 2,
		      "2 parent groups (got %u)",
		      (unsigned)itest_logic_group_count());
		CHECK(itest_logic_parent_count() == 2,
		      "2 parent rows (got %u)",
		      (unsigned)itest_logic_parent_count());
		CHECK(itest_logic_case_count() == 10,
		      "10 case rows (got %u)",
		      (unsigned)itest_logic_case_count());
		CHECK(itest_logic_logical_count() == 10,
		      "10 logical cases (got %u)",
		      (unsigned)itest_logic_logical_count());

		for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
			if (C(i)->cpu != ITEST_CAT_CPU1) {
				peer_rows++;
			}
		}
		CHECK(peer_rows == 0u,
		      "this selection has no peer row at all (got %u)",
		      peer_rows);

		for (uint16_t g = 0; g < itest_logic_group_count(); g++) {
			uint8_t m = 0;

			for (uint16_t i = 0; i < itest_logic_case_count();
			     i++) {
				if (C(i)->group == g) {
					m |= C(i)->cpu;
				}
			}
			CHECK(m == itest_logic_group_mask(g),
			      "group %s: mask 0x%x != union of its case rows "
			      "0x%x", G(g)->label,
			      itest_logic_group_mask(g), m);
			CHECK(m == ITEST_CAT_CPU1,
			      "group %s must be a cpu1-only group (mask 0x%x)",
			      G(g)->label, m);
			if (G(g)->key[0] != '\0') {
				keyed++;
			}
		}
		CHECK(keyed == 0u,
		      "no protocol key without a two-end group (got %u)", keyed);

		/* 父组契约：selector 可反查、预算与计数三处同值。 */
		for (uint16_t i = 0; i < itest_logic_parent_count(); i++) {
			const struct itest_parent *p = itest_logic_parent(i);

			CHECK(p->selector != 0u &&
				      itest_logic_group_by_selector(p->selector) ==
					      (int)p->group,
			      "parent %s: selector 0x%04x must resolve back",
			      p->selection_id, (unsigned)p->selector);
			CHECK(strcmp(p->selection_id, G(p->group)->label) == 0,
			      "parent %s: selection_id must be the label",
			      p->selection_id);
			CHECK(p->budget_ms == G(p->group)->budget_ms &&
				      itest_logic_group_budget(p->group) == p->budget_ms,
			      "parent %s: budget must be one number",
			      p->selection_id);
			CHECK(p->logical_cases ==
				      itest_logic_logical_count_of_group(p->group),
			      "parent %s: %u logical cases declared, table has %u",
			      p->selection_id, (unsigned)p->logical_cases,
			      (unsigned)itest_logic_logical_count_of_group(
				      p->group));
			CHECK(p->endpoints == endpoints_of(p->group),
			      "parent %s: %u endpoints declared, table has %u",
			      p->selection_id, (unsigned)p->endpoints,
			      endpoints_of(p->group));
		}

		for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
			if (C(i)->group == (uint16_t)G_MBEDTLS) {
				members++;
			}
		}
		CHECK(members == 9u,
		      "the folded parent owns 9 case rows (got %u)", members);
	}

	/* case_id 与运行期算法逐条一致：多用例套件的测试名不能写错。 */
	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		uint32_t want = itest_res_case_id(ITEST_APP_ID_STR, "cpu1",
						  C(i)->suite, C(i)->test);

		CHECK(want == C(i)->id, "case %s/%s: table 0x%08x, computed "
		      "0x%08x", C(i)->suite, C(i)->test,
		      (unsigned int)C(i)->id, (unsigned int)want);
	}

	/* 折叠的成员集合来自父组行。 */
	CHECK(itest_logic_members("mbedtls") != NULL &&
		      strcmp(itest_logic_members("mbedtls"),
			     "hash,cipher,ecc,rsa,mbedtls_thread_safety,"
			     "robustness,mbedtls_long") == 0,
	      "the parent group lists all seven members (got %s)",
	      (itest_logic_members("mbedtls") != NULL) ?
		      itest_logic_members("mbedtls") : "(null)");
	CHECK(itest_logic_members("mbedtls_long") == NULL,
	      "a member suite is not a parent selection_id");

	/* --- 2. list / summary 读同一张表 ------------------------------- */
	printf("[2] list and summary are the same table\n");
	host_log_reset();
	itest_run_list();
	CHECK(host_log_has("[itest] tests (itest run <selection_id>):"),
	      "list must open with the catalog header");
	CHECK(rows_in_log() == 2,
	      "one row per parent group (saw %d)", rows_in_log());
	CHECK(host_log_count_of("[itest]   mbedtls ") == 1,
	      "the parent group must be exactly one row (saw %d)",
	      host_log_count_of("[itest]   mbedtls "));
	CHECK(row_is("mbedtls", "9 logical / 9 endpoint(s)"),
	      "the row must carry the logical/endpoint counts, got: %s",
	      (row_of("mbedtls") != NULL) ? row_of("mbedtls") : "(none)");
	CHECK(host_log_count_of("cpu1") == 2,
	      "every row reads cpu1 (saw %d)", host_log_count_of("cpu1"));
	CHECK(host_log_count_of("[protocol key]") == 0,
	      "no protocol key is declared here (saw %d)",
	      host_log_count_of("[protocol key]"));
	CHECK(host_log_count_of("[itest]   hash") == 0 &&
		      host_log_count_of("[itest]   cipher") == 0,
	      "members must not be listed one by one");
	CHECK(host_log_has("not enabled in this selection: otbn"),
	      "a disabled name must be reported once");
	CHECK(!host_log_has("endpoint=") && !host_log_has("cpu1:") &&
		      !host_log_has("required") && !host_log_has("service") &&
		      !host_log_has("boot"),
	      "no per-endpoint dump and no package-internal wording");

	itest_logic_print_summary();
	CHECK(host_log_has("summary: pass=0 fail=0 incomplete=0 not run=2"),
	      "every group starts as NOT RUN (got: %s)",
	      (host_log_find_last("summary:") != NULL) ?
		      host_log_find_last("summary:") : "(none)");
	CHECK(host_log_count_of("NOT RUN") == 2,
	      "2 NOT RUN rows (saw %d)", host_log_count_of("NOT RUN"));
	CHECK_NO_HISTORY("fresh summary");

	/* --- 3. 名字解析只回答 catalog 里的事实 ------------------------- */
	printf("[3] names resolve through the same table\n");
	CHECK(itest_logic_name_state("mbedtls") == ITEST_NAME_LOCAL,
	      "the parent selection_id is owned by this core");
	CHECK(itest_logic_name_state("slow_suite") == ITEST_NAME_LOCAL,
	      "a second parent group resolves by its selection_id");
	CHECK(itest_logic_name_state("slow") == ITEST_NAME_UNKNOWN,
	      "a pack name is not a selection_id");
	CHECK(itest_logic_name_state("mbedtls_long") == ITEST_NAME_UNKNOWN,
	      "a member suite is not a selection_id");
	CHECK(itest_logic_name_state("otbn") == ITEST_NAME_DISABLED,
	      "a name turned off in the selection is DISABLED");
	CHECK(itest_logic_name_state("nope") == ITEST_NAME_UNKNOWN,
	      "an unregistered name is UNKNOWN");
	CHECK(itest_run_local_matches("mbedtls"), "mbedtls is startable here");
	CHECK(itest_run_local_matches("slow_suite"),
	      "slow_suite is startable here");
	CHECK(!itest_run_local_matches("mbedtls_long"),
	      "a member suite must not be startable");
	CHECK(!itest_run_local_matches("otbn"),
	      "a disabled name must not be startable on this core");

	/* --- 4. run all：批量按 class 列跳过 manual，只能给 8/9 -------- */
	printf("[4] run all batches the safe members and honestly says 8/9\n");
	{
		int ran_before = host_ran_count();
		int calls_before = host_rsync_calls();
		int rc;

		host_log_reset();
		rc = itest_run_group("all");
		CHECK(rc == ITEST_RUN_INCOMPLETE,
		      "run all -> %d (expected INCOMPLETE: the manual member is "
		      "not batched)", rc);
		CHECK(host_ran_count() - ran_before == 6,
		      "%d suite(s) ran (expected 6)",
		      host_ran_count() - ran_before);
		CHECK(host_ran_times("hash") == 1 &&
			      host_ran_times("cipher") == 1 &&
			      host_ran_times("ecc") == 1 &&
			      host_ran_times("rsa") == 1 &&
			      host_ran_times("mbedtls_thread_safety") == 1 &&
			      host_ran_times("robustness") == 1,
		      "every folded member must run exactly once");
		CHECK(host_ran_times("mbedtls_long") == 0 &&
			      host_ran_times("slow_suite") == 0,
		      "a manual member must not be batched");
		CHECK(host_expect_count() == 0,
		      "this batch expects %u peer case(s) (expected 0)",
		      host_expect_count());
		CHECK(host_rsync_calls() - calls_before == 1,
		      "no peer session may be opened for a 0-expectation batch "
		      "(%d extra call(s))",
		      host_rsync_calls() - calls_before);
		CHECK(host_log_has("0 case expected"),
		      "the run must say 0 case expected");
		CHECK(host_log_has("summary: pass=0 fail=0 incomplete=1 "
				   "not run=1"),
		      "the batch covers 8 of the 9 logical cases (got: %s)",
		      (host_log_find_last("summary:") != NULL) ?
			      host_log_find_last("summary:") : "(none)");
		CHECK(row_is("mbedtls", "INCOMPLETE") &&
			      row_is("mbedtls", "8/9") &&
			      row_is("mbedtls", "cpu1=missing"),
		      "the parent row carries the score and the endpoint state, "
		      "got: %s",
		      (row_of("mbedtls") != NULL) ? row_of("mbedtls") :
						    "(none)");
		CHECK(logical_row_has("mbedtls_long", "reason=missing result"),
		      "only the unrun logical case is expanded, got: %s",
		      (logical_row_of("mbedtls_long") != NULL) ?
			      logical_row_of("mbedtls_long") : "(none)");
		CHECK(logical_row_of("hash/startup") == NULL,
		      "a PASS logical case must not be expanded");
		CHECK(host_log_count_of("[itest]   mbedtls ") == 1,
		      "one group = one summary row (saw %d)",
		      host_log_count_of("[itest]   mbedtls "));
		CHECK(host_log_count_of("[itest]   hash") == 0 &&
			      host_log_count_of("[itest]   cipher") == 0,
		      "no member row may appear in the summary");
		CHECK(!host_log_has("mbedtls(6)"), "no aggregate row");
		CHECK(row_is("slow_suite", "NOT RUN"),
		      "an untouched parent reads NOT RUN");
		CHECK(!host_log_has("rc=") && !host_log_has("lost=") &&
			      !host_log_has("diag") &&
			      !host_log_has("cpu2 cases:"),
		      "no transport / diagnostic fields in the output");
		CHECK_NO_HISTORY("after one batch");
	}

	/* --- 5. run mbedtls：父组命令整组跑完，显示仍是一行 ------------- */
	printf("[5] `run mbedtls` covers the whole parent group in one row\n");
	{
		int ran_before = host_ran_count();
		int rc;

		host_log_reset();
		rc = itest_run_group("mbedtls");
		CHECK(rc == ITEST_RUN_PASS, "run mbedtls -> %d (expected PASS)",
		      rc);
		CHECK(host_ran_count() - ran_before == 7,
		      "the parent declares 7 suites, %d ran",
		      host_ran_count() - ran_before);
		CHECK(host_ran_times("mbedtls_long") == 1,
		      "a manual member belongs to the parent and must run");

		host_log_reset();
		itest_run_summary();
		CHECK(row_is("mbedtls", "PASS") && row_is("mbedtls", "9/9"),
		      "the whole group reads PASS 9/9, got: %s",
		      (row_of("mbedtls") != NULL) ? row_of("mbedtls") :
						    "(none)");
		CHECK(rows_in_log() == 2, "still 2 rows (saw %d)", rows_in_log());
		CHECK(host_log_count_of("[itest]   mbedtls ") == 1,
		      "the whole group is one row (saw %d)",
		      host_log_count_of("[itest]   mbedtls "));
		CHECK(row_is("slow_suite", "NOT RUN"),
		      "the untouched parent stays NOT RUN");
		CHECK(host_log_has("summary: pass=1 fail=0 incomplete=0 "
				   "not run=1"),
		      "one group, one count (got: %s)",
		      (host_log_find_last("summary:") != NULL) ?
			      host_log_find_last("summary:") : "(none)");
	}

	/* --- 6. 覆盖而不是累计：注入失败再清掉，必须回到 PASS ----------- */
	printf("[6] a cleared injection must not leave the row FAIL\n");
	host_set_test_fail("hash", "vector");
	host_log_reset();
	{
		int rc = itest_run_group("mbedtls");

		CHECK(rc == ITEST_RUN_FAIL, "run mbedtls -> %d (expected FAIL)",
		      rc);
	}
	CHECK(verdict_of("mbedtls") == ITEST_LOGIC_FAIL,
	      "one failing member must fail the whole parent group (got %u)",
	      verdict_of("mbedtls"));
	/* 单个父组跑完不打批量 recap：summary 是另一条命令，显式拉一次。 */
	itest_run_summary();
	CHECK(row_is("mbedtls", "FAIL") && row_is("mbedtls", "8/9") &&
		      row_is("mbedtls", "cpu1=fail"),
	      "the FAIL row carries the score and the endpoint state, got: %s",
	      (row_of("mbedtls") != NULL) ? row_of("mbedtls") : "(none)");
	CHECK(logical_row_has("hash/vector", "suite=hash") &&
		      logical_row_has("hash/vector", "reason=assertion failed"),
	      "the failing logical case is expanded with its suite, got: %s",
	      (logical_row_of("hash/vector") != NULL) ?
		      logical_row_of("hash/vector") : "(none)");
	CHECK(logical_row_of("hash/startup") == NULL,
	      "a PASS logical case must not be expanded");

	host_clear_test_mods();
	host_log_reset();
	{
		int rc = itest_run_group("mbedtls");

		CHECK(rc == ITEST_RUN_PASS,
		      "the same group must be PASS once the injection is gone "
		      "(nothing may accumulate)");
	}
	CHECK(verdict_of("mbedtls") == ITEST_LOGIC_PASS,
	      "mbedtls must flip back to PASS (got %u)", verdict_of("mbedtls"));

	/* 重复运行同一个父组：一行、同一个结论，绝不累加。 */
	host_log_reset();
	CHECK(itest_run_group("mbedtls") == ITEST_RUN_PASS, "a repeated run -> PASS");
	itest_run_summary();
	CHECK(host_log_count_of("[itest]   mbedtls ") == 1,
	      "a repeated run must still be one row (saw %d)",
	      host_log_count_of("[itest]   mbedtls "));
	CHECK(host_log_has("summary: pass=1 fail=0 incomplete=0 not run=1"),
	      "the repeated run must not accumulate (got: %s)",
	      (host_log_find_last("summary:") != NULL) ?
		      host_log_find_last("summary:") : "(none)");

	/* --- 7. 本轮未涉及：保留快照，且不加任何标注 ------------------- */
	printf("[7] untouched groups keep their latest result, unmarked\n");
	host_log_reset();
	CHECK(itest_run_group("mbedtls") == ITEST_RUN_PASS,
	      "run mbedtls -> PASS");
	host_log_reset();
	itest_run_summary();
	CHECK(rows_in_log() == 2, "still 2 rows (saw %d)", rows_in_log());
	CHECK(row_is("mbedtls", "PASS") && row_is("slow_suite", "NOT RUN"),
	      "each row is its parent group's own latest verdict");
	CHECK(latest_of("slow_suite")->run == 0u,
	      "an untouched parent has no snapshot at all");
	{
		const char *row = row_of("mbedtls");

		CHECK(row != NULL && strstr(row, "PASS") != NULL,
		      "an untouched group keeps its last verdict, got: %s",
		      (row != NULL) ? row : "(none)");
	}
	CHECK_NO_HISTORY("untouched groups");

	/* --- 8. 卡住的 runner：预算内超时、本组缺片 --------------------- */
	printf("[8] a stuck local runner times out within its budget\n");
	host_set_delay("slow_suite", 1200);
	host_log_reset();
	{
		uint32_t t0 = host_now_ms();
		uint32_t elapsed;
		int32_t t_hit;
		int rc = itest_run_group("slow_suite");

		elapsed = host_now_ms() - t0;
		t_hit = host_log_find_ms("TIMEOUT suite 'slow_suite'");
		CHECK(rc == ITEST_RUN_INCOMPLETE,
		      "run slow_suite -> %d (expected INCOMPLETE)", rc);
		CHECK(t_hit >= 0, "no TIMEOUT line at all");
		if (t_hit >= 0) {
			int32_t latency = (int32_t)((uint32_t)t_hit - t0);

			/* slow 包的预算写在 group 行的 budget_ms（200 ms）。 */
			CHECK(latency >= 0 && latency < 800,
			      "TIMEOUT appeared %d ms after arming (budget 200 ms)",
			      (int)latency);
		}
		CHECK(elapsed > 1000u,
		      "the runner itself was stuck for %u ms",
		      (unsigned)elapsed);
		CHECK(host_log_has("cannot be terminated safely"),
		      "the timeout must say the stuck case cannot be killed");
		CHECK(host_log_has("RESET REQUIRED"),
		      "the timeout must latch a reset");
	}
	host_log_reset();
	itest_run_summary();
	CHECK(verdict_of("slow_suite") == ITEST_LOGIC_INCOMPLETE,
	      "a started-but-silent group must be INCOMPLETE (got %u)",
	      verdict_of("slow_suite"));
	CHECK(row_is("slow_suite", "INCOMPLETE") &&
		      row_is("slow_suite", "0/1") &&
		      row_is("slow_suite", "cpu1=missing"),
	      "the parent row must show the score and the endpoint state, "
	      "got: %s",
	      (row_of("slow_suite") != NULL) ? row_of("slow_suite") :
					      "(none)");
	CHECK(logical_row_has("slow_suite", "reason=missing result"),
	      "the logical case must say the result is missing, got: %s",
	      (logical_row_of("slow_suite") != NULL) ?
		      logical_row_of("slow_suite") : "(none)");

	/* --- 9. latch：后续组一律拒绝，只读命令照常 -------------------- */
	printf("[9] after a timeout the next groups are refused\n");
	host_log_reset();
	{
		int ran_before = host_ran_count();
		int calls_before = host_rsync_calls();
		int rc = itest_run_group("mbedtls");

		CHECK(rc == -EBUSY, "next group -> %d (expected -EBUSY)", rc);
		CHECK(host_log_has("REFUSING"), "the refusal must be printed");
		CHECK(host_log_has("RESET the board"),
		      "the refusal must ask for a board reset, no new command");
		CHECK(host_ran_count() == ran_before,
		      "the refused group must not run any suite");
		CHECK(host_rsync_calls() == calls_before,
		      "the refused group must not touch the peer session");
	}
	host_log_reset();
	{
		int calls_before = host_rsync_calls();
		int rc = itest_run_group("all");

		CHECK(rc == -EBUSY, "run all -> %d (expected -EBUSY)", rc);
		CHECK(host_log_has("REFUSING group 'all'"),
		      "the same gate must refuse the batch entry");
		CHECK(host_rsync_calls() == calls_before,
		      "a refused batch must not touch the peer session");
	}
	host_log_reset();
	itest_run_list();
	CHECK(!host_log_has("REFUSING"),
	      "list/summary must not be routed through the run gate");
	CHECK(host_log_count_of("[itest]   mbedtls ") == 1,
	      "list must keep folding the pack while latched (saw %d)",
	      host_log_count_of("[itest]   mbedtls "));
	host_log_reset();
	itest_run_summary();
	CHECK(!host_log_has("REFUSING"),
	      "summary must not be routed through the run gate either");
	CHECK(host_log_count_of("[itest]   mbedtls ") == 1,
	      "summary must keep folding the pack while latched (saw %d)",
	      host_log_count_of("[itest]   mbedtls "));
	CHECK_NO_HISTORY("latched summary");

	if (fails != 0) {
		printf("\n--- log of the last scenario ---\n");
		host_log_dump();
	}
	printf("%s: %d failure(s)\n", fails == 0 ? "PASS" : "FAIL", fails);
	return fails == 0 ? 0 : 1;
}
