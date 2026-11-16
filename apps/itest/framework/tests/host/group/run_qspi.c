/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归 2/5：QSPI 四套件父组（对应 driver_test cpu1 的 qspi_flash）。
 *
 * 跑的代码与 driver 那份完全相同：core/itest_run.c + core/itest_logic.c +
 * core/itest_casecap.c + core/itest_watchdog.c + common/itest_res_agg.c。
 * 唯一不同的输入是 fixtures/qspi/itest_catalog.h —— 一个父组装着**四个**
 * 套件（id 8 / rw 10 / stg 10 / calib 6 = 34 条真实 ZTEST 用例）。
 *
 * 这份回归钉住“父组 ≠ 套件”这一层的契约：
 *   A. 四套件折叠成一条父组行：34 逻辑 case / 34 执行端 / 一个 selector，
 *      每个执行端的 case_id 都必须与运行期算出的逐条相等；
 *   B. 选择面只认 selection_id：套件名（qspi_flash_id 是真实套件名！）、
 *      包名、单 case 名、`qspi_flash]`（非法尾右方括号）、以及被
 *      selection 关闭的名字，一律 -ENOENT 且**零执行零发送**；
 *   C. 批量（run all）只跑 safe/peer：四个 manual 套件各自打一条 SKIP 并
 *      指明可执行单元是父组，父组保持 NOT RUN；
 *   D. `run qspi_flash` 按**真实 case 数**聚合：每套件一条自己的结果行
 *      （8/8、10/10、10/10、6/6），父组分数 34/34 —— 不是按套件数（4）、
 *      也不是按端点行数（34 条恰好相同，但分数的分母语义是逻辑 case）；
 *   E. 两个跨套件的失败同时展开、只降级它们自己那两条逻辑 case（32/34），
 *      其余 32 条仍是 PASS；
 *   F. 整组快照冻结：未涉及的父组保留上一份快照，重跑整份覆盖而不是
 *      跨批拼接（34/34 不会变成 36/34）。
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

/* 历史措辞与诊断字段一次都不得出现。 */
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

/* 四个真实套件的用例名，与 fixtures/qspi/itest_catalog.h 的 case 行逐字
 * 一致：casecap 用 <suite>/<test> 算 case_id，差一个字就归不到逻辑 case。 */
static const char *const qspi_id_tests[] = {
	"four_byte_mode_unknown_mfr", "get_parameters", "jedec_id_cached",
	"jedec_id_match", "jedec_id_null_arg", "line_width_set",
	"sfdp_header", "size_runtime",
};

static const char *const qspi_rw_tests[] = {
	"erase_non_sector_multiple_rejected", "erase_sector_all_ff",
	"erase_unaligned_addr_rejected", "read_past_end_rejected",
	"write_past_end_rejected", "write_read_len1", "write_read_len255",
	"write_read_len256", "write_read_len4096", "write_read_len8192",
};

static const char *const qspi_stg_tests[] = {
	"mode_222_rejected", "raw_read_1_1_1_ok", "raw_read_1_1_4_ok",
	"raw_read_1_4_4_ok", "spi_transceive_notsup", "stg_cmd_wren_ok",
	"stg_read_chunked_over_4096", "stg_reg_read_len_4097_rejected",
	"stg_write_len_4096_accepted", "stg_write_len_4097_rejected",
};

static const char *const qspi_calib_tests[] = {
	"calib_status_expected", "calib_status_null",
	"set_freq_above_max_rejected", "set_freq_below_min_rejected",
	"set_freq_boundary_6m25_accepted", "set_freq_zero_silent",
};

static const char *const spif_tests[] = {
	"device_ready", "cold_reset_state", "bus_pairing",
};

