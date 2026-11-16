/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Safe group runner. See itest_run.h for the class rules.
 */
#include "itest_casecap.h"
#include "itest_gate.h"
#include "itest_logic.h"
#include "itest_peer.h"
#include "itest_run.h"
#include "itest_rsync.h"
#include "itest_watchdog.h"

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <zephyr/ztest_test.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

/* ztest_shell.c 的全局用例筛选状态。ztest.c 自己也是用 extern 声明访问它
 * （没有公开头文件），这里沿用同一内部接口，不做内核改动。
 *
 * 为什么必须清：`ztest run-testsuite <suite> <case>` / `run-testcase` 会把
 * 筛选串存进 test_args，而 itest 正好在**同一个 shell 线程**里调
 * z_ztest_run_test_suite()。残留筛选会让本轮选中 0 个用例，而 ztest 对 0 个
 * 用例返回成功 —— 屏幕上于是出现一条完全虚构的 PASS。
 *
 * 只有 CONFIG_ZTEST_SHELL=y 的镜像才编入 ztest_shell.c（本工程的 cpu1）；
 * cpu2 有原生 UART5 Shell 但 ZTEST_SHELL=n，ztest_shell.c 也不编入，它的
 * z_ztest_should_test_run() 恒为真，也就无状态可清。 */
#if defined(CONFIG_ZTEST_SHELL)
void ztest_reset_test_args(void);
#define ITEST_ZTEST_CLEAR_ARGS() ztest_reset_test_args()
#else
#define ITEST_ZTEST_CLEAR_ARGS() do { } while (0)
#endif

/* 父组与套件归属都只来自 catalog：group 行的 label（selection_id）才是
 * `itest run <selection_id>` 唯一接受的选择器，command/suites/budget_ms 只是
 * 它的成员声明；case 行的 cpu/klass/flags 才是路由与分类。本文件不再持有
 * 命令表或第二份 case 表。 */

/* Every line this runner prints is tagged with the core that produced it.
 * Nothing is mirrored to the other core: this line only ever appears on the
 * UART of the core that ran the suite. */
#if defined(ITEST_PEER_SECONDARY)
#define RUN_TAG "[itest-cpu2] "
#else
#define RUN_TAG "[itest] "
#endif

/* -------------------------------------------------- 唯一权威表：catalog（生成器产出）
 *
 * group / case / 端点 mask 全部来自 itest_logic 暴露的同一份 catalog
 * （生成器产出的 itest_catalog.h），本文件不持有第二份 case 表。
 * case_id 在生成期算好（规范身份串的 FNV-1a，不用链接序号）；cpu1 用它
 * 算“本批应该收到哪些对核用例”，两边靠 HELLO 的装配摘要 + 用例数对齐。
 */

#if defined(ITEST_PEER_SECONDARY)
#define SELF_MASK ITEST_CAT_CPU2
#else
#define SELF_MASK ITEST_CAT_CPU1
#endif

/* Suites owned by the I3C dispatcher on the peer core.  They are PEER for
 * display (they do need the other core), but a batch must never start them:
 * each one is run by the dispatcher when the controller asks for it, and a
 * direct start would just sit there waiting for bus traffic until the
 * case-level watchdog fires.  The DISPATCH flag on the catalog row is the
 * only source of that fact -- no name list, no prefix guessing. */
static bool dispatcher_driven(const char *name)
{
	const struct itest_case *c = itest_logic_case_of_suite(name);

	return c != NULL && (c->flags & ITEST_CAT_DISPATCH) != 0u;
}

/* 分类只有一个来源：catalog 的 case 行（源头是 packs/<包>/suite.yaml 的
 * class: 与 dispatch:）。本文件不再按 perf_/emmc/flash/i3c/mbox/iopmp
 * 之类的名字或前缀猜分类 —— 新增一个包不需要改框架。 */
static enum itest_suite_class classify(const char *name)
{
	const struct itest_case *c;

	if (name == NULL) {
		return ITEST_SUITE_BLOCKED;
	}
	c = itest_logic_case_of_suite(name);
	if (c == NULL) {
		/* 没登记：不批量、不自动跑，只接受明确点名。 */
		return ITEST_SUITE_UNDECLARED;
	}
	/* 被动派发：由另核 controller 按总线 test-id 触发，本核不得直接启动。 */
	if ((c->flags & ITEST_CAT_DISPATCH) != 0u) {
		return ITEST_SUITE_PEER;
	}
	if (strcmp(c->klass, "safe") == 0) {
		return ITEST_SUITE_SAFE;
	}
	if (strcmp(c->klass, "peer") == 0) {
		return ITEST_SUITE_PEER;
	}
	if (strcmp(c->klass, "manual") == 0) {
		return ITEST_SUITE_MANUAL;
	}
	if (strcmp(c->klass, "destructive") == 0) {
		return ITEST_SUITE_DESTRUCTIVE;
	}
	if (strcmp(c->klass, "blocked") == 0) {
		return ITEST_SUITE_BLOCKED;
	}
	return ITEST_SUITE_UNDECLARED;
}

/* ------------------------------------------------------------ 唯一选择器
 *
 * 唯一可执行单元是 catalog 的**父组**（GROUPS 行，label == selection_id）。
 * 命令面只有三条：
 *   all              本核批量 + 驱动对核（按 klass 过滤：safe / peer）
 *   all-local        只跑本核（无参数的 `itest run`）
 *   <selection_id>   精确命中一个父组，组内**全部**逻辑 case 一起跑
 *
 * 名字只做精确比较（itest_logic_group_by_name）。这里曾经还有四条回退：
 * 包命令、包名、套件名前缀、单 case 名，于是同一条命令在 Shell 路由、本核
 * 循环、对核期待三处给出三个不同答案。父组成为唯一执行单元之后它们全部
 * 删除：尾随字符、前缀、单个套件名都是“不认识的名字”，由
 * selector_resolve() 标成未命中，调用方在**任何帧发出去之前**拒绝。
 *
 * “这个名字该不该跑”仍然只在一个地方判定：Shell 路由
 * （itest_run_local_matches）、本核执行（run_group_impl 的循环）、对核期待
 * （plan_peer / expect_build）全问同一组函数。
 */
enum itest_sel_kind {
	ITEST_SEL_BATCH_ALL,   /* all：本核批量 + 驱动对核 */
	ITEST_SEL_BATCH_LOCAL, /* all-local：只跑本核 */
	ITEST_SEL_PARENT,      /* 精确 selection_id：一个父组，整组跑 */
};

struct itest_selector {
	enum itest_sel_kind kind;
	const char *text; /* 用户输入（报错与日志用） */
	int parent;       /* PARENT：group 下标；-1 = 没有这个 selection_id */
};

/* 逐父组 `run all` 期间为 true。它把“父组选择”变成“父组里的批量类成员”：
 * 组内 manual/destructive 不启动、只打提示；safe/peer 照跑（组结论因此是
 * 部分覆盖的 INCOMPLETE）。单独 `itest run <id>` 时保持 false，整组全跑。 */
static bool run_all_mode;

static struct itest_selector selector_resolve(const char *group)
{
	const char *g = (group == NULL || group[0] == '\0') ? "all-local" : group;
	struct itest_selector sel = { ITEST_SEL_PARENT, g, -1 };

	if (strcmp(g, "all") == 0) {
		sel.kind = ITEST_SEL_BATCH_ALL;
		return sel;
	}
	if (strcmp(g, "all-local") == 0) {
		sel.kind = ITEST_SEL_BATCH_LOCAL;
		return sel;
	}
	sel.parent = itest_logic_group_by_name(g);
	return sel;
}

/* 选择器是否落到了真实的执行单元上。未命中的 PARENT 不是“空批量”，而是
 * 命令行错误：它必须在门禁/busy 判定**之前**被拒 —— 否则一次误敲会先拿到
 * 锁存提示（真正的原因被掩盖），或者更糟：被当成某个组发给对核。 */
static bool selector_resolved(const struct itest_selector *sel)
{
	return (sel->kind != ITEST_SEL_PARENT) || (sel->parent >= 0);
}

static bool selector_is_batch(const struct itest_selector *sel)
{
	return sel->kind == ITEST_SEL_BATCH_ALL ||
	       sel->kind == ITEST_SEL_BATCH_LOCAL;
}

