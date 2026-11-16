/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归 1/4：带 I3C controller 的镜像（对应 driver_test cpu1）。
 *
 * 跑的是固件真代码：core/itest_run.c + core/itest_logic.c +
 * core/itest_casecap.c + core/itest_watchdog.c + 判定层 common/itest_res_agg.c。
 * 全部输入只有一张生成表 fixtures/driver/itest_catalog.h（8 父组 / 48 逻辑
 * case / 83 执行端 / 9 项 selection 关闭名），与生成器产出同形。
 *
 * 运行时只有三级：
 *
 *   1. 父组      catalog 的 group 行（label == selection_id，唯一可执行单元）
 *   2. 逻辑 case 组内的测试语义单元（I3C = 一条 protocol_key）
 *   3. 执行端   逻辑 case 在某一核某一套件上的一次执行（cpu 列 = 端点位）
 *
 * 这份回归钉住任务 89 之后的契约：
 *   A. 表形状自洽：父组契约（selector / budget / 计数）、逻辑 case、执行端
 *      三张表逐列对得上；selector 稳定且能反查回父组；
 *   B. 选择面只剩三种：`all` / `all-local` / 精确 selection_id。包名、
 *      套件名、单 case 名、尾随字符一律 NOT AVAILABLE 且**零发送**；
 *   C. list / summary 每个父组一行；summary 的分数是
 *      PASS 逻辑 case 数 / 逻辑 case 总数，只展开 FAIL / INCOMPLETE 的逻辑
 *      case 与必需端点状态；
 *   D. 期待集直接从 catalog 遍历得出（不再有 512 字节成员字符串选择），
 *      `run all` = 40 条（34 dispatch + 6 单端），`run i3c` = 34 条 target；
 *   E. 任一端 FAIL / 缺片 / SKIP / 运输不完整都不是 PASS，且只降级受影响的
 *      那些逻辑 case；两端各坏一条时分数是 32/34、两条都展开、每个端点
 *      状态都点名；快照整组同 run 冻结，不跨批拼接。
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "group_rt.h"
#include "itest_gate.h"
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

/* 历史措辞与诊断字段一次都不得出现：整个框架已经不再有第二种输出。 */
#define CHECK_NO_HISTORY(where)                                                \
	CHECK(!host_log_has("earlier run") &&                                  \
		      !host_log_has("not-in-this-run") &&                      \
		      !host_log_has("never run") && !host_log_has("run #"),    \
	      "%s: history wording came back", where)

#define CHECK_NO_DIAG(where)                                                   \
	CHECK(!host_log_has("diag") && !host_log_has("rc=") &&                 \
		      !host_log_has("lost=") &&                                \
		      !host_log_has("cpu2 cases:") &&                          \
		      !host_log_has("transport"),                              \
	      "%s: transport / diagnostic fields leaked into the output",      \
	      where)

/* 本核真实注册的套件：i3c 是 34 条协议 test-id 的多用例套件，用例名必须与
 * catalog 的 cpu1 case 行逐字一致，否则运行期算出的 case_id 会对不上。 */
static const char *const i3c_tests[] = {
	"t01", "t02", "t03", "t04", "t05", "t06", "t07", "t08", "t09", "t10",
	"t11", "t12", "t13", "t14", "t15", "t16", "t17", "t18", "t19", "t20",
	"t21", "t22", "t23", "t24", "t25", "t26", "t27", "t28", "t29", "t30",
	"t31", "t32", "t33", "t34",
};

static const struct host_suite_def driver_suites[] = {
	{ "i3c", 34, i3c_tests },
	{ "trng1", 1, NULL },
	{ "trng0", 1, NULL },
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

static uint8_t verdict_of(const char *label)
{
	return itest_logic_latest((uint16_t)gidx(label))->verdict;
}

static const struct itest_logic_latest *latest_of(const char *label)
{
	return itest_logic_latest((uint16_t)gidx(label));
}

/* 某父组的 selector（从 catalog 读，不写死数字）。 */
static uint16_t sel_of(const char *label)
{
	int p = itest_logic_parent_of_group((uint16_t)gidx(label));

	return (p >= 0) ? P((uint16_t)p)->selector : 0u;
}

/* 某个执行端的 case_id；它也用来注入对核的单端失败。 */
static uint32_t id_of_case(const char *suite, uint8_t cpu)
{
	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		if (C(i)->cpu == cpu && strcmp(C(i)->suite, suite) == 0) {
			return C(i)->id;
		}
	}
	printf("fixture: no %s case row for suite '%s'\n",
	       (cpu == ITEST_CAT_CPU1) ? "cpu1" : "cpu2", suite);
	fails++;
	return 0;
}

