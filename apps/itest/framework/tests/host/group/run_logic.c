/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归 3/4：**三级模型本身**的契约（与任何具体协议无关）。
 *
 * 跑的是固件真代码 core/itest_logic.c + fixtures/logic 里那份通用形状的
 * catalog（六个父组 / 八条逻辑 case / 九条执行端）。钉住的是：
 *
 *   A. 运行时只有三级 —— group、logical case、endpoint mask。mask 只有
 *      cpu1 / cpu2 / 双端三种，且它就是该 group 的 case 行 cpu 列的并集：
 *      不存在第二张端点表，也不存在 kind / service / boot_state 分类分支；
 *   B. 生成表是**唯一**真值源：case_id 由运行期同一个算法反算逐条核对，
 *      协议键只出现在声明了它的那条 group 上；
 *   C. CPU1 只保留每个 group 的最近一次结果：重复运行直接覆盖，不受累计
 *      计数影响；冻结是幂等的；没跑过的 group 打 NOT RUN；
 *   D. 双端 group 的任一端 FAIL / 缺片 / 运输不完整都不是 PASS；
 *   E. 只有对核 case 的 group（mask = cpu2）三态可用：NOT RUN / PASS /
 *      INCOMPLETE，且“跑了但结果没到齐”不会被读成通过；
 *   F. 输出里没有任何历史字样（earlier run / not-in-this-run / never run）
 *      与逐端点罗列。
 */
#include <stdio.h>
#include <string.h>

#include "group_rt.h"
#include "itest_logic.h"
#include "itest_res_proto.h"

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

/* fixture 的 group 下标（顺序固定，断言只按位置，不按名字猜语义）。 */
enum {
	G_ALPHA = 0, /* cpu1 单端 */
	G_BETA = 1,  /* 双端，共享协议键 b1 */
	G_GAMMA = 2, /* 只有对核 case */
	G_MR = 3,    /* 同核两条 case */
	G_DELTA = 4, /* 只有对核 case 的第二条 */
	G_PKG = 5,   /* 同包两个套件 */
};

static const struct itest_group *G(uint16_t i)
{
	return itest_logic_group(i);
}

static const struct itest_case *C(uint16_t i)
{
	return itest_logic_case(i);
}

static const struct itest_logic_latest *latest(int i)
{
	return itest_logic_latest((uint16_t)i);
}

/* 某一套件的 case_id（catalog 是唯一真值源，测试也从它读）。 */
static uint32_t id_of_suite(const char *suite)
{
	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		if (strcmp(C(i)->suite, suite) == 0) {
			return C(i)->id;
		}
	}
	printf("fixture: no case row for suite '%s'\n", suite);
	fails++;
	return 0;
}

/* 一条父组在输出里的那行（label 后按 %-26s 补空格）。 */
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

/* 父组行的条数。不能直接数 "[itest]   "：展开行头也以这三个空格开头，
 * 必须把多缩进两格的展开行减掉。 */
static int rows_in_log(void)
{
	return host_log_count_of("[itest]   ") -
	       host_log_count_of("[itest]     ");
}

/* 一条结果 + 冻结。 */
static void note(uint32_t run_id, uint32_t case_id, uint8_t status)
{
	itest_logic_begin(run_id);
	itest_logic_note_case(case_id, status, ITEST_RES_R_NONE);
	itest_logic_freeze();
}