/* 这个套件是否属于选择器点名的父组。只读 catalog 的两列（case 行的 group
 * 列），不认识任何套件名。 */
static bool suite_in_selection(const struct itest_selector *sel,
			       const char *suite)
{
	const struct itest_case *row;

	if (selector_is_batch(sel)) {
		return true; /* 批量：每个套件都在本次名单里 */
	}
	row = itest_logic_case_of_suite(suite);
	return row != NULL && (int)row->group == sel->parent;
}

/* 本核这个套件要不要跑。
 *   批量：safe / peer，且排除 dispatch（I3C target 只由 controller 按总线
 *         test-id 触发，直接启动只会一直等到 deadline）。
 *   父组：组内**全部**可启动的执行端 —— 这就是“整组跑完”；blocked 除外，
 *         它写的是 XIP 镜像所在的 flash，任何入口都不启动。 */
static bool selector_wants(const struct itest_selector *sel, const char *name)
{
	enum itest_suite_class c = classify(name);

	if (c == ITEST_SUITE_BLOCKED || dispatcher_driven(name)) {
		return false;
	}
	if (!selector_is_batch(sel)) {
		if (!suite_in_selection(sel, name)) {
			return false;
		}
		/* `run all` 是逐父组执行，但成员选择仍是“批量类”：
		 * manual / destructive 只提示、不启动；单独点名父组时才全跑。 */
		if (run_all_mode) {
			return c == ITEST_SUITE_SAFE || c == ITEST_SUITE_PEER;
		}
		return true;
	}
	return c == ITEST_SUITE_SAFE || c == ITEST_SUITE_PEER;
}

/* 单个套件的执行预算：catalog 里它所属**父组**的 budget_ms，再夹到
 * deadline 安全上界（见 itest_watchdog.h）。父组是 selection 面里唯一声明
 * 执行时长的行 —— 单套件 timeout 已经不在 catalog 里了。
 *
 * 取整组预算作为**上限**而不是按套件数摊分：摊分会让同组里一条慢套件把
 * 别的套件的预算算小，而真正要监督的是“一个套件不能超过整组预算”。 */
static uint32_t suite_budget_ms(const struct itest_selector *sel,
				const char *suite)
{
	int g = (sel->kind == ITEST_SEL_PARENT) ? sel->parent : -1;

	if (g < 0) {
		const struct itest_case *row = itest_logic_case_of_suite(suite);

		g = (row != NULL) ? (int)row->group : -1;
	}
	return itest_deadline_clamp((g >= 0) ?
			itest_logic_group_budget((uint16_t)g) : 0u);
}

/* 父组存在、本核也有它的执行端，但这些执行端**全是**被动派发（dispatch
 * 位）：整组由对核 controller 按总线 test-id 逐条触发，本核直启只会空等
 * 到 deadline。这与“本镜像没编这个包”是两件事 —— 旧文案把后者当成唯一
 * 解释，于是一个正常的受控父组被读成缺包。
 *
 * 0 条也不算：那是真的没有可启动的东西（缺包）。 */
static bool self_endpoints_all_dispatched(const struct itest_selector *sel)
{
	uint16_t n = 0;

	if (sel->kind != ITEST_SEL_PARENT) {
		return false;
	}
	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		const struct itest_case *c = itest_logic_case(i);

		if (c->cpu != SELF_MASK || (int)c->group != sel->parent) {
			continue;
		}
		if ((c->flags & ITEST_CAT_DISPATCH) == 0u) {
			return false; /* 有一条可直启的就不是“全被动” */
		}
		n++;
	}
	return n != 0u;
}

/* 以下两个只给对核会话用（无控制通道的镜像不开会话，也就不需要它们）。 */
#if defined(ITEST_HAS_PEER_CTRL)
/* 对核整组预算：catalog 父组 budget + 运输余量（itest_rsync.h 的唯一出口）。
 *
 * 单个父组就取它自己的 budget；批量把所有父组加起来 —— 那就是“这一批
 * 最多可能跑多久”的静态上界，不再是“all 就拍 300 s”的常数。 */
static uint32_t selection_budget_ms(const struct itest_selector *sel)
{
	uint32_t sum = 0;

	if (sel->kind == ITEST_SEL_PARENT) {
		sum = itest_logic_group_budget((uint16_t)sel->parent);
	} else {
		for (uint16_t g = 0; g < itest_logic_group_count(); g++) {
			sum += itest_logic_group_budget(g);
		}
	}
	return itest_rsync_group_budget(sum);
}

/* 父组的稳定 16 位 selector（线格式里唯一的选择字段）。0 = 无效。 */
static uint16_t selection_selector(const struct itest_selector *sel)
{
	const struct itest_parent *p = NULL;

	if (sel->kind == ITEST_SEL_PARENT) {
		int idx = itest_logic_parent_of_group((uint16_t)sel->parent);

		p = (idx >= 0) ? itest_logic_parent((uint16_t)idx) : NULL;
	}
	return (p != NULL) ? p->selector : 0u;
}
#endif /* ITEST_HAS_PEER_CTRL */

/* Shell 用它决定这条命令归哪个核：“本核会不会选中至少一个套件”。
 * 与 run_group_impl() 的循环是**同一个** selector_wants()。 */
bool itest_run_local_matches(const char *group)
{
	struct ztest_suite_node *s;
	struct itest_selector sel = selector_resolve(group);

	if (!selector_resolved(&sel)) {
		return false; /* 不认识的 selection_id 不属于任何一核 */
	}
	for (s = _ztest_suite_node_list_start; s < _ztest_suite_node_list_end; s++) {
		if (selector_wants(&sel, s->name)) {
			return true;
		}
	}

	return false;
}

static void suite_totals(const char *suite, uint32_t *pass, uint32_t *fail,
			 uint32_t *skip)
{
	struct ztest_unit_test *t = NULL;

	*pass = 0;
	*fail = 0;
	*skip = 0;

	while ((t = z_ztest_get_next_test(suite, t)) != NULL) {
		*pass += t->stats->pass_count;
		*fail += t->stats->fail_count;
		*skip += t->stats->skip_count;
	}
}


/* Cumulative totals of the dispatcher-driven suites (the I3C target ones).
 * Only the core that owns them sees anything: on cpu1 the list is defined but
 * no suite matches.  Used by the peer side to answer ITEST_CTRL_TARGET_STATS,
 * so `run all` can fold the target results into the combined verdict. */
void itest_run_dispatcher_totals(uint32_t *pass, uint32_t *fail,
				 uint32_t *cases)
{
	struct ztest_suite_node *s;
	uint32_t p = 0;
	uint32_t f = 0;
	uint32_t c = 0;

	for (s = _ztest_suite_node_list_start; s < _ztest_suite_node_list_end; s++) {
		uint32_t sp, sf, sk;

		if (!dispatcher_driven(s->name)) {
			continue;
		}
		suite_totals(s->name, &sp, &sf, &sk);
		p += sp;
		f += sf;
		c += sp + sf + sk;
	}

	if (pass != NULL) {
		*pass = p;
	}
	if (fail != NULL) {
		*fail = f;
	}
	if (cases != NULL) {
		*cases = c;
	}
}

/* How many dispatcher-driven suites this image registers.  A controller round
 * has to trigger all of them; `itest_run_dispatcher_suite_count()` is reported
 * in the TARGET_STATS ACK so cpu1 measures coverage against the peer's own
 * registry instead of guessing from its selection table (a build option can
 * remove an item on one side only). */
uint32_t itest_run_dispatcher_suite_count(void)
{
	struct ztest_suite_node *s;
	uint32_t n = 0;

	for (s = _ztest_suite_node_list_start; s < _ztest_suite_node_list_end; s++) {
		if (dispatcher_driven(s->name)) {
			n++;
		}
	}
	return n;
}

/* 本镜像的身份标签，由 CMake 注入（见 itest_reset.c 同名宏）。 */
#ifndef ITEST_IMAGE_ID
#define ITEST_IMAGE_ID "driver_test (selection unknown)"
#endif