/* 父组在 list / summary 里的那一行（label 后按 %-26s 补空格）。 */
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

/* 一条逻辑 case 在 summary 里的展开行（key 后按 %-24s 补空格）。
 * 只有 FAIL / INCOMPLETE 的组才会有这种行。 */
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

/* 把对核结果流的注入恢复成“全 PASS、全送达”。 */
static void feed_clean(void)
{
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
	host_ztest_install(driver_suites, 3);
	feed_clean();

	/* --- 1. 三张表逐列自洽 ------------------------------------------- */
	printf("[1] catalog: 8 parents / 48 logical cases / 83 endpoints\n");
	{
		unsigned parents = 0;
		unsigned logicals = 0;
		unsigned endpoints = 0;
		unsigned keyed = 0;

		CHECK(itest_logic_group_count() == 8,
		      "8 parent groups (got %u)",
		      (unsigned)itest_logic_group_count());
		CHECK(itest_logic_parent_count() == 8,
		      "8 parent contracts (got %u)",
		      (unsigned)itest_logic_parent_count());
		CHECK(itest_logic_logical_count() == 48,
		      "48 logical cases (got %u)",
		      (unsigned)itest_logic_logical_count());
		CHECK(itest_logic_case_count() == 83,
		      "83 endpoint rows (got %u)",
		      (unsigned)itest_logic_case_count());

		for (uint16_t p = 0; p < itest_logic_parent_count(); p++) {
			const struct itest_parent *pc = P(p);
			uint16_t eps = 0;

			parents++;
			CHECK(pc->group < itest_logic_group_count(),
			      "parent %u points outside GROUPS (%u)", p,
			      pc->group);
			CHECK(pc->selector != 0u,
			      "parent %s needs a stable selector",
			      pc->selection_id);
			CHECK(strcmp(pc->selection_id,
				     G(pc->group)->label) == 0,
			      "parent %s must name its group row (got %s)",
			      pc->selection_id, G(pc->group)->label);
			CHECK(pc->budget_ms == G(pc->group)->budget_ms &&
				      pc->budget_ms ==
					      itest_logic_group_budget(pc->group),
			      "parent %s: budget %u must match the group row",
			      pc->selection_id, (unsigned)pc->budget_ms);
			CHECK(pc->logical_cases ==
				      itest_logic_logical_count_of_group(pc->group),
			      "parent %s: %u logical cases declared, table has %u",
			      pc->selection_id, (unsigned)pc->logical_cases,
			      (unsigned)itest_logic_logical_count_of_group(
				      pc->group));
			for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
				if (C(i)->group == pc->group) {
					eps++;
				}
			}
			CHECK(pc->endpoints == eps,
			      "parent %s: %u endpoints declared, table has %u",
			      pc->selection_id, (unsigned)pc->endpoints, eps);
			CHECK(itest_logic_group_by_selector(pc->selector) ==
				      (int)pc->group,
			      "selector 0x%04x must resolve back to %s",
			      (unsigned)pc->selector, pc->selection_id);
			for (uint16_t q = 0; q < p; q++) {
				CHECK(P(q)->selector != pc->selector,
				      "selector 0x%04x is declared twice",
				      (unsigned)pc->selector);
			}
		}
		CHECK(parents == 8u, "8 parents visited (got %u)", parents);
		CHECK(itest_logic_group_by_selector(0u) < 0,
		      "selector 0 is not a parent group");
		CHECK(itest_logic_group_by_selector(0xFFFFu) < 0,
		      "an unassigned selector must not resolve");

		for (uint16_t l = 0; l < itest_logic_logical_count(); l++) {
			logicals++;
			CHECK(itest_logic_logical(l)->group <
				      itest_logic_group_count(),
			      "logical %u points outside GROUPS", l);
		}
		CHECK(logicals == 48u, "48 logical rows visited (got %u)",
		      logicals);

		/* 每条执行端都必须能靠 (group, key) 归到一条逻辑 case 上：
		 * 这正是运行时唯一的归属规则。 */
		for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
			unsigned hits = 0;

			endpoints++;
			for (uint16_t l = 0; l < itest_logic_logical_count();
			     l++) {
				if (itest_logic_logical(l)->group ==
					    C(i)->group &&
				    strcmp(itest_logic_logical(l)->key,
					   C(i)->key) == 0) {
					hits++;
				}
			}
			CHECK(hits == 1u,
			      "endpoint %s/%s must map to exactly one logical "
			      "case (got %u)", C(i)->suite, C(i)->test, hits);
			CHECK(C(i)->cpu == ITEST_CAT_CPU1 ||
				      C(i)->cpu == ITEST_CAT_CPU2,
			      "endpoint %s: cpu column must be one bit",
			      C(i)->suite);
		}
		CHECK(endpoints == 83u, "83 endpoints visited (got %u)",
		      endpoints);

		for (uint16_t g = 0; g < itest_logic_group_count(); g++) {
			if (G(g)->key[0] != '\0') {
				keyed++;
			}
		}
		CHECK(keyed == 1u,
		      "only the i3c parent declares a protocol key (got %u)",
		      keyed);

		for (size_t i = 0; i < sizeof(driver_suites) /
					   sizeof(driver_suites[0]);
		     i++) {
			CHECK(itest_logic_case_of_suite(driver_suites[i].name) !=
				      NULL,
			      "suite %s must have a catalog row on this core",
			      driver_suites[i].name);
		}
	}

	/* case_id 与运行期算法逐条一致，且同一张表里不得有重复 id。 */
	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		const char *core = (C(i)->cpu == ITEST_CAT_CPU2) ? "cpu2"
								 : "cpu1";
		uint32_t want = itest_res_case_id(ITEST_APP_ID_STR, core,
						  C(i)->suite, C(i)->test);

		CHECK(want == C(i)->id, "case %s/%s: table 0x%08x, computed "
		      "0x%08x", C(i)->suite, C(i)->test,
		      (unsigned int)C(i)->id, (unsigned int)want);
	}

	/* --- 2. 选择面只剩三条命令 --------------------------------------- */
	printf("[2] only all / all-local / an exact selection_id\n");
	CHECK(itest_run_local_matches("all"), "run all must be handled by cpu1");
	CHECK(itest_run_local_matches("all-local"),
	      "the no-argument batch is this core only");
	CHECK(itest_run_local_matches("i3c"),
	      "the i3c selection_id selects the whole parent group");
	CHECK(itest_run_local_matches("trng"), "trng lives on this core");
	CHECK(!itest_run_local_matches("i3c_controller"),
	      "a pack name is not an executable unit any more");
	CHECK(!itest_run_local_matches("i3c_t17"),
	      "a single case name is not an executable unit any more");
	CHECK(!itest_run_local_matches("trng1"),
	      "a suite name is not a selection_id");
	CHECK(!itest_run_local_matches("i3cX"),
	      "trailing characters must not match");
	CHECK(!itest_run_local_matches("adc_temper"),
	      "a cpu2-only group is not startable on this core");
	CHECK(!itest_run_local_matches("nonexistent"),
	      "an unknown name must not match anything");
	CHECK(itest_logic_name_state("adc_temper") == ITEST_NAME_REMOTE,
	      "adc_temper is owned by cpu2");
	CHECK(itest_logic_name_state("iopmp") == ITEST_NAME_DISABLED,
	      "iopmp is turned off in this selection");
	CHECK(itest_logic_name_state("i3c") == ITEST_NAME_LOCAL,
	      "i3c is owned by this core");
	CHECK(itest_logic_name_state("nope") == ITEST_NAME_UNKNOWN,
	      "an unregistered name is UNKNOWN");

	/* 尾随非法字符 / 包名 / 单 case 名：严格拒绝且零发送。 */
	{
		static const char *const bad[] = {
			"i3c_t17", "i3c_controller", "trng1", "i3cX", "allx",
			"i3c]", /* 非法尾右方括号 */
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

	/* --- 3. list：每个父组一行 --------------------------------------- */
	printf("[3] list prints one row per parent group\n");
	host_log_reset();
	itest_run_list();
	CHECK(host_log_has("[itest] tests (itest run <selection_id>):"),
	      "list must open with the catalog header");
	CHECK(host_log_count_of("[itest]   ") == 8,
	      "one row per parent group (saw %d)",
	      host_log_count_of("[itest]   "));
	CHECK(row_is("i3c", "34 logical") && row_is("i3c", "68 endpoint"),
	      "the i3c parent folds 34 logical cases / 68 endpoints, got: %s",
	      (row_of("i3c") != NULL) ? row_of("i3c") : "(none)");
	CHECK(!row_is("i3c", "[protocol key]") == false ||
		      row_is("i3c", "[protocol key]"),
	      "the i3c parent declares a protocol key");
	CHECK(row_is("i3c", "cpu1 <-> cpu2"),
	      "the i3c parent is a two-end group");
	CHECK(row_is("trng", "2 logical") && row_is("trng", "cpu1"),
	      "trng is a two-logical-case cpu1 group, got: %s",
	      (row_of("trng") != NULL) ? row_of("trng") : "(none)");
	CHECK(row_is("adc_temper", "cpu2") &&
		      row_is("qspi_flash", "cpu2"),
	      "the peer's singles read cpu2");
	CHECK(!host_log_has("[itest]   t01"),
	      "the ordered target cases must never be listed one by one");
	CHECK(host_log_has("not enabled in this selection: iopmp"),
	      "a name closed by the selection is listed once");

	/* 一次都没跑过：8 条全是 NOT RUN，没有任何历史标注。 */
	host_log_reset();
	itest_logic_print_summary();
	CHECK(host_log_has("summary: pass=0 fail=0 incomplete=0 not run=8"),
	      "every parent starts as NOT RUN (got: %s)",
	      (host_log_find_last("summary:") != NULL) ?
		      host_log_find_last("summary:") : "(none)");
	CHECK(host_log_count_of("NOT RUN") == 8,
	      "8 NOT RUN rows (saw %d)", host_log_count_of("NOT RUN"));
	CHECK_NO_HISTORY("fresh summary");

	/* --- 4. run all：逐父组，累计 40 条对核期待，34 条 target --------- */
	printf("[4] run all: 40 peer expectations, 34 of them targets\n");
	host_log_reset();
	host_expect_sum_reset();
	{
		int rc = itest_run_group("all");

		CHECK(rc == ITEST_RUN_PASS, "run all -> %d (expected PASS)", rc);
	}
	/* 新语义：run all = 逐父组执行，每次 finish 只带本组期待集。
	 * 单次 count 是最后一组的，批跑总数看累计值。 */
	CHECK(host_expect_sum() == 40,
	      "batch expect set has %u entries (expected 40)",
	      host_expect_sum());
	CHECK(host_expect_dispatch_sum() == 34,
	      "batch expect set has %u target (dispatch) entries (expected 34)",
	      host_expect_dispatch_sum());
	CHECK(host_start_flags() == 0u,
	      "run all asks cpu2 to run its own batch (flags=0), got 0x%x",
	      host_start_flags());
	CHECK(host_start_selector() != 0u,
	      "each parent group carries its own selector (last=0x%x)",
	      host_start_selector());
	CHECK(host_ran_times("i3c") == 1 && host_ran_times("trng1") == 1 &&
		      host_ran_times("trng0") == 1,
	      "the controller and both trng singles must run once each");
	/* i3c + trng + adc_temper + dma + spif = 5 PASS；三条 manual 父组本轮
	 * 没涉及。 */
	CHECK(host_log_has("summary: pass=5 fail=0 incomplete=0 not run=3"),
	      "summary must be 5/0/0/3 (got: %s)",
	      (host_log_find_last("summary:") != NULL) ?
		      host_log_find_last("summary:") : "(none)");
	CHECK(host_log_count_of("[itest] summary:") == 1,
	      "exactly one summary block per batch (saw %d)",
	      host_log_count_of("[itest] summary:"));
	CHECK(host_log_has("[itest] this run -> PASS"),
	      "the summary must end with this run's verdict");
	/* 父组一行 = 判定 + PASS 逻辑 case 数 / 逻辑 case 总数。 */
	CHECK(row_is("i3c", "PASS") && row_is("i3c", "34/34"),
	      "the i3c row must be PASS 34/34, got: %s",
	      (row_of("i3c") != NULL) ? row_of("i3c") : "(none)");
	CHECK(row_is("trng", "PASS") && row_is("trng", "2/2"),
	      "trng must be PASS 2/2, got: %s",
	      (row_of("trng") != NULL) ? row_of("trng") : "(none)");
	CHECK(row_is("adc_temper", "PASS") && row_is("dma", "PASS") &&
		      row_is("spif", "PASS"),
	      "cpu2's safe singles are their own rows and must pass");
	CHECK(row_is("app_iwdg", "NOT RUN") &&
		      row_is("qspi_flash", "NOT RUN") &&
		      row_is("emmc", "NOT RUN"),
	      "manual parents that were not involved read NOT RUN");
	CHECK_NO_DIAG("clean batch");
	CHECK_NO_HISTORY("after one batch");
	CHECK(latest_of("i3c")->mask == ITEST_CAT_BOTH,
	      "the frozen snapshot carries the two-end mask");
	CHECK(latest_of("i3c")->total == 34 && latest_of("i3c")->pass == 34,
	      "the snapshot keeps the logical-case denominator (got %u/%u)",
	      (unsigned)latest_of("i3c")->pass,
	      (unsigned)latest_of("i3c")->total);

	/* --- 5. 本核端点失败：只降级那一条逻辑 case ---------------------- */
	printf("[5] a failing controller case fails exactly one logical case\n");
	host_clear_test_mods();
	host_set_test_fail("i3c", "t17");
	host_log_reset();
	{
		int rc = itest_run_group("all");

		CHECK(rc == ITEST_RUN_FAIL, "run all -> %d (expected FAIL)", rc);
	}
	CHECK(verdict_of("i3c") == ITEST_LOGIC_FAIL,
	      "the i3c parent must be FAIL (got %u)", verdict_of("i3c"));
	CHECK(row_is("i3c", "FAIL") && row_is("i3c", "33/34"),
	      "the FAIL row must show 33/34, got: %s",
	      (row_of("i3c") != NULL) ? row_of("i3c") : "(none)");
	CHECK(row_is("i3c", "cpu1=fail"),
	      "the required endpoint status must be shown, got: %s",
	      (row_of("i3c") != NULL) ? row_of("i3c") : "(none)");
	CHECK(logical_row_is("t17", "FAIL") &&
		      logical_row_is("t17", "reason=assertion failed") &&
		      logical_row_is("t17", "suite=i3c"),
	      "the expanded row must name the suite and the reason, got: %s",
	      (logical_row_of("t17") != NULL) ? logical_row_of("t17") :
						"(none)");
	CHECK(logical_row_of("t18") == NULL,
	      "PASS logical cases must not be expanded");
	CHECK(host_log_has("pass=4 fail=1 incomplete=0 not run=3"),
	      "exactly one parent failed (got: %s)",
	      (host_log_find_last("summary:") != NULL) ?
		      host_log_find_last("summary:") : "(none)");
	host_clear_test_mods();

	/* --- 6. 对核端点失败：同一条逻辑 case 同样 FAIL ------------------ */
	printf("[6] a failing target case fails the same logical case\n");
	host_set_feed_fail_case(id_of_case("t02", ITEST_CAT_CPU2));
	host_log_reset();
	{
		int rc = itest_run_group("all");

		CHECK(rc == ITEST_RUN_FAIL, "run all -> %d (expected FAIL)", rc);
	}
	CHECK(verdict_of("i3c") == ITEST_LOGIC_FAIL,
	      "the i3c parent must be FAIL (got %u)", verdict_of("i3c"));
	CHECK(logical_row_is("t02", "FAIL") &&
		      logical_row_is("t02", "suite=t02") &&
		      logical_row_is("t02", "reason=assertion failed"),
	      "the failing peer end must be named, got: %s",
	      (logical_row_of("t02") != NULL) ? logical_row_of("t02") :
						"(none)");
	CHECK(logical_row_of("t01") == NULL,
	      "only the affected logical case is expanded");
	feed_clean();

	/* --- 6b. 双端各一条失败：32/34，两条都展开 ---------------------- */
	printf("[6b] one failure per end -> 32/34, both expanded\n");
	host_clear_test_mods();
	host_set_test_fail("i3c", "t09");
	host_set_feed_fail_case(id_of_case("t21", ITEST_CAT_CPU2));
	host_log_reset();
	{
		int rc = itest_run_group("all");

		CHECK(rc == ITEST_RUN_FAIL, "run all -> %d (expected FAIL)", rc);
	}
	CHECK(verdict_of("i3c") == ITEST_LOGIC_FAIL,
	      "the i3c parent must be FAIL (got %u)", verdict_of("i3c"));
	CHECK(row_is("i3c", "FAIL") && row_is("i3c", "32/34"),
	      "two failing logical cases must read 32/34, got: %s",
	      (row_of("i3c") != NULL) ? row_of("i3c") : "(none)");
	/* 两端各坏一条：行的端点状态必须两个都点名。 */
	CHECK(row_is("i3c", "cpu1=fail") && row_is("i3c", "cpu2=fail"),
	      "both ends must be named, got: %s",
	      (row_of("i3c") != NULL) ? row_of("i3c") : "(none)");
	/* 多个失败必须全部展开，各自指向自己的套件。 */
	CHECK(logical_row_is("t09", "FAIL") &&
		      logical_row_is("t09", "suite=i3c") &&
		      logical_row_is("t09", "reason=assertion failed"),
	      "the controller-side failure must be expanded, got: %s",
	      (logical_row_of("t09") != NULL) ? logical_row_of("t09") :
						      "(none)");
	CHECK(logical_row_is("t21", "FAIL") &&
		      logical_row_is("t21", "suite=t21"),
	      "the target-side failure must be expanded too, got: %s",
	      (logical_row_of("t21") != NULL) ? logical_row_of("t21") :
						      "(none)");
	CHECK(host_log_count_of("[itest]     ") == 2,
	      "exactly two expanded logical rows (saw %d)",
	      host_log_count_of("[itest]     "));
	CHECK(latest_of("i3c")->pass == 32 && latest_of("i3c")->total == 34,
	      "the snapshot must be 32/34 (got %u/%u)",
	      (unsigned)latest_of("i3c")->pass,
	      (unsigned)latest_of("i3c")->total);
	CHECK(latest_of("i3c")->mask == ITEST_CAT_BOTH,
	      "a two-end snapshot keeps both endpoint bits");
	CHECK(host_log_has("pass=4 fail=1 incomplete=0 not run=3"),
	      "exactly one parent failed (got: %s)",
	      (host_log_find_last("summary:") != NULL) ?
		      host_log_find_last("summary:") : "(none)");
	host_clear_test_mods();
	feed_clean();

	/* --- 7. 运输/内容不完整：一条都不能拼成 PASS --------------------- */
	printf("[7] missing / duplicate / unknown / skip / not-run -> INCOMPLETE\n");
	{
		struct {
			enum host_feed_mode mode;
			const char *what;
		} feeds[] = {
			{ HOST_FEED_MISSING, "missing" },
			{ HOST_FEED_DUP, "duplicate" },
			{ HOST_FEED_UNKNOWN, "unknown" },
			{ HOST_FEED_SKIP, "skip" },
			{ HOST_FEED_NOTRUN, "not-run" },
		};

		for (size_t i = 0; i < sizeof(feeds) / sizeof(feeds[0]); i++) {
			int rc;

			feed_clean();
			host_set_feed_mode(feeds[i].mode);
			host_log_reset();
			rc = itest_run_group("all");
			CHECK(rc == ITEST_RUN_INCOMPLETE,
			      "%s feed: run all -> %d (expected INCOMPLETE)",
			      feeds[i].what, rc);
			CHECK(host_log_has("pass=1 fail=0 incomplete=4 "
					   "not run=3"),
			      "%s feed: summary must be pass=1 incomplete=4 "
			      "not run=3 (got: %s)", feeds[i].what,
			      (host_log_find_last("summary:") != NULL) ?
				      host_log_find_last("summary:") :
				      "(none)");
			CHECK(verdict_of("i3c") == ITEST_LOGIC_INCOMPLETE,
			      "%s feed: the i3c parent must be INCOMPLETE (got %u)",
			      feeds[i].what, verdict_of("i3c"));
			CHECK(verdict_of("adc_temper") ==
				      ITEST_LOGIC_INCOMPLETE,
			      "%s feed: a cpu2-only parent must be INCOMPLETE "
			      "too (got %u)", feeds[i].what,
			      verdict_of("adc_temper"));
			CHECK(verdict_of("trng") == ITEST_LOGIC_PASS,
			      "%s feed: a local parent is unaffected (got %u)",
			      feeds[i].what, verdict_of("trng"));
			CHECK(logical_row_of("t01") != NULL,
			      "%s feed: the affected logical cases must be "
			      "expanded", feeds[i].what);
		}
	}
	/* 三种首要原因要读得出区别；都不是“断言失败”，也都不是 PASS。 */
	feed_clean();
	host_set_feed_mode(HOST_FEED_SKIP);
	host_log_reset();
	CHECK(itest_run_group("all") == ITEST_RUN_INCOMPLETE,
	      "skip feed: run all -> INCOMPLETE");
	CHECK(logical_row_is("t01", "reason=skipped"),
	      "a SKIP result must say skipped, got: %s",
	      (logical_row_of("t01") != NULL) ? logical_row_of("t01") :
						"(none)");
	/* 缺片：少一条结果 -> “缺结果”，不是“断言失败”。 */
	feed_clean();
	host_set_feed_mode(HOST_FEED_MISSING);
	host_log_reset();
	CHECK(itest_run_group("all") == ITEST_RUN_INCOMPLETE,
	      "missing feed: run all -> INCOMPLETE");
	CHECK(logical_row_is("t01", "reason=missing result"),
	      "a short result stream must say missing result, got: %s",
	      (logical_row_of("t01") != NULL) ? logical_row_of("t01") :
						"(none)");

	/* CRC 损坏：整批运输不完整。 */
	printf("[8] a corrupt CRC / a silent result stream -> INCOMPLETE\n");
	feed_clean();
	host_set_feed_crc_corrupt(true);
	host_log_reset();
	{
		int rc = itest_run_group("all");

		CHECK(rc == ITEST_RUN_INCOMPLETE,
		      "run all -> %d (expected INCOMPLETE)", rc);
	}
	CHECK(verdict_of("i3c") == ITEST_LOGIC_INCOMPLETE,
	      "a corrupt frame must downgrade the parent (got %u)",
	      verdict_of("i3c"));
	/* 运输细节只用于内部判定：Shell 字段里一条都没有。 */
	CHECK(!host_log_has("rc=") && !host_log_has("lost=") &&
		      !host_log_has("cpu2 cases:") && !host_log_has("diag"),
	      "transport details must stay internal");
	feed_clean();

	host_set_finish_rc(-ETIMEDOUT);
	host_log_reset();
	{
		int rc = itest_run_group("all");

		CHECK(rc == ITEST_RUN_INCOMPLETE,
		      "run all -> %d (expected INCOMPLETE)", rc);
	}
	CHECK(verdict_of("i3c") == ITEST_LOGIC_INCOMPLETE,
	      "no result stream must leave the parent INCOMPLETE (got %u)",
	      verdict_of("i3c"));
	/* 身份不符（HELLO 回来了但没有四项全对）同样不能算 PASS。 */
	feed_clean();
	host_set_hello_identity(false);
	host_log_reset();
	{
		int rc = itest_run_group("all");

		CHECK(rc == ITEST_RUN_INCOMPLETE,
		      "identity mismatch -> %d (expected INCOMPLETE)", rc);
	}
	CHECK(verdict_of("i3c") == ITEST_LOGIC_INCOMPLETE,
	      "an unverified peer must not produce PASS (got %u)",
	      verdict_of("i3c"));
	feed_clean();

	/* --- 8. 单个父组：只跑组内全部逻辑 case -------------------------- */
	printf("[9] run i3c: one selector, the whole group\n");
	host_log_reset();
	{
		int starts = host_peer_starts();
		int rc = itest_run_group("i3c");

		CHECK(rc == ITEST_RUN_PASS, "run i3c -> %d (expected PASS)", rc);
		CHECK(host_peer_starts() == starts + 1,
		      "exactly one START_GROUP per parent run (%d -> %d)",
		      starts, host_peer_starts());
	}
	CHECK(host_start_selector() == sel_of("i3c"),
	      "START must carry the parent's stable selector (got 0x%04x, "
	      "want 0x%04x)", host_start_selector(), (unsigned)sel_of("i3c"));
	CHECK((host_start_flags() & ITEST_RES_F_NO_RUN) != 0u,
	      "the controller group only builds the batch (flags=0x%x)",
	      host_start_flags());
	CHECK(host_expect_count() == 34 && host_expect_dispatch() == 34,
	      "the group expects its 34 targets (%u / %u dispatch)",
	      host_expect_count(), host_expect_dispatch());
	CHECK(host_ran_times("i3c") >= 1,
	      "the controller suite must have run on this core");
	CHECK(host_log_has("===== 'i3c' done -> PASS ====="),
	      "a single parent run closes with its own line");
	/* 运输/诊断字段只属于**本次运行**的输出；summary 会把本轮没涉及的
	 * 父组的上一份快照（例如 [8] 留下的 INCOMPLETE）一并打出来，所以
	 * 这条断言必须在拉 summary 之前。 */
	CHECK_NO_DIAG("single parent");
	/* 单个父组跑完不打批量 recap，summary 是另一条命令：显式拉一次。 */
	itest_run_summary();
	CHECK(row_is("i3c", "PASS") && row_is("i3c", "34/34"),
	      "the parent row must read PASS 34/34, got: %s",
	      (row_of("i3c") != NULL) ? row_of("i3c") : "(none)");

	/* 没有对核用例的父组：不开会话。 */
	host_log_reset();
	{
		int starts = host_peer_starts();
		int calls = host_rsync_calls();
		int rc = itest_run_group("trng");

		CHECK(rc == ITEST_RUN_PASS, "run trng -> %d (expected PASS)", rc);
		CHECK(host_peer_starts() == starts,
		      "a local-only parent must not send START_GROUP "
		      "(%d -> %d)", starts, host_peer_starts());
		/* 会话计数里允许的只有一次 run_id 分配（本核单调序号）；
		 * HELLO / START / FINISH 一帧都不能有。 */
		CHECK(host_rsync_calls() - calls <= 1,
		      "a local-only parent must not open a peer session "
		      "(%d -> %d)", calls, host_rsync_calls());
	}
	itest_run_summary();
	CHECK(host_ran_times("trng0") >= 1 && host_ran_times("trng1") >= 1,
	      "both trng suites must run");
	CHECK(row_is("trng", "PASS") && row_is("trng", "2/2"),
	      "trng must read PASS 2/2, got: %s",
	      (row_of("trng") != NULL) ? row_of("trng") : "(none)");

	/* --- 9. PASS -> FAIL -> PASS 直接覆盖 ---------------------------- */
	printf("[10] PASS -> FAIL -> PASS across repeated runs\n");
	host_log_reset();
	CHECK(itest_run_group("all") == ITEST_RUN_PASS, "run 1: PASS");
	CHECK(verdict_of("i3c") == ITEST_LOGIC_PASS, "i3c PASS");

	host_set_feed_fail_case(id_of_case("t05", ITEST_CAT_CPU2));
	host_log_reset();
	CHECK(itest_run_group("all") == ITEST_RUN_FAIL, "run 2: FAIL");
	CHECK(verdict_of("i3c") == ITEST_LOGIC_FAIL,
	      "run 2: i3c must FLIP to FAIL (got %u)", verdict_of("i3c"));
	feed_clean();

	host_log_reset();
	CHECK(itest_run_group("all") == ITEST_RUN_PASS, "run 3: PASS");
	CHECK(verdict_of("i3c") == ITEST_LOGIC_PASS,
	      "run 3: i3c must flip back to PASS (got %u)",
	      verdict_of("i3c"));

	/* --- 10. 本轮未涉及：保留快照，且不加任何标注 -------------------- */
	printf("[11] untouched parents keep their latest result, unmarked\n");
	host_log_reset();
	CHECK(itest_run_group("trng") == ITEST_RUN_PASS, "run trng -> PASS");
	host_log_reset();
	itest_run_summary();
	CHECK(host_log_count_of("[itest]   ") == 8,
	      "still 8 rows after a single-parent run (saw %d)",
	      host_log_count_of("[itest]   "));
	CHECK(row_is("trng", "PASS") && row_is("i3c", "PASS") &&
		      row_is("app_iwdg", "NOT RUN"),
	      "each row is its parent's own latest verdict");
	CHECK_NO_HISTORY("untouched parents");
	/* 只读命令不经过运行闸门。 */
	CHECK(!host_log_has("REFUSING"), "summary must not be gated");

	/* --- 11. 锁存后：批量与单组都不再驱动对核 ----------------------- */
	printf("[12] latched: run all and single parents send no START\n");
	itest_gate_latch("host: simulated local timeout");
	CHECK(itest_gate_blocked(), "the gate must latch after a timeout");

	host_log_reset();
	{
		int calls_before = host_rsync_calls();
		int ran_before = host_ran_count();
		int all_rc = itest_run_group("all");

		CHECK(all_rc == -EBUSY, "run all -> %d (expected -EBUSY)",
		      all_rc);
		CHECK(host_log_has("REFUSING group 'all'"),
		      "run all must be refused by the gate");
		CHECK(host_log_has("RESET the board"),
		      "the refusal must ask for a board reset, no new command");
		CHECK(host_rsync_calls() == calls_before,
		      "a refused `run all` must not touch the peer session "
		      "(%d -> %d)", calls_before, host_rsync_calls());
		CHECK(host_ran_count() == ran_before,
		      "a refused `run all` must not run any suite");
	}
	host_log_reset();
	{
		int calls_before = host_rsync_calls();
		int grp_rc = itest_run_group("i3c");

		CHECK(grp_rc == -EBUSY, "run i3c -> %d (expected -EBUSY)",
		      grp_rc);
		CHECK(host_log_has("REFUSING group 'i3c'"),
		      "a single group must be refused by the gate too");
		CHECK(host_rsync_calls() == calls_before,
		      "a refused single group must not touch the peer session");
	}
	host_log_reset();
	itest_run_list();
	CHECK(!host_log_has("REFUSING"),
	      "list must not be routed through the run gate");
	CHECK(host_log_count_of("[itest]   ") == 8,
	      "list keeps working while latched (saw %d)",
	      host_log_count_of("[itest]   "));

	if (fails != 0) {
		printf("\n--- log of the last scenario ---\n");
		host_log_dump();
	}
	printf("%s: %d failure(s)\n", fails == 0 ? "PASS" : "FAIL", fails);
	return fails == 0 ? 0 : 1;
}
