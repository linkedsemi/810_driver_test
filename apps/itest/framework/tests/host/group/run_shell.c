/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归：Shell 路由（`itest run <name>` 走向哪里、走完之后 summary 记什么）。
 *
 * 跑的是固件真代码 core/itest_shell.c（主机薄包装见文件末尾的 ITEST_HOST_TEST
 * 段）+ core/itest_run.c + core/itest_logic.c，配上 fixtures/driver 那份真实形状
 * 的 catalog。钉住的是“父组 = 唯一执行单元”之后的契约：
 *   A. 公共命令面只有 list / run / summary —— 没有 diag，也没有常规/诊断两套
 *      输出；
 *   B. 名字只做**精确**比较：未登记名、尾随字符、前缀、单 case 名、成员套件名
 *      都由 CPU1 直接给 NOT AVAILABLE —— **零发送**（一帧都不发）；
 *   C. selection 关闭的名字给 NOT ENABLED，同样不碰；
 *   D. 命中父组就走同一条运行器生命周期：run_id → HELLO → START_GROUP（线上
 *      只有父组的 16 位 selector，名字不上线）→ 结果流 → 逐 case →
 *      note_remote → freeze；
 *   E. remote-only 的三态（PASS / FAIL / INCOMPLETE）都覆盖该组的最近一次
 *      整组快照；运输不完整一律不得 PASS；
 *   F. 本核有端点的父组在本核跑，绝不开对核会话；
 *   G. summary 每个父组一行（判定 + PASS 数/逻辑 case 总数），只展开全部
 *      FAIL / INCOMPLETE 的逻辑 case 及必需端点状态；
 *   H. 输出里既没有历史措辞（earlier run / not-in-this-run / never run），
 *      也没有运输字段（rc= / status= / suites= / lost= / diag）。
 *
 * 断言全部打在可观测面上：对核会话计数（host_peer_starts / host_rsync_calls）、
 * START_GROUP 的 selector/flags、期待集规模（host_expect_count）、逻辑快照
 * （itest_logic_latest）与日志行。本文件不写死任何套件名或 case_id：主体从
 * catalog 的 mask/class 列筛出来，case_id 也从同一张表里读。
 */
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "group_rt.h"
#include "itest_gate.h"
#include "itest_logic.h"
#include "itest_run.h"

/* core/itest_shell.c 末尾的 ITEST_HOST_TEST 薄包装。 */
int itest_shell_host_run(const char *name);
int itest_shell_host_cmd_count(void);
const char *itest_shell_host_cmd_name(int idx);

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

/* 历史展示已经在任务 66 里整体删掉：任何一条回来都是回归。 */
#define CHECK_NO_HISTORY(where)                                                \
	CHECK(!host_log_has("earlier run") &&                                  \
		      !host_log_has("not-in-this-run") &&                      \
		      !host_log_has("never run") && !host_log_has("run #"),    \
	      "%s: history wording came back", where)

/* 运输细节只用于内部判定 INCOMPLETE，不作为 Shell 字段输出。 */
#define CHECK_NO_DIAG(where)                                                   \
	CHECK(!host_log_has("diag") && !host_log_has("rc=") &&                 \
		      !host_log_has("status=") && !host_log_has("suites=") &&  \
		      !host_log_has("lost="),                                  \
	      "%s: transport / diagnostic fields leaked into the output",      \
	      where)

static const char *const i3c_tests[] = {
	"t01", "t02", "t03", "t04", "t05", "t06", "t07", "t08", "t09", "t10",
	"t11", "t12", "t13", "t14", "t15", "t16", "t17", "t18", "t19", "t20",
	"t21", "t22", "t23", "t24", "t25", "t26", "t27", "t28", "t29", "t30",
	"t31", "t32", "t33", "t34",
};

/* 本核镜像里真实注册的套件：i3c 父组的 controller（34 条协议 test-id）与
 * trng 父组的两条单用例套件。父组才是选择器 —— trng1 / trng0 只是成员套件，
 * 既不能单独 `itest run`，也不是 summary 的一行。对核那些套件不在本镜像里，
 * 这正是路由要处理的形状。 */
static const struct host_suite_def driver_suites[] = {
	{ "i3c", 34, i3c_tests },
	{ "trng1", 1, NULL },
	{ "trng0", 1, NULL },
};