void itest_run_list(void)
{
#if defined(ITEST_PEER_SECONDARY)
	/* No shell on the secondary; its inventory is printed by cpu1. */
	return;
#else
	struct ztest_suite_node *s;
	unsigned int local = 0;

	for (s = _ztest_suite_node_list_start; s < _ztest_suite_node_list_end; s++) {
		local++;
	}

	/* 先把“我是哪一份镜像”打出来：同一个选择面可以装出多种镜像，共用同一个
	 * shell，不声明身份就只看得出“rtc 和 i3c 混在一个固件里”。 */
	printk("[itest] image: %s (%u local suites)\n", ITEST_IMAGE_ID, local);

	/* 用户可见的清单只有一张：catalog 的 group 行。list / run / summary
	 * 三处共用同一份，不再另列套件表或对核清单。 */
	itest_logic_print_list();
#endif /* !ITEST_PEER_SECONDARY */
}

static atomic_t run_busy;

/* Totals of the last local run; the peer reads them back through the ACK so
 * cpu1 can print one summary for both cores. */
static uint32_t last_pass;
static uint32_t last_fail;
static int last_suites;

#if defined(ITEST_HAS_PEER_CTRL)
/* Result of the peer pass of the last run.  Only the primary core has a
 * control channel, so only it can report on the other one. */
static bool peer_ran;
static uint32_t peer_pass;
static uint32_t peer_fail;
/* 远端实际执行的套件数（START_ACK 回传）。0 就是「零项」—— 收到 ACK 不等于
 * 跑了东西，两者必须分开判。 */
static uint32_t peer_suites;
/* 本批对核那半边的结论（由逐 case 重组结果推出，不再看 ACK）。 */
static bool peer_ok;

/* ------------------------------------------------ 逐 case 结果面（本批）
 *
 * cpu1 是唯一权威输出端：它选 run_id、发 HELLO / START_GROUP / FINISH，
 * 把每一帧交给 itest_res_agg 重组与判定。两个结论始终分开：
 *   res_rep.transport_ok  "搬完了"（帧齐、序号连续、CRC 对、条数一致）
 *   res_rep.verdict       "跑过了"（在搬运之上还要看内容：零条/全 SKIP/
 *                          缺片/重复/未知 id/身份不符，任何一条都不是 PASS）
 */
static struct itest_res_agg res_agg;
static struct itest_res_expect res_expect[ITEST_RES_AGG_MAX_CASES];
static uint16_t res_expect_n;
static struct itest_rsync_info rs_info;
static struct itest_res_agg_report res_rep;
static uint32_t res_run_id;
static bool res_session;      /* 本批过了身份闸并发出了 START_GROUP */
static bool res_identity_ok;
static bool res_collected;    /* FINISH 之后收到了完整的 RESULT_END */
/* 本批按选择面就不应该有对核用例（合法 0/0，例如 crypto 默认选择面）。
 * 它只影响“怎么描述结论”，不影响判定：真的是 0 条结果时不可能是 PASS。 */
static bool peer_expect_zero;

/* 本批怎么对待对核。由 plan_peer() 开跑前算一次，之后全程只读 ——
 * “要不要开会话”“对核要不要本地跑”“target 会不会被本核 controller 触发”
 * 三个判断必须来自同一份决策，否则收尾时的期待集会和中途的行为对不上。 */
struct peer_plan {
	bool drive;      /* 要和 cpu2 开结果会话 */
	bool batch;      /* 要求 cpu2 本地跑这个组（START_GROUP 不带 NO_RUN） */
	bool target;     /* 对核有被派发的用例（34 项 I3C target） */
	bool local_ctrl; /* 本核这次会跑那个 controller（驱动方）套件 */
};

static struct peer_plan peer_sel;

/* 判据全部来自权威 case 表的列，不猜名字：
 *   drive    列 = 该行所在套件是派发方的 controller（i3c_controller）
 *   dispatch 列 = 该行由 controller 按总线 test-id 触发
 *   class    列 = cpu2 自己的 `itest_run_group()` 会怎么挑它
 *
 * 为什么 target 不按组名前缀过滤：34 个 target 套件的名字（write_8 /
 * big_256 / ibi ...）与 controller 组名（`i3c`）无关，它们靠总线 test-id
 * 被点名。只有“本核这次真的会跑那个 controller”才能把 target 算进期待集。
 */

/* cpu2 表里这一行（非 dispatch）是否被本次选择点名。判据用权威表的 class
 * 列，而不是本地 classify()：cpu2 的套件名不参与本镜像的分类汇编。
 * 这是选择器在“对核视角”的那一面，与 selector_wants() 同源同义。 */
static bool peer_row_wanted(const struct itest_selector *sel,
			    const struct itest_case *c)
{
	if ((c->flags & ITEST_CAT_DISPATCH) != 0u ||
	    strcmp(c->klass, "blocked") == 0 ||
	    dispatcher_driven(c->suite)) {
		return false;
	}

	switch (sel->kind) {
	case ITEST_SEL_BATCH_ALL:
	case ITEST_SEL_BATCH_LOCAL:
		return strcmp(c->klass, "safe") == 0 ||
		       strcmp(c->klass, "peer") == 0;
	case ITEST_SEL_PARENT:
		/* 逐组 `run all`：只期待组内的 safe/peer 对核成员；manual 不启动，
		 * 缺席是设计内的“部分覆盖”，由逻辑层判 INCOMPLETE。
		 * 单独点名父组时仍是整组。 */
		if (run_all_mode) {
			return (int)c->group == sel->parent &&
			       (strcmp(c->klass, "safe") == 0 ||
				strcmp(c->klass, "peer") == 0);
		}
		return (int)c->group == sel->parent;
	default:
		return false;
	}
}

/* 本批怎么对待对核：由选择器算一次，之后全程只读。
 *
 * 旧实现里 `run_all` 一走就直接 return，target/local_ctrl 留在 false，于是
 * `itest run all` 的期待集里一条 target 都没有，对核报上来的 34 条全成了
 * unknown —— 批量永远 INCOMPLETE。现在三条判据都从同一套数据算：
 *   local_ctrl  本核这个 controller（drive 列）会不会被这次选择选中
 *   target      表里有 dispatch 行 且 本核真的会驱动它
 *   batch       对核本地有被这次选择点名的行（非 dispatch）
 * 与批量与否无关 —— `itest run i3c` 同样要驱动 target，只是不发 NO_RUN 之外
 * 的东西。唯一例外是 `all-local`：它明确表示“只跑本核”，因此不碰对核。
 */
static struct peer_plan plan_peer(const struct itest_selector *sel,
				  bool allow_peer)
{
	struct peer_plan p = { false, false, false, false };
	bool any_dispatch = false;

	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		const struct itest_case *c = itest_logic_case(i);

		/* 清单裁掉的候选行在这个镜像组合里不存在：不参与对核计划。 */
		if (!itest_logic_case_active(i)) {
			continue;
		}
		if (c->cpu == SELF_MASK) {
			if ((c->flags & ITEST_CAT_DRIVE) != 0u &&
			    selector_wants(sel, c->suite)) {
				p.local_ctrl = true;
			}
			continue;
		}
		if ((c->flags & ITEST_CAT_DISPATCH) != 0u) {
			any_dispatch = true;
			continue;
		}
		if (peer_row_wanted(sel, c)) {
			p.batch = true;
		}
	}

	if (!allow_peer) {
		/* `all-local`：本核单干。既不开会话，也不把对核的 target 算进来。 */
		return p;
	}

	p.target = any_dispatch && p.local_ctrl;
	p.drive = p.batch || p.target;
	return p;
}

/* 用权威表算“本批应该收到哪些对核用例”，写进 res_expect[]。
 * 规则与 cpu2 自己的选择逻辑逐条对齐（同一个 class/dispatch 列 + 选择器）：
 *   dispatch（target）  -> 仅当本批真的会驱动那个 controller
 *   其余                -> peer_row_wanted()（批量 safe/peer；包里列名；前缀）
 * 没期待到的条目不会凭空变成 PASS：多报的在 agg 里算 unknown。
 */