static const struct host_suite_def qspi_suites[] = {
	{ "qspi_flash_id", 8, qspi_id_tests },
	{ "qspi_flash_rw", 10, qspi_rw_tests },
	{ "qspi_flash_stg", 10, qspi_stg_tests },
	{ "qspi_flash_calib", 6, qspi_calib_tests },
	{ "spif", 3, spif_tests },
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

/* 一条逻辑 case 在 summary 里的展开行（key 后按 %-24s 补空格）。 */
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

/* 一个套件本轮那条结果行（`RUN_TAG "%-28s %s (%u/%u)"`）。 */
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

/* 34 条逻辑 case 的端点状态各是什么：这是“整组快照是否完整覆盖”的
 * 唯一证据（快照里每条都必须有结论，不能有 NOT RUN 的洞）。 */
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
		if (ls == NULL) {
			(*other)++;
			continue;
		}
		if (ls->verdict == ITEST_LOGIC_PASS) {
			(*pass)++;
		} else if (ls->verdict == ITEST_LOGIC_FAIL) {
			(*fail)++;
		} else {
			(*other)++;
		}
	}
}

/* 把对核结果流的注入恢复成“全 PASS、全送达”（本 fixture 没有对核行，
 * 保持默认即可，但会话相关的开关必须干净）。 */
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
	host_ztest_install(qspi_suites,
			   (unsigned)(sizeof(qspi_suites) / sizeof(qspi_suites[0])));
	feed_clean();

	/* --- 1. 四套件折叠成一条父组行 -------------------------------- */
	printf("[1] catalog: 1 parent folding 4 suites / 34 logical cases\n");
	{
		unsigned rows = 0;
		unsigned pass = 0;
		unsigned fail = 0;
		unsigned other = 0;
		const struct itest_parent *pc;
		int p = itest_logic_parent_of_group((uint16_t)gidx("qspi_flash"));

		CHECK(itest_logic_group_count() == 2,
		      "2 parent groups (got %u)",
		      (unsigned)itest_logic_group_count());
		CHECK(itest_logic_parent_count() == 2,
		      "2 parent contracts (got %u)",
		      (unsigned)itest_logic_parent_count());
		CHECK(itest_logic_logical_count() == 37,
		      "37 logical rows (got %u)",
		      (unsigned)itest_logic_logical_count());
		CHECK(itest_logic_case_count() == 37,
		      "37 endpoint rows (got %u)",
		      (unsigned)itest_logic_case_count());

		CHECK(p == 0, "qspi_flash must be the first parent (got %d)", p);
		pc = P((uint16_t)p);
		CHECK(pc->selector == 0x919cu,
		      "qspi_flash selector 0x%04x (want 0x919c)",
		      (unsigned)pc->selector);
		CHECK(itest_logic_group_by_selector(pc->selector) ==
			      (int)pc->group,
		      "selector 0x%04x must resolve back to the group",
		      (unsigned)pc->selector);
		CHECK(itest_logic_group_by_name("qspi_flash") == (int)pc->group,
		      "the selection_id must be the only name that resolves");
		CHECK(pc->logical_cases == 34 &&
			      itest_logic_logical_count_of_group(pc->group) == 34,
		      "34 logical cases declared / %u in the table",
		      (unsigned)itest_logic_logical_count_of_group(pc->group));
		CHECK(pc->endpoints == 34,
		      "34 endpoints declared (got %u)", (unsigned)pc->endpoints);
		CHECK(pc->budget_ms == 120000u &&
			      itest_logic_group_budget(pc->group) == 120000u,
		      "the parent budget is the whole-group budget (got %u)",
		      (unsigned)pc->budget_ms);
		/* 四个套件都必须在父组的 suites 列里，且命令列不产生套件短名。 */
		CHECK(strstr(G(pc->group)->suites, "qspi_flash_id") != NULL &&
			      strstr(G(pc->group)->suites, "qspi_flash_rw") != NULL &&
			      strstr(G(pc->group)->suites, "qspi_flash_stg") !=
				      NULL &&
			      strstr(G(pc->group)->suites, "qspi_flash_calib") !=
				      NULL,
		      "all four suites must be members of the parent group");
		CHECK(strcmp(G(pc->group)->command, "qspi_flash") == 0,
		      "the command column is the selection_id (got '%s')",
		      G(pc->group)->command);
		CHECK(itest_logic_group_mask(pc->group) == ITEST_CAT_CPU1,
		      "this fixture is a cpu1-only group (mask 0x%x)",
		      (unsigned)itest_logic_group_mask(pc->group));

		/* 每个套件在本核都要有 case 行，否则 classify() 无从取值。 */
		for (size_t i = 0; i < sizeof(qspi_suites) /
					   sizeof(qspi_suites[0]);
		     i++) {
			CHECK(itest_logic_case_of_suite(qspi_suites[i].name) !=
				      NULL,
			      "suite %s must have a catalog row",
			      qspi_suites[i].name);
		}

		/* 还没跑过：整组没有快照（分母也是 0）—— 条目级的结论只在冻结之后
		 * 才存在，没跑过时读到的默认值不能当成结论。 */
		tally_logical("qspi_flash", &rows, &pass, &fail, &other);
		CHECK(rows == 34, "34 logical rows in the group (got %u)", rows);
		CHECK(latest_of("qspi_flash")->run == 0u &&
			      latest_of("qspi_flash")->total == 0u,
		      "no snapshot before the first run (run %u / total %u)",
		      (unsigned)latest_of("qspi_flash")->run,
		      (unsigned)latest_of("qspi_flash")->total);
	}

	/* case_id 必须与运行期算法逐条一致，且表内不重复。 */
	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		const char *core = (C(i)->cpu == ITEST_CAT_CPU2) ? "cpu2"
								 : "cpu1";
		uint32_t want = itest_res_case_id(ITEST_APP_ID_STR, core,
						  C(i)->suite, C(i)->test);

		CHECK(want == C(i)->id, "case %s/%s: table 0x%08x, computed "
		      "0x%08x", C(i)->suite, C(i)->test,
		      (unsigned int)C(i)->id, (unsigned int)want);
		for (uint16_t k = 0; k < i; k++) {
			CHECK(C(k)->id != C(i)->id,
			      "case id 0x%08x is declared twice",
			      (unsigned int)C(i)->id);
		}
	}

	/* --- 2. 只认精确 selection_id：套件名 / 尾随方括号 / 关闭名 ---- */
	printf("[2] only the exact selection_id runs; nothing is sent\n");
	CHECK(itest_logic_name_state("qspi_flash") == ITEST_NAME_LOCAL,
	      "qspi_flash is owned by this core");
	CHECK(itest_logic_name_state("qspi_flash_id") == ITEST_NAME_UNKNOWN,
	      "a real suite name is not a selection_id");
	CHECK(itest_logic_name_state("iopmp") == ITEST_NAME_DISABLED,
	      "iopmp is turned off in this selection");
	/* 同一个前缀：'flash' 被关闭、'qspi_flash' 是父组。只做精确比较的
	 * 证据 —— 任何前缀/后缀匹配都会把两者混成一件事。 */
	CHECK(itest_logic_name_state("flash") == ITEST_NAME_DISABLED &&
		      itest_logic_name_state("qspi_flash") == ITEST_NAME_LOCAL,
	      "suffix matching must not leak between 'flash' and "
	      "'qspi_flash'");
	CHECK(itest_run_local_matches("qspi_flash"),
	      "the selection_id runs the whole group on this core");
	CHECK(itest_run_local_matches("all"), "run all is handled here");
	CHECK(!itest_run_local_matches("qspi_flash]"),
	      "a trailing ']' must not match");
	CHECK(!itest_run_local_matches("qspi_flash_id"),
	      "a suite name is not an executable unit");
	CHECK(!itest_run_local_matches("qspi_flash_rw/write_read_len1"),
	      "a single case name is not an executable unit");

	{
		static const char *const bad[] = {
			"qspi_flash]", "qspi_flash_id", "qspi_flash_calib",
			"qspi_flash_rw/write_read_len1", "qspi_flas", "iopmp",
			"flash",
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
			      "%s must not touch the peer session (%d/%d -> "
			      "%d/%d)", bad[i], calls, starts,
			      host_rsync_calls(), host_peer_starts());
			CHECK(host_ran_count() == ran,
			      "%s must not run any suite", bad[i]);
			CHECK(host_log_count_of("NOT AVAILABLE") == 1,
			      "%s: exactly one refusal line", bad[i]);
		}
	}

	/* --- 3. list：一条父组行 = 四套件之和 --------------------------- */
	printf("[3] list: one row per parent, 34 logical / 34 endpoints\n");
	host_log_reset();
	itest_run_list();
	CHECK(host_log_has("[itest] tests (itest run <selection_id>):"),
	      "list must open with the catalog header");
	CHECK(host_log_count_of("[itest]   ") == 2,
	      "one row per parent group (saw %d)",
	      host_log_count_of("[itest]   "));
	CHECK(row_is("qspi_flash", "34 logical") &&
		      row_is("qspi_flash", "34 endpoint"),
	      "the qspi_flash row must fold 34/34, got: %s",
	      (row_of("qspi_flash") != NULL) ? row_of("qspi_flash") : "(none)");
	CHECK(row_is("qspi_flash", "cpu1") && !row_is("qspi_flash", "cpu2"),
	      "the four suites live on this core, got: %s",
	      (row_of("qspi_flash") != NULL) ? row_of("qspi_flash") : "(none)");
	CHECK(!row_is("qspi_flash", "[protocol key]"),
	      "a single-end parent declares no protocol key");
	CHECK(row_is("spif", "3 logical"),
	      "then the safe parent, got: %s",
	      (row_of("spif") != NULL) ? row_of("spif") : "(none)");
	/* 四个套件名不得各自成为一行：父组是唯一可执行单元。 */
	CHECK(host_log_count_of("[itest]   qspi_flash_id") == 0,
	      "a member suite must never be listed as its own row");
	CHECK(host_log_has("not enabled in this selection: iopmp"),
	      "a name closed by the selection is listed once");

	host_log_reset();
	itest_logic_print_summary();
	CHECK(host_log_has("summary: pass=0 fail=0 incomplete=0 not run=2"),
	      "both parents start as NOT RUN (got: %s)",
	      (host_log_find_last("summary:") != NULL) ?
		      host_log_find_last("summary:") : "(none)");
	CHECK(host_log_count_of("NOT RUN") == 2,
	      "2 NOT RUN rows (saw %d)", host_log_count_of("NOT RUN"));
	CHECK_NO_HISTORY("fresh summary");

	/* --- 4. run all：四个 manual 套件只提示、不启动 ------------------ */
	printf("[4] run all: only the safe parent runs; manual suites are "
	       "named\n");
	host_log_reset();
	{
		int starts = host_peer_starts();
		int rc = itest_run_group("all");

		CHECK(rc == ITEST_RUN_PASS, "run all -> %d (expected PASS)", rc);
		CHECK(host_peer_starts() == starts &&
			      host_start_selector() == 0u,
		      "a local-only batch must not send START_GROUP");
	}
	CHECK(host_ran_times("spif") == 1,
	      "the safe suite runs once in a batch (got %d)",
	      host_ran_times("spif"));
	CHECK(host_ran_times("qspi_flash_id") == 0 &&
		      host_ran_times("qspi_flash_rw") == 0 &&
		      host_ran_times("qspi_flash_stg") == 0 &&
		      host_ran_times("qspi_flash_calib") == 0,
	      "no manual suite may start in a batch");
	CHECK(host_log_count_of("manual: 'itest run qspi_flash'") == 4,
	      "each manual suite must point at its parent selection_id "
	      "(saw %d)", host_log_count_of("manual: 'itest run qspi_flash'"));
	itest_run_summary();
	CHECK(row_is("spif", "PASS") && row_is("spif", "3/3"),
	      "the safe parent must be PASS 3/3, got: %s",
	      (row_of("spif") != NULL) ? row_of("spif") : "(none)");
	CHECK(row_is("qspi_flash", "NOT RUN"),
	      "a batch must not touch the manual parent, got: %s",
	      (row_of("qspi_flash") != NULL) ? row_of("qspi_flash") :
						      "(none)");
	CHECK_NO_DIAG("batch");

	/* --- 5. run qspi_flash：四套件按真实 case 数聚合 ----------------- */
	printf("[5] run qspi_flash: 8/8 + 10/10 + 10/10 + 6/6 = 34/34\n");
	host_log_reset();
	{
		int calls = host_rsync_calls();
		int rc = itest_run_group("qspi_flash");

		CHECK(rc == ITEST_RUN_PASS,
		      "run qspi_flash -> %d (expected PASS)", rc);
		/* 本 fixture 没有对核行：合法 0/0，不许开对核会话。 */
		CHECK(host_peer_starts() == 0,
		      "a group with no peer row must not send START_GROUP");
		CHECK(host_rsync_calls() - calls <= 1,
		      "no peer session for a local-only group (%d -> %d)",
		      calls, host_rsync_calls());
	}
	CHECK(host_log_has("cpu2: 0 case expected for 'qspi_flash'"),
	      "the legal 0/0 shape must be stated");
	CHECK(host_ran_times("qspi_flash_id") == 1 &&
		      host_ran_times("qspi_flash_rw") == 1 &&
		      host_ran_times("qspi_flash_stg") == 1 &&
		      host_ran_times("qspi_flash_calib") == 1,
	      "all four suites must run exactly once each");
	/* 每套件一条自己的结果行，数字来自真实注册用例数。 */
	CHECK(suite_row_is("qspi_flash_id", "PASS (8/8)"),
	      "qspi_flash_id must report 8/8, got: %s",
	      (suite_row_of("qspi_flash_id") != NULL) ?
		      suite_row_of("qspi_flash_id") : "(none)");
	CHECK(suite_row_is("qspi_flash_rw", "PASS (10/10)"),
	      "qspi_flash_rw must report 10/10, got: %s",
	      (suite_row_of("qspi_flash_rw") != NULL) ?
		      suite_row_of("qspi_flash_rw") : "(none)");
	CHECK(suite_row_is("qspi_flash_stg", "PASS (10/10)"),
	      "qspi_flash_stg must report 10/10, got: %s",
	      (suite_row_of("qspi_flash_stg") != NULL) ?
		      suite_row_of("qspi_flash_stg") : "(none)");
	CHECK(suite_row_is("qspi_flash_calib", "PASS (6/6)"),
	      "qspi_flash_calib must report 6/6, got: %s",
	      (suite_row_of("qspi_flash_calib") != NULL) ?
		      suite_row_of("qspi_flash_calib") : "(none)");
	CHECK(host_log_has("===== 'qspi_flash' done -> PASS ====="),
	      "a single parent run closes with its own line");

	/* 快照：整组 34 条逻辑 case 全部有结论，没有洞。 */
	CHECK(verdict_of("qspi_flash") == ITEST_LOGIC_PASS,
	      "the parent must be PASS (got %u)", verdict_of("qspi_flash"));
	CHECK(latest_of("qspi_flash")->pass == 34 &&
		      latest_of("qspi_flash")->total == 34,
	      "the snapshot keeps the logical denominator (%u/%u)",
	      (unsigned)latest_of("qspi_flash")->pass,
	      (unsigned)latest_of("qspi_flash")->total);
	CHECK(latest_of("qspi_flash")->mask == ITEST_CAT_CPU1,
	      "the snapshot carries this core's mask (0x%x)",
	      (unsigned)latest_of("qspi_flash")->mask);
	CHECK(latest_of("qspi_flash")->run != 0u,
	      "a frozen snapshot must carry its run id");
	{
		unsigned rows = 0, pass = 0, fail = 0, other = 0;

		tally_logical("qspi_flash", &rows, &pass, &fail, &other);
		CHECK(rows == 34 && pass == 34 && fail == 0 && other == 0,
		      "all 34 logical cases must be PASS in one snapshot "
		      "(rows %u / pass %u / fail %u / other %u)", rows, pass,
		      fail, other);
	}
	itest_run_summary();
	CHECK(row_is("qspi_flash", "PASS") && row_is("qspi_flash", "34/34"),
	      "the parent row must read PASS 34/34, got: %s",
	      (row_of("qspi_flash") != NULL) ? row_of("qspi_flash") : "(none)");
	CHECK(host_log_has("summary: pass=2 fail=0 incomplete=0 not run=0"),
	      "both parents are PASS now (got: %s)",
	      (host_log_find_last("summary:") != NULL) ?
		      host_log_find_last("summary:") : "(none)");
	CHECK_NO_HISTORY("after one full group");

	/* --- 6. 两个跨套件失败：32/34，两条都展开、其余不动 ------------- */
	printf("[6] two failures in two suites -> 32/34, both expanded\n");
	host_set_test_fail("qspi_flash_id", "sfdp_header");
	host_set_test_fail("qspi_flash_calib", "set_freq_zero_silent");
	host_log_reset();
	{
		int rc = itest_run_group("qspi_flash");

		CHECK(rc == ITEST_RUN_FAIL, "run qspi_flash -> %d (expected FAIL)",
		      rc);
	}
	CHECK(verdict_of("qspi_flash") == ITEST_LOGIC_FAIL,
	      "the parent must be FAIL (got %u)", verdict_of("qspi_flash"));
	itest_run_summary();
	CHECK(row_is("qspi_flash", "FAIL") && row_is("qspi_flash", "32/34"),
	      "the FAIL row must show 32/34, got: %s",
	      (row_of("qspi_flash") != NULL) ? row_of("qspi_flash") : "(none)");
	CHECK(row_is("qspi_flash", "cpu1=fail"),
	      "the endpoint status must be shown, got: %s",
	      (row_of("qspi_flash") != NULL) ? row_of("qspi_flash") : "(none)");
	/* 只有失败的那两条被展开，且各自指向自己的套件。 */
	CHECK(logical_row_is("qspi_flash_id/sfdp_header", "FAIL") &&
		      logical_row_is("qspi_flash_id/sfdp_header",
				     "reason=assertion failed") &&
		      logical_row_is("qspi_flash_id/sfdp_header",
				     "suite=qspi_flash_id"),
	      "the first failure must be expanded, got: %s",
	      (logical_row_of("qspi_flash_id/sfdp_header") != NULL) ?
		      logical_row_of("qspi_flash_id/sfdp_header") : "(none)");
	CHECK(logical_row_is("qspi_flash_calib/set_freq_zero_silent", "FAIL") &&
		      logical_row_is("qspi_flash_calib/set_freq_zero_silent",
				     "suite=qspi_flash_calib"),
	      "the second failure must be expanded too, got: %s",
	      (logical_row_of("qspi_flash_calib/set_freq_zero_silent") !=
		       NULL) ?
		      logical_row_of("qspi_flash_calib/set_freq_zero_silent") :
		      "(none)");
	CHECK(logical_row_of("qspi_flash_rw/write_read_len1") == NULL,
	      "PASS logical cases must not be expanded");
	CHECK(host_log_count_of("[itest]     ") == 2,
	      "exactly two expanded logical rows (saw %d)",
	      host_log_count_of("[itest]     "));
	/* 套件层：只有出问题的两套件变红，另外两套仍是满分。 */
	CHECK(suite_row_is("qspi_flash_id", "FAIL (7/8)"),
	      "qspi_flash_id must read 7/8, got: %s",
	      (suite_row_of("qspi_flash_id") != NULL) ?
		      suite_row_of("qspi_flash_id") : "(none)");
	CHECK(suite_row_is("qspi_flash_calib", "FAIL (5/6)"),
	      "qspi_flash_calib must read 5/6, got: %s",
	      (suite_row_of("qspi_flash_calib") != NULL) ?
		      suite_row_of("qspi_flash_calib") : "(none)");
	CHECK(suite_row_is("qspi_flash_rw", "PASS (10/10)") &&
		      suite_row_is("qspi_flash_stg", "PASS (10/10)"),
	      "the untouched suites must stay green");
	{
		unsigned rows = 0, pass = 0, fail = 0, other = 0;

		tally_logical("qspi_flash", &rows, &pass, &fail, &other);
		CHECK(rows == 34 && pass == 32 && fail == 2 && other == 0,
		      "the snapshot must be 32 PASS + 2 FAIL over 34 rows "
		      "(rows %u / pass %u / fail %u / other %u)", rows, pass,
		      fail, other);
	}

	/* --- 7. 不跨批累积：别的父组不改它，重跑整份覆盖 ---------------- */
	printf("[7] snapshots never accumulate across batches\n");
	{
		uint32_t run_before = latest_of("qspi_flash")->run;

		feed_clean();
		host_log_reset();
		CHECK(itest_run_group("spif") == ITEST_RUN_PASS,
		      "run spif -> PASS");
		itest_run_summary();
		CHECK(row_is("qspi_flash", "FAIL") &&
			      row_is("qspi_flash", "32/34"),
		      "an unrelated run must keep the previous snapshot, got: "
		      "%s", (row_of("qspi_flash") != NULL) ?
				    row_of("qspi_flash") : "(none)");
		CHECK(latest_of("qspi_flash")->run == run_before,
		      "the snapshot's run id must not drift (%u -> %u)",
		      (unsigned)run_before,
		      (unsigned)latest_of("qspi_flash")->run);
		CHECK(host_log_has("summary: pass=1 fail=1 incomplete=0 not run=0"),
		      "one PASS + one FAIL (got: %s)",
		      (host_log_find_last("summary:") != NULL) ?
			      host_log_find_last("summary:") : "(none)");

		/* 清掉注入后重跑同一组：分数整份覆盖回 34/34（不是 36/34）。 */
		host_log_reset();
		CHECK(itest_run_group("qspi_flash") == ITEST_RUN_PASS,
		      "re-run qspi_flash -> PASS");
		CHECK(latest_of("qspi_flash")->run != run_before,
		      "a new run must produce a new snapshot");
		CHECK(latest_of("qspi_flash")->pass == 34 &&
			      latest_of("qspi_flash")->total == 34,
		      "the re-run must overwrite, not accumulate (got %u/%u)",
		      (unsigned)latest_of("qspi_flash")->pass,
		      (unsigned)latest_of("qspi_flash")->total);
		itest_run_summary();
		CHECK(row_is("qspi_flash", "PASS") &&
			      row_is("qspi_flash", "34/34"),
		      "the row must be back to PASS 34/34, got: %s",
		      (row_of("qspi_flash") != NULL) ?
			      row_of("qspi_flash") : "(none)");
		CHECK(host_log_has("summary: pass=2 fail=0 incomplete=0 not run=0"),
		      "no failure may survive the overwrite (got: %s)",
		      (host_log_find_last("summary:") != NULL) ?
			      host_log_find_last("summary:") : "(none)");
	}
	CHECK_NO_HISTORY("after the overwrite");
	CHECK_NO_DIAG("after the overwrite");

	if (fails != 0) {
		printf("\n--- log of the last scenario ---\n");
		host_log_dump();
	}
	printf("%s: %d failure(s)\n", fails == 0 ? "PASS" : "FAIL", fails);
	return fails == 0 ? 0 : 1;
}