/* selection.json 明确关闭的名字（catalog 的 OFF 列，不写死任何一条）。 */
static const char *const off_names[] = {
#define OFF_ROW(n) n,
	ITEST_CATALOG_OFF(OFF_ROW)
#undef OFF_ROW
};

#define OFF_N (sizeof(off_names) / sizeof(off_names[0]))

/* ------------------------------------------------------- catalog 查询 */

static int gidx(const char *label)
{
	for (uint16_t i = 0; i < itest_logic_group_count(); i++) {
		if (strcmp(itest_logic_group(i)->label, label) == 0) {
			return (int)i;
		}
	}
	printf("fixture: no logical test '%s'\n", label);
	fails++;
	return 0;
}

static uint8_t verdict_of(const char *label)
{
	return itest_logic_latest((uint16_t)gidx(label))->verdict;
}

static uint8_t mask_of(const char *label)
{
	return itest_logic_latest((uint16_t)gidx(label))->mask;
}

/* 该 group 里对核的、可独立启动（非 dispatch）的 case 数。 */
static unsigned peer_cases_of(uint16_t g, bool startable_only)
{
	unsigned n = 0;

	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		const struct itest_case *c = itest_logic_case(i);

		if (c->group != g || c->cpu != ITEST_CAT_CPU2) {
			continue;
		}
		if (startable_only && (c->flags & ITEST_CAT_DISPATCH) != 0u) {
			continue;
		}
		n++;
	}
	return n;
}

/* 该 group 第 nth 条可独立启动的对核 case_id。 */
static uint32_t peer_case_id(uint16_t g, unsigned nth)
{
	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		const struct itest_case *c = itest_logic_case(i);

		if (c->group != g || c->cpu != ITEST_CAT_CPU2 ||
		    (c->flags & ITEST_CAT_DISPATCH) != 0u) {
			continue;
		}
		if (nth == 0u) {
			return c->id;
		}
		nth--;
	}
	return 0u;
}

static const char *row_of(const char *label)
{
	char needle[64];

	/* 父组行：判定 + 分数 + 端点状态都在这一行（%-26s 与 printk 对齐）。 */
	snprintf(needle, sizeof(needle), "[itest]   %-26s", label);
	return host_log_find_last(needle);
}

static bool row_is(const char *label, const char *token)
{
	const char *row = row_of(label);

	return row != NULL && strstr(row, token) != NULL;
}

static const char *row_text(const char *label)
{
	const char *row = row_of(label);

	return (row != NULL) ? row : "(none)";
}

/* 展开行：只有 FAIL / INCOMPLETE 的逻辑 case 才有，比父组行多缩进两格。 */
static const char *logical_row_of(const char *key)
{
	char needle[96];

	if (key == NULL) {
		return NULL;
	}
	snprintf(needle, sizeof(needle), "[itest]     %-24s", key);
	return host_log_find_last(needle);
}

static bool logical_row_has(const char *key, const char *token)
{
	const char *row = logical_row_of(key);

	return row != NULL && strstr(row, token) != NULL;
}

/* 父组行 = 3 个空格缩进，展开行 = 5 个；两者相减才是“每个父组一行”。 */
static int rows_in_log(void)
{
	return host_log_count_of("[itest]   ") -
	       host_log_count_of("[itest]     ");
}

/* 父组的稳定 16 位 selector（START_GROUP 线格式里唯一的选择字段）。 */
static unsigned sel_of(const char *label)
{
	int idx = itest_logic_parent_of_group((uint16_t)gidx(label));

	return (idx >= 0) ?
		       (unsigned)itest_logic_parent((uint16_t)idx)->selector :
		       0u;
}

/* 该 group 第 nth 条可独立启动的对核 case 所归属的逻辑 case 键。 */
static const char *peer_case_key(uint16_t g, unsigned nth)
{
	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		const struct itest_case *c = itest_logic_case(i);

		if (c->group != g || c->cpu != ITEST_CAT_CPU2 ||
		    (c->flags & ITEST_CAT_DISPATCH) != 0u) {
			continue;
		}
		if (nth == 0u) {
			return c->key;
		}
		nth--;
	}
	return NULL;
}

/* 注入恢复成“全 PASS、全送达、会话能开”。 */
static void peer_clean(void)
{
	host_set_feed_mode(HOST_FEED_PASS);
	host_set_feed_fail_case(0u);
	host_set_feed_crc_corrupt(false);
	host_set_finish_rc(0);
	host_set_rsync_hello_rc(0);
	host_set_rsync_start_rc(0);
}