static uint16_t expect_build(const struct itest_selector *sel,
			     const struct peer_plan *p)
{
	uint16_t n = 0;

	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		const struct itest_case *c = itest_logic_case(i);
		bool want;

		if (c->cpu == SELF_MASK) {
			continue; /* 本核结果不走这条通道 */
		}
		if (!itest_logic_case_active(i)) {
			continue; /* 被运行期清单裁掉的候选行不是期待项 */
		}
		if ((c->flags & ITEST_CAT_DISPATCH) != 0u) {
			/* Only the selected parent's own bus-driven suites can be
			 * triggered by this run.  Another group's dispatch anchors
			 * (e.g. iopmp_probe_target while running i3c) are never
			 * driven here, and counting them made every such run report
			 * a missing case -- observed as "missing=1" on a 34/34 run. */
			want = p->target && sel->parent >= 0 &&
			       c->group == (uint16_t)sel->parent;
		} else {
			want = peer_row_wanted(sel, c);
		}
		if (!want) {
			continue;
		}
		if (n >= ITEST_RES_AGG_MAX_CASES) {
			break; /* 表太大：裁不影响结论（agg 自己会判不完整） */
		}
		res_expect[n].case_id = c->id;
		res_expect[n].suite = c->suite;
		/* 候选行只有在“清单没取到”时才是可选的。清单已经确认它在
		 * 对核镜像里存在，它就该像真实行一样必须回结果；缺席是缺片。 */
		res_expect[n].flags =
			(((c->flags & ITEST_CAT_DISPATCH) != 0u) ?
				ITEST_RES_CF_DISPATCH : 0u) |
			((((c->flags & ITEST_CAT_CANDIDATE) != 0u) &&
			  !itest_inventory_ready()) ?
				ITEST_RES_CF_OPTIONAL : 0u);
		n++;
	}
	return n;
}

/* 把逐 case 结果交给逻辑清单（判定层）。逻辑清单是结论的唯一来源，
 * 逐条明细不再对外打印。 */
static void report_cases(void)
{
	for (uint16_t i = 0; i < res_agg.received; i++) {
		const struct itest_res_case *rec = &res_agg.cases[i];

		itest_logic_note_case(rec->case_id, rec->status, rec->reason);
	}
}

/* 双核绑定闸门的结论：0 = 还没查，1 = 通过，-1 = 不匹配（本轮拒绝双核）。 */
static int pair_state;

/* 开跑前确认对面那份镜像确实是同一对、同一协议版本、同一份选择面。
 *
 * 为什么要这道门：`run all` / `run i3c` 的结论建立在"对面也在跑"上，
 * 而两份镜像可以独立烧录 —— 一个新一个旧、一个 i3c 一个 base，画面
 * 上看起来一模一样。身份对不上时不能拿 cpu1 自己的绿去拼 PASS。
 *
 * 幂等：同一轮只查一次、只抱怨一次（run_all 与 target 基线两处都会调）。
 */
static bool pair_gate(void)
{
	enum itest_pair_verdict why = ITEST_PAIR_OK;

	if (pair_state != 0) {
		return pair_state > 0;
	}
	if (itest_peer_pair_check(&why) == 0) {
		pair_state = 1;
		return true;
	}

	pair_state = -1;
	printk("[itest] REFUSING to drive cpu2: %s\n",
	       itest_peer_pair_verdict_str(why));
	printk("[itest]   mine     : pair=%s v%d selection=0x%08x\n",
	       ITEST_PAIR_ID_STR, ITEST_PAIR_VERSION,
	       (unsigned int)ITEST_SELECTION_HASH);
	/* 身份只比“同一对 / 同一协议版本 / 同一份选择面”：对核注册了多少
	 * 用例已经不在线格式里（HELLO 不再带计数），期待集一律由本地 catalog
	 * 遍历得出，真的缺片由 agg 判 INCOMPLETE。 */
	printk("[itest]   expected : pair 0x%08x v%d\n",
	       (unsigned int)ITEST_PEER_PAIR_ID_HASH,
	       (int)ITEST_PEER_PAIR_VERSION);
	printk("[itest] both cores must be built from one selection.json and\n");
	printk("[itest] reflashed together; this run cannot report PASS\n");
	return false;
}
#endif

/* casecap 增量 → 逻辑清单：两核共用同一条转换。case_id 与状态都由
 * itest_casecap 按同一规则算出，逻辑层不重新解释。 */
static void logic_case_cb(const struct itest_casecap_entry *e, void *arg)
{
	ARG_UNUSED(arg);
	itest_logic_note_case(e->rec.case_id, e->rec.status, e->rec.reason);
}

void itest_run_last_totals(uint32_t *pass, uint32_t *fail, int *suites)
{
	if (pass != NULL) {
		*pass = last_pass;
	}
	if (fail != NULL) {
		*fail = last_fail;
	}
	if (suites != NULL) {
		*suites = last_suites;
	}
}

/* `itest run all` = run every parent group in turn, exactly like typing
 * `itest run <selection_id>` for each one.  The old "peer runs its whole
 * batch first" mode cannot be used for groups that reconfigure shared pins:
 * the peer would finish all its groups long before this core's traffic for
 * the first one, leaving the pins in whatever state its last switch suite
 * chose.  Re-using the single-group path keeps ordering identical to a
 * manual run, and removes a special mode from the framework.
 *
 * One logic run spans all groups: begin/arm/freeze happen once, so
 * `itest summary` still shows the whole batch. */
static bool run_all_state_ready;

static int run_group_impl(const char *group);

/* `run all` 里这个父组有没有可批量的成员（safe/peer、且当前镜像存在）。
 *
 * 注意：这里**不再**要求“组内没有任何 manual/destructive”。混合组只跑
 * safe/peer 成员（套件级过滤 + 每套件提示），组结论因此是部分覆盖的
 * INCOMPLETE；全部是 manual/destructive/blocked 的组才整组 SKIP。i3c
 * controller 这类“manual 控制器 + 派发 target”的组如果全是被动端点，
 * 由 run_group_impl 的 ran==0 路径拒绝，不会误触发。 */
static bool group_has_batchable_case(uint16_t gidx)
{
	if (!itest_logic_group_active(gidx)) {
		return false;
	}
	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		const struct itest_case *c = itest_logic_case(i);

		if (c->group != gidx || !itest_logic_case_active(i)) {
			continue;
		}
		if (strcmp(c->klass, "safe") == 0 ||
		    strcmp(c->klass, "peer") == 0) {
			return true;
		}
	}
	return false;
}

static int run_all_groups(void)
{
	bool any_fail = false;
	bool any_inc = false;
	int busy_rc = 0;
	int grc;

	/* 批跑本身也是一个“要开始测试”的入口，必须在入口过一次公共门禁：
	 * 只在组内检查的话，锁存后第一组会以它自己的名字（如 'i3c'）报
	 * REFUSING，`itest run all` 这个名字反而没被拒绝过，且返回值要靠
	 * 组内错误一路冒泡。 */
	grc = itest_gate_check("group", "all");
	if (grc != ITEST_GATE_OK) {
		return grc;
	}

	printk(RUN_TAG "===== run all: %u groups, one at a time =====\n",
	       (unsigned int)itest_logic_parent_count());

	run_all_mode = true;
	run_all_state_ready = false;

	/* iopmp runs last: that group reprograms the IOPMP policy and does not
	 * restore it, after which the peer's accesses to shared resources are
	 * denied and its core locks up (measured: in `all`, cpu2's heartbeat
	 * froze right after i3c and every later group found it missing).  The
	 * old integrated set put iopmp last for the same reason. */
	for (int pass = 0; pass < 2; pass++) {
		for (uint16_t p = 0; p < itest_logic_parent_count(); p++) {
			const struct itest_parent *pa = itest_logic_parent(p);
			const struct itest_group *grp;
			bool is_iopmp;

			if (pa == NULL) {
				continue;
			}
			grp = itest_logic_group(pa->group);
			if (grp == NULL) {
				continue;
			}
			/* 运行期清单确认两边都没有这个组：`all` 里静默跳过，
			 * 不打印 SKIP（它不是“有但被类挡住”）。 */
			if (!itest_logic_group_active(pa->group)) {
				continue;
			}
			is_iopmp = (strcmp(grp->label, "iopmp") == 0);
			if ((pass == 0 && is_iopmp) || (pass == 1 && !is_iopmp)) {
				continue;
			}

			int rc = run_group_impl(grp->label);

			/* 门禁/并发拒绝（-EBUSY）：这一批一个组都开不了，
			 * 继续只会重复同一条拒绝。把拒绝原样交回去 —— 批跑
			 * 绝不能读成 PASS（板上已锁存时，PASS 是假报告）。 */
			if (rc == -EBUSY) {
				busy_rc = rc;
				break;
			}
			if (rc == ITEST_RUN_FAIL) {
				any_fail = true;
			} else if (rc == ITEST_RUN_INCOMPLETE) {
				any_inc = true;
			}
		}
		if (busy_rc != 0) {
			break;
		}
	}

	run_all_mode = false;
	itest_logic_freeze();

	if (busy_rc != 0) {
		printk(RUN_TAG "===== batch aborted (rc=%d) =====\n", busy_rc);
		return busy_rc;
	}

	const char *vstr = any_fail ? "FAIL" :
			   any_inc ? "INCOMPLETE" : "PASS";

	itest_run_summary();
	printk(RUN_TAG "===== batch done -> %s =====\n", vstr);

	return any_fail ? ITEST_RUN_FAIL :
	       any_inc ? ITEST_RUN_INCOMPLETE : ITEST_RUN_PASS;
}