int main(void)
{
	printf("[1] catalog: three levels, one source of truth\n");
	CHECK(itest_logic_group_count() == 6, "6 groups (got %u)",
	      (unsigned)itest_logic_group_count());
	CHECK(itest_logic_case_count() == 9, "9 case rows (got %u)",
	      (unsigned)itest_logic_case_count());

	/* mask 是 case 行 cpu 列的并集，不是一个独立的表。 */
	for (uint16_t g = 0; g < itest_logic_group_count(); g++) {
		uint8_t m = 0;

		for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
			if (C(i)->group == g) {
				m |= C(i)->cpu;
			}
		}
		CHECK(m == itest_logic_group_mask(g),
		      "group %s: mask 0x%x != union of its case rows 0x%x",
		      G(g)->label, itest_logic_group_mask(g), m);
		CHECK(m == ITEST_CAT_CPU1 || m == ITEST_CAT_CPU2 ||
			      m == ITEST_CAT_BOTH,
		      "group %s: mask 0x%x is not one of the three legal sets",
		      G(g)->label, m);
		CHECK(G(g)->label[0] != '\0' && G(g)->suites[0] != '\0' &&
			      G(g)->budget_ms != 0u,
		      "group %s: label / suites / budget must be declared",
		      G(g)->label);
	}
	CHECK(itest_logic_group_mask(G_ALPHA) == ITEST_CAT_CPU1, "alpha is cpu1");
	CHECK(itest_logic_group_mask(G_BETA) == ITEST_CAT_BOTH, "beta is both");
	CHECK(itest_logic_group_mask(G_GAMMA) == ITEST_CAT_CPU2, "gamma is cpu2");
	CHECK(itest_logic_group_mask(G_MR) == ITEST_CAT_CPU1, "mr is cpu1");
	CHECK(itest_logic_group_mask(G_DELTA) == ITEST_CAT_CPU2, "delta is cpu2");
	CHECK(itest_logic_group_mask(G_PKG) == ITEST_CAT_CPU1, "pkg is cpu1");

	/* 父组契约：selector 稳定且可反查、预算三处同值、计数与三级表一致。 */
	CHECK(itest_logic_parent_count() == 6, "6 parent rows (got %u)",
	      (unsigned)itest_logic_parent_count());
	for (uint16_t i = 0; i < itest_logic_parent_count(); i++) {
		const struct itest_parent *p = itest_logic_parent(i);

		CHECK(p->selector != 0u &&
			      itest_logic_group_by_selector(p->selector) ==
				      (int)p->group,
		      "parent %s: selector 0x%04x must resolve back to its "
		      "group", p->selection_id, (unsigned)p->selector);
		CHECK(strcmp(p->selection_id, G(p->group)->label) == 0,
		      "parent %s: selection_id must be the group label (%s)",
		      p->selection_id, G(p->group)->label);
		CHECK(p->budget_ms == G(p->group)->budget_ms &&
			      itest_logic_group_budget(p->group) == p->budget_ms,
		      "parent %s: budget must be the same number in all three "
		      "places", p->selection_id);
		CHECK(p->logical_cases ==
			      itest_logic_logical_count_of_group(p->group),
		      "parent %s: %u logical cases declared, table has %u",
		      p->selection_id, (unsigned)p->logical_cases,
		      (unsigned)itest_logic_logical_count_of_group(p->group));
	}

	/* 协议键只来自父组行；执行端行的 key 是它所属**逻辑 case** 的定位键
	 * （不是父组协议键），(group, key) 必须恰好命中一条逻辑 case。 */
	{
		unsigned keyed = 0;

		for (uint16_t g = 0; g < itest_logic_group_count(); g++) {
			if (G(g)->key[0] != '\0') {
				keyed++;
			}
		}
		CHECK(keyed == 1 && strcmp(G(G_BETA)->key, "b1") == 0,
		      "exactly the declared pair carries a protocol key");
	}

	/* 每条逻辑 case 的执行端条数 = catalog 的 cases 列。 */
	for (uint16_t l = 0; l < itest_logic_logical_count(); l++) {
		const struct itest_logical *lg = itest_logic_logical(l);
		unsigned n = 0;

		for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
			if (C(i)->group == lg->group &&
			    strcmp(C(i)->key, lg->key) == 0) {
				n++;
			}
		}
		CHECK(n == lg->cases,
		      "logical %s: %u case rows declared, table has %u",
		      lg->key, (unsigned)lg->cases, n);
	}

	/* 每个执行端靠 (group, key) 恰归属一条逻辑 case。 */
	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		unsigned hits = 0;

		for (uint16_t l = 0; l < itest_logic_logical_count(); l++) {
			const struct itest_logical *lg = itest_logic_logical(l);

			if (lg->group == C(i)->group &&
			    strcmp(lg->key, C(i)->key) == 0) {
				hits++;
			}
		}
		CHECK(hits == 1u,
		      "case %s: key '%s' must locate exactly one logical case "
		      "in its group (got %u)", C(i)->suite, C(i)->key, hits);
	}

	/* case_id 与运行期算法逐条一致；同一张表里不得有重复 id。 */
	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		const char *core = (C(i)->cpu == ITEST_CAT_CPU2) ? "cpu2" : "cpu1";
		uint32_t want = itest_res_case_id(ITEST_APP_ID_STR, core,
						  C(i)->suite, C(i)->test);

		CHECK(want == C(i)->id, "case %s: table 0x%08x, computed 0x%08x",
		      C(i)->suite, (unsigned int)C(i)->id, (unsigned int)want);
		for (uint16_t k = 0; k < i; k++) {
			CHECK(C(k)->id != C(i)->id,
			      "case id 0x%08x is declared twice",
			      (unsigned int)C(i)->id);
		}
	}

	printf("[2] list / summary read that same table\n");
	host_log_reset();
	itest_logic_print_list();
	CHECK(host_log_has("[itest] tests (itest run <selection_id>):"),
	      "list must open with the catalog header (the selector is the "
	      "only accepted spelling)");
	CHECK(rows_in_log() == 6, "one row per parent group (saw %d)",
	      rows_in_log());
	CHECK(row_is("alpha", "cpu1") && row_is("mr", "cpu1") &&
		      row_is("pkg", "cpu1"),
	      "cpu1-only groups must read cpu1");
	CHECK(row_is("beta", "cpu1 <-> cpu2"),
	      "the pair must read cpu1 <-> cpu2, got: %s",
	      (row_of("beta") != NULL) ? row_of("beta") : "(none)");
	CHECK(row_is("gamma", "cpu2") && row_is("delta", "cpu2"),
	      "cpu2-only groups must read cpu2");
	CHECK(host_log_count_of("[protocol key]") == 1,
	      "exactly the declared pair shows a protocol key (saw %d)",
	      host_log_count_of("[protocol key]"));
	CHECK(host_log_has("not enabled in this selection: zeta"),
	      "a name closed by the selection is listed once");
	CHECK(!host_log_has("cpu1:") && !host_log_has("required") &&
		      !host_log_has("service") && !host_log_has("boot"),
	      "no per-endpoint dump and no package-internal wording");

	/* 还没跑过：每一行都只能是 NOT RUN。 */
	itest_logic_print_summary();
	CHECK(host_log_has("summary: pass=0 fail=0 incomplete=0 not run=6"),
	      "every group starts as NOT RUN (got: %s)",
	      (host_log_find_last("summary:") != NULL) ?
		      host_log_find_last("summary:") : "(none)");
	CHECK(host_log_count_of("NOT RUN") == 6,
	      "six NOT RUN rows (saw %d)", host_log_count_of("NOT RUN"));
	CHECK(!host_log_has("never run") && !host_log_has("earlier run") &&
		      !host_log_has("not-in-this-run") && !host_log_has("run #"),
	      "no history wording may exist");

	printf("[3] latest wins: a repeat run overwrites, never accumulates\n");
	note(1001, id_of_suite("alpha"), ITEST_RES_PASS);
	CHECK(latest(G_ALPHA)->verdict == ITEST_LOGIC_PASS, "alpha PASS");
	CHECK(latest(G_BETA)->verdict == ITEST_LOGIC_NOT_RUN,
	      "an untouched group stays NOT RUN (got %u)",
	      latest(G_BETA)->verdict);
	CHECK(itest_logic_run_verdict() == ITEST_LOGIC_PASS, "run verdict PASS");
	host_log_reset();
	itest_logic_print_summary();
	CHECK(host_log_has("summary: pass=1 fail=0 incomplete=0 not run=5"),
	      "one group counted once (got: %s)",
	      (host_log_find_last("summary:") != NULL) ?
		      host_log_find_last("summary:") : "(none)");

	note(1002, id_of_suite("alpha"), ITEST_RES_FAIL);
	CHECK(latest(G_ALPHA)->verdict == ITEST_LOGIC_FAIL,
	      "alpha must flip to FAIL (got %u)", latest(G_ALPHA)->verdict);
	CHECK(latest(G_ALPHA)->reason == ITEST_RES_R_ASSERT,
	      "the reason must be the assertion (got 0x%x)",
	      (unsigned)latest(G_ALPHA)->reason);
	host_log_reset();
	itest_logic_print_summary();
	CHECK(row_is("alpha", "FAIL") && row_is("alpha", "0/1") &&
		      row_is("alpha", "cpu1=fail"),
	      "the parent row carries the verdict, the score and the endpoint "
	      "state, got: %s",
	      (row_of("alpha") != NULL) ? row_of("alpha") : "(none)");
	CHECK(logical_row_has("alpha", "reason=assertion failed") &&
		      logical_row_has("alpha", "suite=alpha"),
	      "the FAIL detail belongs to the expanded logical case, got: %s",
	      (logical_row_of("alpha") != NULL) ? logical_row_of("alpha") :
						  "(none)");
	CHECK(host_log_has("summary: pass=0 fail=1 incomplete=0 not run=5"),
	      "the FAIL must replace the earlier PASS, not add to it");

	note(1003, id_of_suite("alpha"), ITEST_RES_PASS);
	CHECK(latest(G_ALPHA)->verdict == ITEST_LOGIC_PASS,
	      "alpha must be PASS again once the failure is gone (got %u)",
	      latest(G_ALPHA)->verdict);

	/* 冻结幂等：同一轮再冻一次不会把新记的结果塞进快照。 */
	itest_logic_begin(1004);
	itest_logic_note_case(id_of_suite("alpha"), ITEST_RES_PASS,
			      ITEST_RES_R_NONE);
	itest_logic_freeze();
	itest_logic_note_case(id_of_suite("alpha"), ITEST_RES_FAIL,
			      ITEST_RES_R_ASSERT);
	itest_logic_freeze();
	CHECK(latest(G_ALPHA)->verdict == ITEST_LOGIC_PASS,
	      "freeze is idempotent (got %u)", latest(G_ALPHA)->verdict);

	/* 一轮什么都没碰：本轮结论 NOT RUN，但上一轮快照仍在。 */
	itest_logic_begin(1005);
	itest_logic_freeze();
	CHECK(itest_logic_run_verdict() == ITEST_LOGIC_NOT_RUN,
	      "a run that touches nothing is NOT RUN");
	CHECK(latest(G_ALPHA)->verdict == ITEST_LOGIC_PASS,
	      "the untouched snapshot is kept (got %u)",
	      latest(G_ALPHA)->verdict);

	printf("[4] a pair needs both ends\n");
	note(1010, id_of_suite("beta"), ITEST_RES_PASS);
	CHECK(latest(G_BETA)->verdict == ITEST_LOGIC_INCOMPLETE,
	      "one end only must be INCOMPLETE (got %u)",
	      latest(G_BETA)->verdict);
	CHECK(latest(G_BETA)->reason == ITEST_LOGIC_R_MISSING,
	      "the reason must be the missing end (got 0x%x)",
	      (unsigned)latest(G_BETA)->reason);

	/* 两端必须在**同一轮**里都有结果：每次 note() 开新一轮，上一轮的那
	 * 一端不会被带到下一轮（“最近一次覆盖”而不是累计）。 */
	itest_logic_begin(1010);
	itest_logic_note_case(id_of_suite("beta"), ITEST_RES_PASS,
			      ITEST_RES_R_NONE);
	itest_logic_note_case(id_of_suite("beta_t"), ITEST_RES_PASS,
			      ITEST_RES_R_NONE);
	itest_logic_freeze();
	CHECK(latest(G_BETA)->verdict == ITEST_LOGIC_PASS,
	      "both ends PASS -> PASS (got %u)", latest(G_BETA)->verdict);

	itest_logic_begin(1011);
	itest_logic_note_case(id_of_suite("beta"), ITEST_RES_PASS,
			      ITEST_RES_R_NONE);
	itest_logic_note_case(id_of_suite("beta_t"), ITEST_RES_FAIL,
			      ITEST_RES_R_ASSERT);
	itest_logic_freeze();
	CHECK(latest(G_BETA)->verdict == ITEST_LOGIC_FAIL,
	      "the other end failing fails the logical case (got %u)",
	      latest(G_BETA)->verdict);
	CHECK(latest(G_BETA)->suite != NULL &&
		      strcmp(latest(G_BETA)->suite, "beta_t") == 0,
	      "the failing suite must be named (got %s)",
	      (latest(G_BETA)->suite != NULL) ? latest(G_BETA)->suite : "-");

	itest_logic_begin(1012);
	itest_logic_note_case(id_of_suite("beta"), ITEST_RES_PASS,
			      ITEST_RES_R_NONE);
	itest_logic_note_case(id_of_suite("beta_t"), ITEST_RES_PASS,
			      ITEST_RES_R_NONE);
	itest_logic_note_remote(G_BETA, false, ITEST_LOGIC_R_TRANSPORT);
	itest_logic_freeze();
	CHECK(latest(G_BETA)->verdict == ITEST_LOGIC_INCOMPLETE,
	      "an incomplete transport must not read as PASS (got %u)",
	      latest(G_BETA)->verdict);
	CHECK(latest(G_BETA)->reason == ITEST_LOGIC_R_TRANSPORT,
	      "the reason must be the transport (got 0x%x)",
	      (unsigned)latest(G_BETA)->reason);

	printf("[5] remote-only: NOT RUN / PASS / INCOMPLETE\n");
	/* 没跑过。 */
	itest_logic_begin(1020);
	itest_logic_freeze();
	CHECK(latest(G_GAMMA)->verdict == ITEST_LOGIC_NOT_RUN,
	      "a group with no result is NOT RUN (got %u)",
	      latest(G_GAMMA)->verdict);

	/* 跑过且到齐。 */
	note(1021, id_of_suite("gamma_svc"), ITEST_RES_PASS);
	CHECK(latest(G_GAMMA)->verdict == ITEST_LOGIC_PASS,
	      "a cpu2-only group can be PASS (got %u)",
	      latest(G_GAMMA)->verdict);

	/* 跑了，但结果没到齐：仍是 INCOMPLETE，不能保留上一轮 PASS。 */
	itest_logic_begin(1022);
	itest_logic_note_suite_started("gamma_svc");
	itest_logic_note_case(id_of_suite("gamma_svc"), ITEST_RES_PASS,
			      ITEST_RES_R_NONE);
	itest_logic_note_remote(G_GAMMA, false, ITEST_LOGIC_R_TRANSPORT);
	itest_logic_freeze();
	CHECK(latest(G_GAMMA)->verdict == ITEST_LOGIC_INCOMPLETE,
	      "a started cpu2 group with a broken transport is INCOMPLETE "
	      "(got %u)", latest(G_GAMMA)->verdict);

	/* 启动了却一条结果都没回来：缺片。 */
	itest_logic_begin(1023);
	itest_logic_note_suite_started("delta_peer");
	itest_logic_freeze();
	CHECK(latest(G_DELTA)->verdict == ITEST_LOGIC_INCOMPLETE,
	      "a started but silent group is INCOMPLETE (got %u)",
	      latest(G_DELTA)->verdict);
	CHECK(latest(G_DELTA)->reason == ITEST_LOGIC_R_MISSING,
	      "the reason must be the missing result (got 0x%x)",
	      (unsigned)latest(G_DELTA)->reason);

	/* SKIP / NOT_RUN 也不是通过。 */
	note(1024, id_of_suite("delta_peer"), ITEST_RES_SKIP);
	CHECK(latest(G_DELTA)->verdict == ITEST_LOGIC_INCOMPLETE,
	      "SKIP is INCOMPLETE (got %u)", latest(G_DELTA)->verdict);
	CHECK(latest(G_DELTA)->reason == ITEST_RES_R_SKIPPED,
	      "the reason must be skipped (got 0x%x)",
	      (unsigned)latest(G_DELTA)->reason);

	printf("[6] a case id that is not in the catalog touches nothing\n");
	itest_logic_begin(1030);
	itest_logic_note_case(0xdeadbeefu, ITEST_RES_FAIL, ITEST_RES_R_ASSERT);
	itest_logic_freeze();
	CHECK(itest_logic_run_verdict() == ITEST_LOGIC_NOT_RUN,
	      "an unknown case id must not create a result");
	for (uint16_t g = 0; g < itest_logic_group_count(); g++) {
		CHECK(latest(g)->verdict != ITEST_LOGIC_PASS ||
			      g == (uint16_t)G_ALPHA,
		      "group %s must not become PASS from an unknown id",
		      G(g)->label);
	}

	printf("[7] summary keeps only the latest verdict per group\n");
	host_log_reset();
	itest_logic_print_summary();
	CHECK(rows_in_log() == 6,
	      "six rows no matter how many runs happened (saw %d)",
	      rows_in_log());
	CHECK(row_is("alpha", "PASS") && row_is("beta", "INCOMPLETE") &&
		      row_is("gamma", "INCOMPLETE") &&
		      row_is("delta", "INCOMPLETE") &&
		      row_is("mr", "NOT RUN") && row_is("pkg", "NOT RUN"),
	      "each row is its group's own latest verdict");
	CHECK(!host_log_has("earlier run") && !host_log_has("not-in-this-run") &&
		      !host_log_has("never run") && !host_log_has("history"),
	      "no history wording in the summary");

	if (fails != 0) {
		printf("\n--- log of the last scenario ---\n");
		host_log_dump();
	}
	printf("%s: %d failure(s)\n", fails == 0 ? "PASS" : "FAIL", fails);
	return fails == 0 ? 0 : 1;
}