/* 四种“运输不完整”：两种在结果流里，两种在会话建立阶段。 */
static void feed_missing(void)
{
	host_set_feed_mode(HOST_FEED_MISSING);
}

static void feed_crc(void)
{
	host_set_feed_crc_corrupt(true);
}

static void feed_hello_timeout(void)
{
	host_set_rsync_hello_rc(-ETIMEDOUT);
}

static void feed_start_refused(void)
{
	host_set_rsync_start_rc(-ETIMEDOUT);
}

int main(void)
{
	const char *remote = NULL;
	uint16_t rg = 0u;
	char needle[128];
	unsigned expect_cases;
	uint32_t rid;

	host_ztest_install(driver_suites, 3);
	/* 身份不再经线传输用例数：HELLO 只比协议版本 / 装配摘要 / 配对 id /
	 * run_id 回显，期待集一律由本地 catalog 遍历得出。 */
	peer_clean();

	/* --- A. 公共命令面只有 list / run / summary ---------------------- */
	printf("[1] the public command surface is list / run / summary\n");
	{
		static const char *const want[] = { "list", "run", "summary" };

		CHECK(itest_shell_host_cmd_count() == 3,
		      "the itest command set must have exactly 3 entries, saw %d",
		      itest_shell_host_cmd_count());
		for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
			const char *name = itest_shell_host_cmd_name((int)i);

			CHECK(name != NULL && strcmp(name, want[i]) == 0,
			      "command #%u must be '%s', saw '%s'", (unsigned)i,
			      want[i], (name != NULL) ? name : "(none)");
		}
		for (int i = 0; i < itest_shell_host_cmd_count(); i++) {
			const char *name = itest_shell_host_cmd_name(i);

			CHECK(name == NULL || strcmp(name, "diag") != 0,
			      "there must be no diag command");
		}
	}

	/* --- B. 未登记的名字：一条 NOT AVAILABLE，不碰对核会话 ----------- */
	printf("[2] an unregistered name is answered by cpu1 alone\n");
	host_log_reset();
	{
		int calls = host_rsync_calls();
		int starts = host_peer_starts();
		int rc = itest_shell_host_run("nope");

		CHECK(rc == -ENOENT, "run nope -> %d (expected -ENOENT)", rc);
		CHECK(host_log_count_of("nope") == 1,
		      "exactly one conclusion line may name it (saw %d)",
		      host_log_count_of("nope"));
		CHECK(host_log_has("NOT AVAILABLE (not a parent selection_id"),
		      "the conclusion must say it is not a selection_id");
		CHECK(host_rsync_calls() == calls && host_peer_starts() == starts,
		      "an unknown name must not open a peer session");
	}

	/* 名字只做精确比较：尾随字符/制表符、前缀、单 case 名、成员套件名都
	 * 不是选择器，而且必须在任何帧发出去之前被拒 —— 零发送。 */
	{
		static const char *const near[] = {
			"i3c ",    /* 尾随空格 */
			"i3c\t",   /* 尾随制表符 */
			"i3cX",    /* 尾随字符 */
			"i3c]",    /* 非法尾右方括号 */
			"i3c/t01", /* 单 case 名 */
			"i3",      /* 前缀 */
			"trng1",   /* 父组的成员套件 */
		};

		for (size_t i = 0; i < sizeof(near) / sizeof(near[0]); i++) {
			int calls = host_rsync_calls();
			int starts = host_peer_starts();
			int rc;

			host_log_reset();
			rc = itest_shell_host_run(near[i]);
			CHECK(rc == -ENOENT,
			      "'%s' -> %d (expected -ENOENT: not a selection_id)",
			      near[i], rc);
			CHECK(host_log_count_of("NOT AVAILABLE") == 1,
			      "'%s' must produce exactly one conclusion (saw %d)",
			      near[i], host_log_count_of("NOT AVAILABLE"));
			CHECK(host_rsync_calls() == calls &&
				      host_peer_starts() == starts,
			      "'%s' must not reach the peer (%d/%d -> %d/%d)",
			      near[i], calls, starts, host_rsync_calls(),
			      host_peer_starts());
		}
	}
	CHECK_NO_HISTORY("unknown name");
	CHECK_NO_DIAG("unknown name");

	/* --- C. selection 关闭的名字：一条 NOT ENABLED，不碰会话 --------- */
	printf("[3] every name turned off in the selection is NOT ENABLED\n");
	for (size_t i = 0; i < OFF_N; i++) {
		int calls = host_rsync_calls();
		int rc;

		host_log_reset();
		rc = itest_shell_host_run(off_names[i]);
		CHECK(rc == -ENOENT, "run %s -> %d (expected -ENOENT)",
		      off_names[i], rc);
		CHECK(host_log_count_of(off_names[i]) == 1,
		      "exactly one conclusion line may name %s (saw %d)",
		      off_names[i], host_log_count_of(off_names[i]));
		CHECK(host_log_has("NOT ENABLED"), "%s must read NOT ENABLED",
		      off_names[i]);
		CHECK(host_rsync_calls() == calls,
		      "a disabled name must not open a peer session (%d -> %d)",
		      calls, host_rsync_calls());
	}
	CHECK_NO_DIAG("disabled names");

	/* --- D. 选一条“只在对核、可独立启动”的名字 ----------------------- */
	printf("[4] pick the remote-only subject from the catalog mask\n");
	for (uint16_t g = 0; g < itest_logic_group_count(); g++) {
		const char *label = itest_logic_group(g)->label;

		if (itest_logic_group_mask(g) != ITEST_CAT_CPU2) {
			continue;
		}
		if (itest_logic_name_state(label) != ITEST_NAME_REMOTE) {
			continue;
		}
		if (itest_run_local_matches(label)) {
			continue;
		}
		if (peer_cases_of(g, true) == 0u) {
			continue;
		}
		remote = label;
		rg = g;
		break;
	}
	CHECK(remote != NULL,
	      "the fixture must declare a cpu2-only, startable logical test");
	if (remote == NULL) {
		return 1;
	}
	expect_cases = peer_cases_of(rg, true);
	printf("    subject: %s (selector 0x%04x, %u endpoint(s), %u logical "
	       "case(s))\n", remote, sel_of(remote), expect_cases,
	       (unsigned)itest_logic_logical_count_of_group(rg));
	CHECK(mask_of(remote) == 0u || mask_of(remote) == ITEST_CAT_CPU2,
	      "before its first run the subject has no mask of its own");

	/* --- E. 只有对核有端点：走同一个运行器，生命周期齐全 ------------- */
	printf("[5] a cpu2-only name runs through the full lifecycle\n");
	{
		uint32_t rid0 = itest_logic_run_id();
		int starts = host_peer_starts();
		int ran = host_ran_count();
		int rc;

		host_log_reset();
		rc = itest_shell_host_run(remote);
		CHECK(rc == ITEST_RUN_PASS, "run %s -> %d (expected PASS)", remote,
		      rc);
		/* 恰好一次 START_GROUP：旧的一次性转发路径根本不发这个。 */
		CHECK(host_peer_starts() == starts + 1,
		      "the peer batch must be started exactly once (%d -> %d)",
		      starts, host_peer_starts());
		/* flags=0：对核真的要跑这个组，只建批次的 NO_RUN 会让它一条结果
		 * 都不报。 */
		CHECK(host_start_flags() == 0u,
		      "START_GROUP must let cpu2 run the group itself (flags=0), "
		      "got 0x%x", host_start_flags());
		/* 线格式里只有一个选择字段：父组的稳定 16 位 selector（名字不
		 * 上线）。 */
		CHECK(host_start_selector() == sel_of(remote),
		      "START_GROUP must carry the parent selector 0x%04x, got "
		      "0x%04x", sel_of(remote), host_start_selector());
		/* 期待集来自同一张 catalog，规模就是这个组的对核 case 数。 */
		CHECK(host_expect_count() == expect_cases,
		      "expect set has %u entries (expected %u)",
		      host_expect_count(), expect_cases);
		CHECK(host_expect_dispatch() == 0u,
		      "a remote-only single must have no target entries (got %u)",
		      host_expect_dispatch());
		CHECK(host_ran_count() == ran,
		      "nothing may run on this core for a cpu2-only name");
		snprintf(needle, sizeof(needle), "===== cpu2 %s: PASS =====",
			 remote);
		CHECK(host_log_has(needle),
		      "the conclusion line must name the core and the verdict");
		/* run_id 必须真的往前走了（旧路径跑完还是 0）。 */
		rid = itest_logic_run_id();
		CHECK(rid != 0u && rid != rid0,
		      "the run id must advance (%u -> %u)", rid0, rid);
		CHECK(verdict_of(remote) == ITEST_LOGIC_PASS,
		      "the logical test must freeze as PASS (got %u)",
		      verdict_of(remote));
		CHECK(mask_of(remote) == ITEST_CAT_CPU2,
		      "the frozen row keeps the catalog's endpoint mask (got %u)",
		      mask_of(remote));
	}
	CHECK_NO_DIAG("remote-only PASS");
	CHECK_NO_HISTORY("remote-only PASS");

	/* --- F. summary / list 读的是同一张表 ---------------------------- */
	printf("[6] summary and list read the same catalog\n");
	host_log_reset();
	itest_run_summary();
	CHECK(host_log_has("summary: pass=1 fail=0 incomplete=0 not run=7"),
	      "the header must count this one result and the 7 untouched rows");
	CHECK(row_is(remote, "PASS") && row_is(remote, "2/2"),
	      "the row must read PASS with the logical score, got: %s",
	      row_text(remote));
	CHECK(rows_in_log() == (int)itest_logic_group_count(),
	      "summary must print one row per parent group (saw %d)",
	      rows_in_log());
	CHECK(row_is("emmc", "NOT RUN"),
	      "a never-run parent must read NOT RUN, got: %s",
	      row_text("emmc"));
	CHECK_NO_HISTORY("summary after first run");
	CHECK_NO_DIAG("summary after first run");

	host_log_reset();
	itest_run_list();
	CHECK(row_is(remote, "cpu2"),
	      "list must show the catalog mask, got: %s", row_text(remote));
	CHECK(!row_is(remote, "[protocol key]"),
	      "a single-endpoint group has no protocol key, got: %s",
	      row_text(remote));
	CHECK(rows_in_log() == (int)itest_logic_group_count(),
	      "list must print one row per parent group (saw %d)",
	      rows_in_log());
	CHECK_NO_DIAG("list");

	/* --- G. PASS -> FAIL：同一名字，对核报一条断言失败 ---------------- */
	printf("[7] PASS -> FAIL on the same remote-only name\n");
	host_set_feed_fail_case(peer_case_id(rg, 0u));
	host_log_reset();
	{
		int rc = itest_shell_host_run(remote);

		CHECK(rc == ITEST_RUN_FAIL, "run %s -> %d (expected FAIL)",
		      remote, rc);
	}
	snprintf(needle, sizeof(needle), "===== cpu2 %s: FAIL =====", remote);
	CHECK(host_log_has(needle), "the verdict line must read FAIL");
	CHECK(verdict_of(remote) == ITEST_LOGIC_FAIL,
	      "the snapshot must flip to FAIL (got %u)", verdict_of(remote));
	/* 远端单项不会自动打 summary，这里显式拉一次，看它记了什么。 */
	host_log_reset();
	itest_run_summary();
	CHECK(row_is(remote, "FAIL") && row_is(remote, "1/2") &&
		      row_is(remote, "cpu2=fail"),
	      "the parent row carries the score and the endpoint state, got: "
	      "%s", row_text(remote));
	CHECK(logical_row_has(peer_case_key(rg, 0u), "reason=assertion failed"),
	      "only the failing logical case is expanded, got: %s",
	      (logical_row_of(peer_case_key(rg, 0u)) != NULL) ?
		      logical_row_of(peer_case_key(rg, 0u)) : "(none)");
	CHECK(logical_row_of(peer_case_key(rg, 1u)) == NULL,
	      "a PASS logical case must not be expanded");
	CHECK_NO_DIAG("remote-only FAIL");

	/* --- H. FAIL -> PASS：注入撤掉后必须回到 PASS -------------------- */
	printf("[8] FAIL -> PASS once the peer reports clean results\n");
	peer_clean();
	host_log_reset();
	{
		int rc = itest_shell_host_run(remote);

		CHECK(rc == ITEST_RUN_PASS, "run %s -> %d (expected PASS)",
		      remote, rc);
	}
	CHECK(verdict_of(remote) == ITEST_LOGIC_PASS,
	      "the snapshot must flip back to PASS (got %u)",
	      verdict_of(remote));
	host_log_reset();
	itest_run_summary();
	CHECK(row_is(remote, "PASS"),
	      "the summary must show the fresh PASS, got: %s",
	      row_text(remote));

	/* --- I. 运输不完整：一条都不能 PASS，而且必须覆盖旧 PASS -------- */
	printf("[9] incomplete transport must never read as PASS\n");
	{
		struct {
			const char *what;
			void (*inject)(void);
		} breaks[] = {
			{ "missing", feed_missing },
			{ "crc", feed_crc },
			{ "hello-timeout", feed_hello_timeout },
			{ "start-refused", feed_start_refused },
		};

		for (size_t i = 0; i < sizeof(breaks) / sizeof(breaks[0]); i++) {
			int rc;

			peer_clean();
			breaks[i].inject();
			host_log_reset();
			rc = itest_shell_host_run(remote);
			CHECK(rc == ITEST_RUN_INCOMPLETE,
			      "%s: run %s -> %d (expected INCOMPLETE)",
			      breaks[i].what, remote, rc);
			/* 这一条是关键：上一轮是 PASS，这一轮什么都没收到，快照
			 * 必须被覆盖成 INCOMPLETE —— 不是保留 PASS。 */
			CHECK(verdict_of(remote) == ITEST_LOGIC_INCOMPLETE,
			      "%s: the snapshot must be INCOMPLETE, not the old "
			      "PASS (got %u)", breaks[i].what,
			      verdict_of(remote));
			snprintf(needle, sizeof(needle),
				 "===== cpu2 %s: INCOMPLETE =====", remote);
			CHECK(host_log_has(needle),
			      "%s: the verdict line must read INCOMPLETE",
			      breaks[i].what);
			CHECK(host_log_has("cpu2 results are incomplete -> this "
					   "run cannot report PASS"),
			      "%s: the plain-words reason must be there",
			      breaks[i].what);
			CHECK_NO_DIAG(breaks[i].what);
			CHECK_NO_HISTORY(breaks[i].what);
		}
	}
	/* 缺片 / 坏帧的首要原因要能区分开。 */
	peer_clean();
	feed_missing();
	host_log_reset();
	{
		int rc = itest_shell_host_run(remote);

		CHECK(rc == ITEST_RUN_INCOMPLETE, "missing feed -> INCOMPLETE");
		host_log_reset();
		itest_run_summary();
		/* 缺片落在逻辑 case 的展开行上：父组行只给分数与端点状态。一格
		 * 缺片会让整批不可信，所以两条逻辑 case 都不是 PASS。 */
		CHECK(row_is(remote, "INCOMPLETE") && row_is(remote, "0/2") &&
			      row_is(remote, "cpu2=missing"),
		      "a short stream scores 0/2 with cpu2=missing, got: %s",
		      row_text(remote));
		CHECK(logical_row_has(peer_case_key(rg, 1u),
				      "reason=missing result"),
		      "the missing logical case must say missing result, got: %s",
		      (logical_row_of(peer_case_key(rg, 1u)) != NULL) ?
			      logical_row_of(peer_case_key(rg, 1u)) : "(none)");
		CHECK(!host_log_has("reason=cpu2 result transport incomplete"),
		      "a short but intact stream is a missing result, not a "
		      "transport failure");
	}
	peer_clean();
	feed_crc();
	host_log_reset();
	{
		int rc = itest_shell_host_run(remote);

		CHECK(rc == ITEST_RUN_INCOMPLETE, "crc feed -> INCOMPLETE");
		host_log_reset();
		itest_run_summary();
		CHECK(row_is(remote, "INCOMPLETE") && row_is(remote, "0/2") &&
			      row_is(remote, "cpu2=missing"),
		      "a corrupt stream delivers nothing, got: %s",
		      row_text(remote));
		CHECK(logical_row_has(peer_case_key(rg, 0u),
				      "reason=cpu2 result transport incomplete") &&
			      logical_row_has(peer_case_key(rg, 1u),
				      "reason=cpu2 result transport incomplete"),
		      "every logical case of the batch must read transport, got: "
		      "%s", (logical_row_of(peer_case_key(rg, 0u)) != NULL) ?
			      logical_row_of(peer_case_key(rg, 0u)) : "(none)");
		CHECK(!host_log_has("reason=missing result"),
		      "a corrupt stream is a transport failure, not a missing "
		      "result");
	}

	/* --- J. 本核有端点：在本核跑，不开对核会话 ---------------------- */
	printf("[10] a name owned by this core runs here\n");
	{
		int starts = host_peer_starts();
		int ran_before = host_ran_times("trng1");
		int rc;

		host_log_reset();
		/* 父组名才是选择器：trng 组内两条单用例套件一起跑。 */
		rc = itest_shell_host_run("trng");
		CHECK(rc == ITEST_RUN_PASS, "run trng -> %d (expected PASS)", rc);
		CHECK(host_ran_times("trng1") == ran_before + 1,
		      "trng1 must run on this core (it is a member of trng)");
		CHECK(host_peer_starts() == starts,
		      "a local parent group must not start a peer batch "
		      "(%d -> %d)", starts, host_peer_starts());
		CHECK(verdict_of("trng") == ITEST_LOGIC_PASS,
		      "the trng parent must freeze as PASS (got %u)",
		      verdict_of("trng"));
	}
	CHECK_NO_DIAG("local name");

	/* --- K. 收尾的 summary：行数、计数、无历史标注 ------------------ */
	printf("[11] the summary is one row per group and nothing else\n");
	peer_clean();
	host_log_reset();
	(void)itest_shell_host_run(remote);
	CHECK(verdict_of(remote) == ITEST_LOGIC_PASS,
	      "the subject must be back to PASS before the final recap");
	host_log_reset();
	itest_run_summary();
	{
		unsigned pass = 0, fail = 0, inc = 0, notrun = 0;

		for (uint16_t g = 0; g < itest_logic_group_count(); g++) {
			switch (itest_logic_latest(g)->verdict) {
			case ITEST_LOGIC_PASS:
				pass++;
				break;
			case ITEST_LOGIC_FAIL:
				fail++;
				break;
			case ITEST_LOGIC_INCOMPLETE:
				inc++;
				break;
			default:
				notrun++;
				break;
			}
		}
		snprintf(needle, sizeof(needle),
			 "summary: pass=%u fail=%u incomplete=%u not run=%u",
			 pass, fail, inc, notrun);
		CHECK(host_log_has(needle),
		      "the header must be the tally of the same snapshots (%s)",
		      needle);
	}
	CHECK(rows_in_log() == (int)itest_logic_group_count(),
	      "summary must print one row per parent group (saw %d)",
	      rows_in_log());
	CHECK(row_is(remote, "PASS") && row_is("trng", "PASS"),
	      "the two parents run in this session keep their latest result");
	CHECK_NO_HISTORY("final summary");
	CHECK_NO_DIAG("final summary");

	/* --- L. 无参数：只跑本核，不碰对核 ------------------------------ */
	printf("[12] `itest run` (no argument) stays on this core\n");
	{
		int starts = host_peer_starts();
		int ran = host_ran_count();
		int rc;

		host_log_reset();
		rc = itest_shell_host_run(NULL);
		CHECK(host_peer_starts() == starts,
		      "the local batch must not start a peer batch (%d -> %d)",
		      starts, host_peer_starts());
		CHECK(host_ran_count() > ran, "the local batch must run suites");
		/* 双端组的对核那一半本轮没跑：逻辑 case 不得是 PASS。 */
		CHECK(rc == ITEST_RUN_INCOMPLETE,
		      "a paired group with an unrun peer side cannot be PASS "
		      "(got %d)", rc);
		CHECK(host_log_has("===== batch done -> INCOMPLETE ====="),
		      "the batch must close with its own verdict");
		/* i3c 是双端父组：本批只跑了 cpu1 那一半，它的逻辑 case 不得
		 * 是 PASS，也不得被上一轮的结论顶替。 */
		CHECK(verdict_of("i3c") == ITEST_LOGIC_INCOMPLETE,
		      "the i3c parent must not stay PASS when cpu2 did not report "
		      "(got %u)", verdict_of("i3c"));
	}
	CHECK_NO_DIAG("local batch");
	CHECK_NO_HISTORY("local batch");

	if (fails != 0) {
		printf("\n--- log of the last scenario ---\n");
		host_log_dump();
	}
	printf("%s: %d failure(s)\n", fails == 0 ? "PASS" : "FAIL", fails);
	return fails == 0 ? 0 : 1;
}