static int run_group_impl(const char *group)
{
	struct ztest_suite_node *s;
	/* 唯一选择器：Shell 路由、本核循环、对核期待都用它，三处不再各写
	 * 一份前缀/包/单 case 匹配。 */
	struct itest_selector sel = selector_resolve(group);
	const char *g = sel.text;
	/* The command surface is per core, not per class:
	 *   "all"       - this core's runnable suites AND drive cpu2 first
	 *   "all-local" - this core only (what a bare `itest run` maps to)
	 * Both select the same classes; only the peer trigger differs. */
	bool run_batch = selector_is_batch(&sel);
#if !defined(ITEST_PEER_SECONDARY)
	/* 逐父组 `run all` 也按“批量视图”打提示：manual/dispatch 套件不启动，
	 * 但要告诉用户它们是哪个父组的手动项。次核不打这些提示（被驱动端），
	 * 所以该变量只在主核编译。 */
	bool batch_view = run_batch || run_all_mode;
#endif
	uint32_t tot_pass = 0;
	uint32_t tot_fail = 0;
	uint32_t real_fail = 0;
	bool timed_out_group = false;
	/* 本核本轮是不是真选到了套件。远端单项（名字只属于对核）一个都选不到，
	 * 但那不是“本镜像没编这个套件”—— 它的结果照样要按同一套生命周期冻结。 */
	bool local_hit = false;
	/* 本轮是否向对核开了结果会话（无控制通道的镜像恒为 false）。 */
	bool peer_drove = false;
	bool remote_only = false;
	int ran = 0;
	int verdict = ITEST_RUN_PASS;
	uint8_t logic_verdict;

	/* 不认识的名字：**零发送**。
	 *
	 * 顺序是要求的一部分：这一判必须在公共门禁和 busy 之前，否则一次
	 * 误敲（`run i3c_t17`、`run i3cX`、`run mbedtls`）会先被锁存/忙提示
	 * 掩盖真正的原因；更关键的是，走到下面就会开对核会话、发 HELLO/START，
	 * 而这个名字并不对应任何可执行单元。 */
	if (!selector_resolved(&sel)) {
		printk("[itest] %s: NOT AVAILABLE (not a selection_id in this "
		       "image)\n", g);
		return -ENOENT;
	}

	/* 名字在 catalog 里，但运行期清单确认这个镜像组合里一端都不存在
	 * （编译期候选行被对核清单全部裁掉）：与“没编”等价，同样零发送。 */
	if (sel.kind == ITEST_SEL_PARENT && sel.parent >= 0 &&
	    !itest_logic_group_active((uint16_t)sel.parent)) {
		printk("[itest] %s: NOT ENABLED (no endpoint present in this "
		       "image)\n", g);
		return -ENOENT;
	}

	/* 公共门禁（唯一判定点）：上一组卡住且无法安全终止时，板上状态已不可信，
	 * 拒绝再跑。latch 在 RAM 里，所以“复位”就是它唯一的清除方式。
	 *
	 * 注意顺序：必须在 run_busy **之前**判。卡住的那一轮如果还占着
	 * run_busy（shell 线程尚未返回），后到的请求会先撞上 busy，屏幕上
	 * 就只看到 "busy" 而看不到这条唯一有用的 "RESET REQUIRED"。
	 *
	 * 本入口覆盖三个命令面：本地组（含无参数的 all-local）、`run all`、
	 * 单个父组。它们都从这里进，所以只需要这一道闸。 */
	{
		int grc = itest_gate_check("group", g);

		if (grc != ITEST_GATE_OK) {
			return grc;
		}
	}

	if (!atomic_cas(&run_busy, 0, 1)) {
		printk("[itest] busy: another run is in progress\n");
		return -EBUSY;
	}

	/* 清掉 ztest_shell 残留的用例筛选（如果有人先敲过 `ztest
	 * run-testsuite <suite> <case>`）。不清的话本轮可能选 0 个用例，
	 * 而 ztest 对 0 个用例返回成功 —— 一条完全虚构的 PASS。 */
	ITEST_ZTEST_CLEAR_ARGS();

	/* 本轮 run_id：优先用对核会话的时钟式 id（次核上为 0），否则退到本核
	 * 单调序号。逻辑清单用它把“本轮快照”与上一轮的快照分开。 */
	if (!run_all_mode || !run_all_state_ready) {
		uint32_t rid = itest_rsync_next_run_id();

		if (rid == 0u) {
			rid = itest_logic_next_run_id();
		}
		itest_logic_begin(rid);
		/* 本地逐 case 增量的基线：之后所有增量都相对它，不看累计值。 */
		(void)itest_casecap_arm(rid);
		run_all_state_ready = true;
	}

	printk(RUN_TAG "===== run '%s' =====\n", g);

#if defined(ITEST_HAS_PEER_CTRL)
	/* `all` means "both cores", and cpu1 is the only thing that can drive it:
	 * this core asks the peer to run its own batch first, then runs its own.
	 *
	 * Peer first on purpose: this core's I3C suites are the timing-sensitive
	 * ones, so they run last, when nothing else is churning on the bus.
	 *
	 * A failed or lost peer pass does not abort the run -- cpu1's own results
	 * are still worth having, and the summary states plainly that cpu2 is
	 * missing rather than reporting a combined PASS built from one core. */
	/* Reset on every run: a stale value from an earlier `all` must never leak
	 * into a later single-group summary.  Measured 2026-10-28: after one
	 * `itest run all`, a following one-group `itest run` reported
	 * "BOTH CORES: pass=282 fail=5" built from the previous run's cpu2
	 * numbers -- exactly the hollow combined verdict this was meant to
	 * prevent. */
	peer_ran = false;
	peer_pass = 0;
	peer_fail = 0;
	peer_suites = 0;
	peer_ok = false;
	res_session = false;
	res_identity_ok = false;
	res_collected = false;
	res_run_id = 0;
	res_expect_n = 0;
	memset(&peer_sel, 0, sizeof(peer_sel));
	peer_expect_zero = false;
	memset(&rs_info, 0, sizeof(rs_info));
	memset(&res_rep, 0, sizeof(res_rep));
	/* 绑定闸门的结论每轮重查：上一轮的不匹配不能泄露到下一轮。 */
	pair_state = 0;

	/* 本批要不要驱动对核？
	 *   `all`           -> 对核先跑自己的批量（run_all）
	 *   命中 controller 的单组 -> 只建批次（NO_RUN），用例由 I3C 总线 test-id
	 *                              触发；MBOX 只管批次上下文和结果运输
	 *   对核本地有同组用例 -> 让它本地跑（同上，但 START_GROUP 不带 NO_RUN）
	 * 不涉对核的单组（`itest run trng` 之类的父组 selection_id）不开会话：
	 * 对核不在线也不影响本核结论。
	 *
	 * 顺序很重要：**先**用选择器算出期待集，再看它非空才开会话。
	 * 反过来（先开会话、收口时才算期待）会让“本批本来没有对核用例”的组
	 * 也开一个空批次，而空批次的零条结果永远不是 PASS —— crypto 默认
	 * 选择面（cpu2 零用例）就是这个形状。
	 */
	peer_sel = plan_peer(&sel, sel.kind != ITEST_SEL_BATCH_LOCAL);
	res_expect_n = expect_build(&sel, &peer_sel);
	/* 本批承诺了这些对核端点的结果：现在就把它们标成“本轮碰过”。
	 *
	 * 不标的话，一个一条结果都没回来的远端批次（对核不应答、CRC 坏、
	 * 帧被拒）会因为端点既没启动过、也没收到过而被判成“本轮没涉及”，
	 * 于是上一轮的 PASS 原样留在 summary 里 —— 运输不完整被读成通过。
	 * 标记来自生成表的期待集，不按名字猜；与本地 runner 启动前用的是
	 * 同一个“端点算本轮碰过”的标记。 */
	if (peer_sel.drive) {
		for (uint16_t i = 0; i < res_expect_n; i++) {
			itest_logic_note_suite_started(res_expect[i].suite);
		}
	}
	if (res_expect_n == 0u) {
		/* 合法 0/0：无对核期待、无派发关系。不开会话，也不要求对核
		 * PASS。注意期待表仍是“空的权威表”而不是 NULL：agg 拿到 NULL
		 * 会跳过 unknown/missing 核验，那就变成“零期待自动放宽”了。 */
		peer_sel.drive = false;
		peer_sel.batch = false;
		peer_expect_zero = true;
		printk(RUN_TAG "cpu2: 0 case expected for '%s'; no peer session\n",
		       g);
	}
	int rc_ready = -2, rc_hello = -2, rc_start = -2;
	bool gate_ok = false;

	if (peer_sel.drive) {
		peer_ran = true; /* 先按“尝试过”记，下面按实际结果改 */
		int prc = itest_peer_wait_ready(1000);

		rc_ready = prc;
		if (prc != 0) {
			/* 运输细节只用于内部判定：这一轮对应的逻辑项自己会读成
			 * INCOMPLETE（缺片），不向 Shell 输出。 */
			peer_ran = false;
		} else if (!pair_gate()) {
			peer_ran = false;
		} else {
			gate_ok = true;
			/* HELLO：协议版本 + 装配摘要 + 配对 id + run_id 回显四项对上
			 * 才发批次。对核注册的用例清单启动时已由控制面协商过一次
			 * （core/itest_inventory.c），这里不再逐批传清单 —— 期待集由
			 * 本地 catalog 的 active 行得出，真的缺片由 agg 判 INCOMPLETE。 */
			/* Each group needs its own session id: the peer arms its case
			 * capture per session, and a reused id makes the next group's
			 * table carry the previous group's cases too (cpu1 then sees
			 * extras it did not expect and the whole group reads as
			 * incomplete).  The logic run id stays one per `run all`. */
			res_run_id = itest_rsync_next_run_id();
			if (res_run_id == 0u) {
				res_run_id = itest_logic_run_id();
			}
			/* 预算与重发间隔的配套关系在 itest_rsync.h 里：
			 * 预算必须至少能容纳一次真实重发，否则丢
			 * 一帧就等于本轮失败。 */
			prc = itest_rsync_hello(res_run_id,
						ITEST_RSYNC_HELLO_BUDGET_MS,
						&rs_info);
			rc_hello = prc;
			if (prc != 0) {
				peer_ran = false;
			} else {
				/* 身份已经由 itest_rsync_hello() 按四项判过（版本 /
				 * 摘要 / 配对 id / run_id 回显）；这里只需要转述结论。
				 * “对核注册了多少用例”不再是线格式的一部分：期待集
				 * 由 catalog 遍历得出，缺片会在 agg 里变成 INCOMPLETE。 */
				res_identity_ok = rs_info.identity_ok;
				if (!res_identity_ok) {
					peer_ran = false;
				}
			}
		}

		if (peer_ran && res_identity_ok) {
			/* 远端整组预算 = catalog 里本次选择面的父组 budget + 运输余量
			 * （钳到安全上界）。它同时是 START 的等待上限：对核要先把
			 * 整组跑完才回 START_ACK，所以不能用一个拍脑袋的常数。 */
			uint32_t remote_budget = selection_budget_ms(&sel);
			uint8_t flags = peer_sel.batch ? 0u : ITEST_RES_F_NO_RUN;
			/* 只建批次（NO_RUN）时对核立即回执：等 5 s 就够，不必占着
			 * 整组预算。真的要求它本地跑时才等满预算。 */
			uint32_t wait_ms = peer_sel.batch ? remote_budget
							 : ITEST_RSYNC_NO_RUN_ACK_MS;
			int src = itest_rsync_start(selection_selector(&sel), flags,
						    wait_ms, &rs_info);

			rc_start = src;
			res_session = (src == 0);
		}
		if (!res_session) {
			printk(RUN_TAG "peer session NOT opened for '%s' "
			       "(ready=%d pair=%d hello=%d start=%d)\n",
			       g, rc_ready, gate_ok ? 1 : 0, rc_hello, rc_start);
		}
	}
#endif /* ITEST_HAS_PEER_CTRL */

	for (s = _ztest_suite_node_list_start; s < _ztest_suite_node_list_end; s++) {
		enum itest_suite_class c = classify(s->name);
		/* 选择只问一处：与 Shell 路由、对核期待是同一个函数。 */
		bool selected = selector_wants(&sel, s->name);

		if (!selected) {
			if (c == ITEST_SUITE_BLOCKED &&
			    suite_in_selection(&sel, s->name)) {
				printk("[itest] SKIP %-24s (blocked: writes boot flash)\n",
				       s->name);
#if !defined(ITEST_PEER_SECONDARY)
			} else if (dispatcher_driven(s->name) && batch_view &&
				   suite_in_selection(&sel, s->name)) {
				/* Suppressed on the secondary core: those 35 lines are
				 * explanation for whoever drives the run, and on the
				 * driven core they are pure noise. */
				printk("[itest] SKIP %-24s (driven by the other core's "
				       "controller, never batched)\n", s->name);
			} else if (c == ITEST_SUITE_MANUAL && batch_view &&
				   suite_in_selection(&sel, s->name)) {
				/* 提示只能给**可执行单元**：父组的 selection_id。
				 * `itest run manual` 在新契约下不是选择器（它会被当成
				 * 未知名字直接拒绝），照着敲只会得到 NOT AVAILABLE。 */
				const struct itest_case *row =
					itest_logic_case_of_suite(s->name);
				const char *parent = (row != NULL) ?
					itest_logic_group(row->group)->label : "<selection_id>";

				printk("[itest] SKIP %-24s (manual: 'itest run %s')\n",
				       s->name, parent);
#endif
			}
			continue;
		}

		local_hit = true;

		/* 本核的串口就是本核的唯一出口：这一行只出现在跑这个套件的核上。 */
#if defined(ITEST_PEER_SECONDARY)
		printk(RUN_TAG "[cpu2] %s\n", s->name);
#else
		printk(RUN_TAG "[cpu1] %s\n", s->name);
#endif

		/* 逻辑清单的“参与度”：本套件已启动。卡死 / 零执行时，这条记录
		 * 让 INCOMPLETE 与“本轮根本没涉及”在快照里读得出来。 */
		itest_logic_note_suite_started(s->name);

		uint32_t before_pass, before_fail, before_skip;

		suite_totals(s->name, &before_pass, &before_fail, &before_skip);

		/* deadline 在**调用之前**武装：z_ztest_run_test_suite() 卡住时
		 * 不会返回，放在它后面的时间比较永远到不了。预算来自 catalog 的
		 * 父组行（budget_ms），并在 arm 之前夹到安全上界。 */
		itest_watchdog_set_suite(s->name);
		itest_watchdog_arm(s->name, suite_budget_ms(&sel, s->name));
		(void)z_ztest_run_test_suite(s->name, false, 1, 1, NULL);
		{
			/* 先读越界位再解除：解除会把“本套件是否越界”的上下文收走。 */
			bool overrun = itest_watchdog_expired();

			itest_watchdog_disarm();
			itest_watchdog_set_suite(NULL);
			if (overrun) {
				/* 越过预算就算超时：套件可能在被监督线程报超时之后
				 * 才退出来，两者的结论必须一致（锁存由公共门禁持有）。 */
				itest_gate_latch("a suite timed out");
			}
		}

		uint32_t after_pass, after_fail, after_skip;
		bool timed_out = itest_watchdog_take_timeout() ||
				 itest_watchdog_expired();

		suite_totals(s->name, &after_pass, &after_fail, &after_skip);

		/* ztest stats are cumulative across runs; report this run's delta. */
		uint32_t pass = after_pass - before_pass;
		uint32_t fail = after_fail - before_fail;
		uint32_t skip = after_skip - before_skip;

		/* 真实断言失败与“没跑完”分开计：前者是功能结论（FAIL），
		 * 后者是本组不完整（INCOMPLETE）。 */
		real_fail += fail;

		/* ztest does not count an aborted test; make the timeout visible
		 * both in this run and in a later `itest summary`. */
		if (timed_out) {
			fail = (fail == 0) ? 1 : fail + 1;
			itest_watchdog_record_timeout(s->name);
			timed_out_group = true;
			printk("[itest] TIMEOUT in suite %s\n", s->name);
		}

		if (!timed_out && (pass + fail + skip) == 0) {
			/* 套件在册但一个用例都没跑：ztest 对 0 个用例返回成功，旧判据
			 * 于是把它当成 PASS。这是“真实零执行”，不能算通过。 */
			printk("[itest] ZERO CASES in suite %s -> FAIL\n", s->name);
			fail = 1;
			real_fail += 1;
		}

		tot_pass += pass;
		tot_fail += fail;
		ran++;

		/* cpu1 固件是 LOG_MODE_DEFERRED + LOG_PRINTK：本套件的 ztest/驱动
		 * 日志与这行结果进的是同一个队列，由唯一的日志线程按入队顺序
		 * 出线；这里既不需要刷存，也不允许另建第二套排干路径。 */
		printk(RUN_TAG "%-28s %s (%u/%u%s)\n", s->name,
		       fail == 0 ? "PASS" : "FAIL", pass, pass + fail,
		       skip ? ", skipped" : "");
		if (timed_out) {
			/* 用户已定的策略：不杀线程、不续跑。这一组到此为止，后面的
			 * 套件不再启动（卡住的用例可能还捂着锁/外设）。 */
			printk(RUN_TAG "group '%s' stopped after a timed-out suite; "
			       "reset the board before the next group\n", g);
			break;
		}
	}

#if defined(ITEST_HAS_PEER_CTRL)
	/* 收口：等对核把本批结果表分片回传完。
	 *
	 * “传到”与“通过”是两件事，这里严格分开：
	 *   res_collected        三帧齐、序号连续、CRC 对、条数与声明一致
	 *   res_rep.verdict      在这之上还要看内容（零条 / 全 SKIP / 缺片 /
	 *                        重复 / 未知 id / 身份不符 一律不是 PASS）
	 * 任何一项不成立，本轮就不能报双核 PASS。
	 */
	if (res_session) {
		/* 整组预算（从此刻算），不是单帧超时。卡住时由它统一收口成
		 * TIMEOUT / INCOMPLETE，而不是让 Shell 一直等。
		 *
		 * 这里等的只是“把已经跑完的结果表搬回来”，所以用固定的运输
		 * 预算（ITEST_RSYNC_FINISH_BUDGET_MS）；执行时间已经由 START 那一侧
		 * 的整组预算覆盖，两者不能相加成一个更大的数。 */
		uint32_t budget = ITEST_RSYNC_FINISH_BUDGET_MS;
		struct itest_res_agg_cfg cfg;
		int frc;

		if (res_expect_n == 0u) {
			/* 能走到这里说明会话已经开了但期待集是空的（例如对核
			 * 在线但本次选择面没有任何对核行）。零期待集下的零条结果
			 * 不是 PASS，而且期待表以**空表**传给 agg，不是 NULL ——
			 * NULL 会直接关掉 unknown/missing 核验。 */
			printk(RUN_TAG "cpu2 has no case to report for '%s'; "
			       "its verdict cannot be PASS\n", g);
		}
		/* 期待集在开跑前已经定稿（它同时决定了“开不开会话”），这里
		 * 不再重建：重建只会把 tgt_expected 重复累加。 */
		cfg.expect = res_expect;
		cfg.expect_count = res_expect_n;
		cfg.run_id = res_run_id;
		itest_res_agg_init(&res_agg, &cfg);
		itest_res_agg_note_identity(&res_agg, res_identity_ok,
					    (uint16_t)ITEST_RES_PROTO_VERSION);

		frc = itest_rsync_finish(res_run_id, budget, &res_agg);
		res_collected = (frc == 0);
		itest_res_agg_report(&res_agg, &res_rep);

		peer_pass = res_rep.counts[ITEST_RES_PASS];
		peer_fail = res_rep.counts[ITEST_RES_FAIL];
		peer_suites = rs_info.group_cases;
		report_cases();

		/* 运输层的数字（rc/status/suites/分片）只在内部参与 peer_ok
		 * 判定，不再有任何 Shell 输出。 */

		/* 结果没送达就不是“没通过”，而是“不知道”：让对核丢掉会话
		 * （不发强制中止，不强杀任何线程，不重跑测试）。 */
		if (!res_collected || !res_rep.transport_ok) {
			itest_rsync_abort(res_run_id);
		}

		/* peer_ok 只表示**证据完整**：三帧齐 / CRC 对 / 条数对 / 身份对 /
		 * 没有重复·未知·缺片 / 至少收到一条。它**不包含**“内容是不是 PASS”，
		 * 也不含任何日志指标 —— 日志已经不走对核通道，不存在“丢日志”这项。
		 *
		 * 这两件事必须分开：一条 target 用例 FAIL 是内容结论，它由逐 case
		 * 结果落到**它自己那条逻辑测试**上；如果把 verdict==PASS 也算进
		 * 证据完整性，一条失败就会把同一批里所有其他逻辑测试一起降级成
		 * INCOMPLETE（同批传染），于是 summary 说不清到底哪条错了。
		 * 反过来，运输层不完整（CRC/序号/截断/身份/重复/未知/缺片）时，
		 * 已收到的那几条也不可信，整批都必须降级。 */
		/* 零条结果 / 重复 / 未知 / 缺片 / 身份不符 / 运输不完整都不能算 PASS。 */
		peer_ok = res_collected && res_rep.transport_ok &&
			  res_rep.identity_ok &&
			  (res_rep.received > 0) &&
			  (res_rep.unknown == 0u) &&
			  (res_rep.duplicate == 0u) &&
			  (res_rep.missing == 0u);
	}
#endif /* ITEST_HAS_PEER_CTRL */

	/* 本批的逐 case 增量 → 逻辑清单。基线是 run 开始时的 casecap 快照，
	 * 所以这里拿到的一定是“本轮跑了什么”，而不是累计值。 */
	itest_casecap_walk(logic_case_cb, NULL);
#if defined(ITEST_HAS_PEER_CTRL)
	/* 对核整体运输结论：只降级、不“触碰”。没开会话时就不写，让对核端点
	 * 保持 NOT_RUN（本轮没涉及），而不是被一次无关的 run 标成本轮跑了。 */
	if (peer_sel.drive) {
		uint16_t why = ITEST_LOGIC_R_TRANSPORT;

		if (res_rep.transport_ok && res_rep.reason != 0u) {
			why = res_rep.reason;
		}
		/* 聚合层只给出“聚合校验失败”这种笼统原因、而实际只少了条数时，
		 * 把首要原因落成“缺结果”：用户能看懂的是“结果没到齐”，不是
		 * 聚合器的内部结论。重复/未知 id 仍保留聚合原因。 */
		if (why == ITEST_RES_R_AGG && res_rep.missing != 0u &&
		    res_rep.unknown == 0u && res_rep.duplicate == 0u) {
			why = ITEST_LOGIC_R_MISSING;
		}
		/* 按父组记账：逐组 `all` 时后一组的缺失不能污染前一组。 */
		itest_logic_note_remote(sel.parent, peer_ok, why);
		if (!peer_ok) {
			/* LOCAL(810): one line with the transport numbers.  Without
			 * them the only visible symptom is "incomplete", which cannot
			 * distinguish a missing shard from an unknown/duplicate id, a
			 * CRC failure or an identity mismatch. */
			printk(RUN_TAG "cpu2 results are incomplete -> this run cannot "
			       "report PASS (collected=%d transport=%d identity=%d "
			       "recv=%u/%u unknown=%u dup=%u missing=%u reason=%u)\n",
			       (int)res_collected, (int)res_rep.transport_ok,
			       (int)res_rep.identity_ok,
			       (unsigned int)res_rep.received,
			       (unsigned int)res_rep.declared,
			       (unsigned int)res_rep.unknown,
			       (unsigned int)res_rep.duplicate,
			       (unsigned int)res_rep.missing,
			       (unsigned int)res_rep.reason);
		}
	}
#endif
	/* 本轮快照冻结：之后 summary 只读这份快照，不再碰累计计数。
	 * 逐组跑 `all` 时由外层在最后一组之后统一冻结。 */
	if (!run_all_mode) {
		itest_logic_freeze();
	}

	/* 远端单项：本核一个套件都没选到，但对核批次真的开了
	 * （`itest run <对核名字>`）。它不是“本镜像没编这个套件”，也不该
	 * 绕过生命周期直接打印一个结论。 */
#if defined(ITEST_HAS_PEER_CTRL)
	peer_drove = peer_sel.drive;
#endif
	remote_only = (ran == 0) && !local_hit && peer_drove;

	last_pass = tot_pass;
	last_fail = tot_fail;
	last_suites = ran;
	atomic_clear(&run_busy);

	if (ran == 0 && !remote_only) {
#if defined(ITEST_HAS_PEER_CTRL)
		if (peer_expect_zero &&
		    itest_logic_name_state(g) == ITEST_NAME_REMOTE) {
			/* 名字确实在对核上，但它在这个选择面里没有可独立启动的
			 * 端点（例如由另一个套件的 controller 按 test-id 触发）。
			 * 既不能盲转发让它空等，也不能说“本镜像没编”。 */
			printk("[itest] %s: no standalone endpoint on cpu2 "
			       "(driven by a controller suite)\n", g);
			return -ENOENT;
		}
#endif
		/* 逐组 `run all` 里，只有 manual/destructive 成员的组：套件级过滤
		 * 已经把每个成员提示过了，这里不再说“没编这个包”。 */
		if (run_all_mode && sel.parent >= 0 &&
		    !group_has_batchable_case((uint16_t)sel.parent)) {
			printk(RUN_TAG "group '%s' has only manual/destructive "
			       "members; run it explicitly\n", g);
			return -ENOENT;
		}
		/* 父组里本核的执行端全是被动派发的：本核没有可启动的端点。
		 * 拒绝要说清原因，不能借“没编这个包”的旧文案把正常形状读成缺包。 */
		if (self_endpoints_all_dispatched(&sel)) {
			printk(RUN_TAG "group '%s': every endpoint on this core is "
			       "dispatched by the peer's controller; nothing to start "
			       "here\n", g);
			return -ENOENT;
		}
		printk("[itest] group '%s' ran 0 suites -> NOT COVERED "
		       "(suite not compiled into this image)\n", g);
		return -ENOENT;
	}

	/* 三态，优先级 FAIL > INCOMPLETE > PASS。卡住（TIMEOUT）属于“没跑完”：
	 * 就算账面为了显示给那条套件加了一个 fail，本组结论也不是“跑过了但错”。 */
	if (real_fail != 0) {
		verdict = ITEST_RUN_FAIL;
	}
#if defined(ITEST_HAS_PEER_CTRL)
	else if (peer_fail != 0) {
		/* 对核自己报了失败：这是功能结论，不是“没收全”。 */
		verdict = ITEST_RUN_FAIL;
	} else if (timed_out_group) {
		/* 卡住的组：本核已经停下，后面不再启动。“停在哪”由上面那条
		 * TIMEOUT 行给出，这里只负责不让它变成 PASS。 */
		verdict = ITEST_RUN_INCOMPLETE;
	} else if (peer_sel.drive && !peer_ok) {
		/* 本批承诺了双核（`all` 或 controller 组）：对核没真跑完、
		 * 结果没收全、或身份不符，都不能报 PASS。 */
		verdict = ITEST_RUN_INCOMPLETE;
	}
#else
	else if (timed_out_group) {
		verdict = ITEST_RUN_INCOMPLETE;
	}
#endif
	/* 逻辑清单是本轮结论的权威来源：它把每个端点的判定（本核用例 / 对核
	 * 用例 / 服务型对端 / 跨 boot 状态机）汇总成一条逻辑测试。任何必需端点
	 * FAIL、缺片、SKIP、NOT_RUN、身份或 CRC/分片异常都不会是 PASS。
	 * 运输层三态只是证据之一，两边取更严的那个；逻辑层“本轮没涉及”时
	 * 不参与合成，避免一次无关的 run 把上一条结论带进来。 */
	logic_verdict = itest_logic_run_verdict();

	/* 批跑（逐父组串行）在最后一组之后才 freeze。在那之前
	 * itest_logic_run_verdict() 仍是上一轮的值，于是“只有 SKIP / NOT_RUN、
	 * 运输完整”的组会被这批合成成 PASS。这里改用本组的即时结论。
	 * 次核没有判定层（run_all 也不会在次核上开），保持上面的 NOT_RUN。 */
#if !defined(ITEST_PEER_SECONDARY)
	if (run_all_mode && sel.kind == ITEST_SEL_PARENT && sel.parent >= 0) {
		logic_verdict =
			itest_logic_group_current_verdict((uint16_t)sel.parent);
	}
#endif
	switch (logic_verdict) {
	case ITEST_LOGIC_FAIL:
		verdict = ITEST_RUN_FAIL;
		break;
	case ITEST_LOGIC_INCOMPLETE:
		if (verdict == ITEST_RUN_PASS) {
			verdict = ITEST_RUN_INCOMPLETE;
		}
		break;
	default:
		break;
	}

	if (timed_out_group) {
		printk(RUN_TAG "group '%s' -> TIMEOUT (suite deadline reached, group "
		       "stopped, reset required)\n", g);
	}

	const char *vstr = (verdict == ITEST_RUN_PASS) ? "PASS" :
			   (verdict == ITEST_RUN_FAIL) ? "FAIL" : "INCOMPLETE";

	/* Only a full-batch run ends with the per-suite recap.  A single-group run
	 * (`itest run <selection_id>`, i.e. one parent group's whole logical
	 * cluster) already ends with its own result line, so it stays quiet.
	 * The recap comes FIRST: the closing "batch done" line belongs after it,
	 * not between the suites and the summary. */
	if (remote_only) {
		/* 远端单项：一行结论（跑在哪个核、结论是什么）。生命周期与本地/
		 * 双端完全同一条：run_id → HELLO / START → 逐 case → note_remote
		 * → freeze；不另加一行“为什么”的文字。 */
		printk(RUN_TAG "===== cpu2 %s: %s =====\n", g, vstr);
	} else if (run_batch) {
		itest_run_summary();
		printk(RUN_TAG "===== batch done -> %s =====\n", vstr);
	} else {
		/* 单个组：对面 target 的结论已经并进这一行（失败端与首要原因由
		 * 逻辑清单逐条给出），不再单列 target 统计 —— 那会让同一次执行
		 * 在一屏里被数两遍。 */
		printk(RUN_TAG "===== '%s' done -> %s =====\n", g, vstr);
	}
	/* 运输层细节（跑了几套件 / 物理 pass·fail）不进结论，也不出本核串口。 */

	return verdict;
}

int itest_run_group(const char *group)
{
	const char *g = (group == NULL || group[0] == '\0') ? "all-local" : group;

	if (strcmp(g, "all") == 0) {
		return run_all_groups();
	}
	return run_group_impl(g);
}

void itest_run_summary(void)
{
#if defined(ITEST_PEER_SECONDARY)
	/* 逻辑清单只由交付核（cpu1）冻结；次核这一侧没有快照可打印，
	 * 也不该把“本核累计跑了多少”冒充成结论。 */
	return;
#else
	const char *vstr;

	/* 每个 group 一行（最近一次结果，未跑过的是 NOT RUN），外加一行本轮
	 * 结论。除此之外没有第二套输出：历史累计、earlier run、not-in-this-run
	 * 均不再存在。 */
	itest_logic_print_summary();

	switch (itest_logic_run_verdict()) {
	case ITEST_LOGIC_PASS:
		vstr = "PASS";
		break;
	case ITEST_LOGIC_FAIL:
		vstr = "FAIL";
		break;
	case ITEST_LOGIC_INCOMPLETE:
		vstr = "INCOMPLETE";
		break;
	default:
		vstr = "NOT RUN";
		break;
	}
	printk("[itest] this run -> %s\n", vstr);
#endif /* !ITEST_PEER_SECONDARY */
}
