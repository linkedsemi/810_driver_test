/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 父组 / 逻辑 case / 执行端的实现。契约见 itest_logic.h。
 *
 * 判定只看 catalog 的三级行与本轮收到的逐执行端结果：
 *   - 任一条执行端 FAIL                     -> 该逻辑 case FAIL
 *   - 逻辑 case 覆盖对核端点且运输不完整      -> INCOMPLETE（不看已收到几条）
 *   - 参与了但收到的条数少于 catalog 行数      -> INCOMPLETE（缺片）
 *   - 收到 SKIP / NOT_RUN                    -> INCOMPLETE
 *   - 本轮没碰过                             -> 不覆盖上一轮快照
 * 父组结论 = 组内逻辑 case 的最严结论；父组分数 = PASS 逻辑 case 数 / 逻辑
 * case 总数（不按执行端数，否则双端父组的分子分母会翻倍）。
 *
 * **快照**：只有冻结（freeze）时才把整组一次性落成“最近一次结果”，并带上
 * 本轮 run_id。summary 只读这份快照，所以它永远来自同一个 run 的完整一组，
 * 不会出现“上一批的 cpu1 + 这一批的 cpu2”这种拼接结果。
 *
 * 没有任何 kind 分支：service / 多角色 / 跨 boot 都由包内用例自己表达。
 */
#include "itest_logic.h"

#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>

#include "itest_inventory.h"
#include "itest_res_agg.h" /* 原因码文本（两核共用一份） */

/* 0 行的表（最小服务镜像）在 C 里无法声明成空数组：占位 1 槽，
 * 行数仍以生成宏为准，所有遍历都用宏限界而不是 ARRAY_SIZE。 */
#define GROUPS_N ((uint16_t)ITEST_CATALOG_GROUP_COUNT)
#define CASES_N  ((uint16_t)ITEST_CATALOG_CASE_COUNT)
#define PARENTS_N ((uint16_t)ITEST_CATALOG_PARENT_COUNT)
#define LOGIC_N  ((uint16_t)ITEST_CATALOG_LOGICAL_COUNT)
#define CAP1(n)  ((uint16_t)((n) > 0 ? (n) : 1))
#define GROUPS_CAP CAP1(ITEST_CATALOG_GROUP_COUNT)
#define CASES_CAP  CAP1(ITEST_CATALOG_CASE_COUNT)
#define PARENTS_CAP CAP1(ITEST_CATALOG_PARENT_COUNT)
#define LOGIC_CAP  CAP1(ITEST_CATALOG_LOGICAL_COUNT)

#if defined(ITEST_PEER_SECONDARY)
#define SELF_MASK ITEST_CAT_CPU2
#else
#define SELF_MASK ITEST_CAT_CPU1
#endif

#define CASE_NONE 0xFFu
#define LOGIC_NONE 0xFFu

/* ------------------------------------------------------------ catalog 展开 */

#if ITEST_CATALOG_GROUP_COUNT > 0
#define ITEST_GROUP_ROW(i, label, pack, cmd, suites, budget, key) \
	{ (uint16_t)(i), label, pack, cmd, suites, (uint32_t)(budget), key },
static const struct itest_group groups[] = {
	ITEST_CATALOG_GROUPS(ITEST_GROUP_ROW)
};
#undef ITEST_GROUP_ROW
#else
static const struct itest_group groups[] = {
	{ 0u, "", "", "", "", 0u, "" }
};
#endif

#if ITEST_CATALOG_PARENT_COUNT > 0
#define ITEST_PARENT_ROW(sel, grp, sid, pks, budget, logical, endpoints, full) \
	{ (uint16_t)(sel), (uint16_t)(grp), sid, pks, (uint32_t)(budget), \
	  (uint16_t)(logical), (uint16_t)(endpoints), (uint8_t)(full) },
static const struct itest_parent parents[] = {
	ITEST_CATALOG_PARENTS(ITEST_PARENT_ROW)
};
#undef ITEST_PARENT_ROW
#else
static const struct itest_parent parents[] = {
	{ 0u, 0u, "", "", 0u, 0u, 0u, 0u }
};
#endif

#if ITEST_CATALOG_LOGICAL_COUNT > 0
#define ITEST_LOGICAL_ROW(i, grp, key, category, endpoints, cases, full) \
	{ (uint16_t)(i), (uint16_t)(grp), key, category, (uint16_t)(endpoints), \
	  (uint16_t)(cases), (uint8_t)(full) },
static const struct itest_logical logicals[] = {
	ITEST_CATALOG_LOGICAL_CASES(ITEST_LOGICAL_ROW)
};
#undef ITEST_LOGICAL_ROW
#else
static const struct itest_logical logicals[] = {
	{ 0u, 0u, "", "", 0u, 0u, 0u }
};
#endif

#if ITEST_CATALOG_CASE_COUNT > 0
#define ITEST_CASE_ROW(id, grp, cpu, suite, test, klass, flags, key) \
	{ (uint32_t)(id), (uint16_t)(grp), (uint8_t)(cpu), suite, test, klass, \
	  (uint8_t)(flags), key },
static const struct itest_case cases[] = {
	ITEST_CATALOG_CASES(ITEST_CASE_ROW)
};
#undef ITEST_CASE_ROW
#else
static const struct itest_case cases[] = {
	{ 0u, 0u, 0u, "", "", "", 0u, "" }
};
#endif

#if ITEST_CATALOG_OFF_COUNT > 0
#define ITEST_OFF_ROW(name) name,
static const char *const off_names[] = {
	ITEST_CATALOG_OFF(ITEST_OFF_ROW)
};
#undef ITEST_OFF_ROW
#define OFF_N ((uint16_t)ITEST_CATALOG_OFF_COUNT)
#else
static const char *const off_names[] = { "" };
#define OFF_N ((uint16_t)0)
#endif

/* ------------------------------------------------- 对核清单裁剪候选行 */
/*
 * 生成器拿不到对核真实登记时，对核执行端只是按 packs.cmake + suite.yaml
 * 静态枚举出的候选（ITEST_CAT_CANDIDATE）。这个镜像组合里它到底存不存在，
 * 由次核启动后公布的注册清单回答：
 *   - 清单就绪：候选行必须在清单里，否则视为不存在（不进 mask / 不进退
 *     期待集 / 不进 list）；
 *   - 清单不可用：按存在处理 —— 协商失败不能裁掉真实用例，缺片仍由结果流
 *     或期待集的 OPTIONAL 位兜底。
 * 非候选行（本核行，或拿得到对核登记时的对核行）永远存在。
 */
static bool case_active(uint16_t i)
{
#if defined(ITEST_PEER_SECONDARY)
	ARG_UNUSED(i);
	return true; /* 次核的 catalog 只有自己的行，没有候选 */
#else
	if ((cases[i].flags & ITEST_CAT_CANDIDATE) == 0u) {
		return true;
	}
	if (!itest_inventory_ready()) {
		return true;
	}
	return itest_inventory_has(cases[i].id);
#endif
}

/* --------------------------------------------------------------- 本轮状态 */
/*
 * 主次核编译边界：次核只做只读 catalog 查询（selector -> 父组、预算、
 * 行数）与本地执行，没有“本轮判定 / 对核运输”这些运行状态。
 * cur_* / armed / snap_case / remote_note / run_* / frozen 只被主核的判定
 * 与输出使用，在次核镜像里不参与编译——否则链接后全是未使用告警。
 * snap_logical 保留，仅供共享的只读 accessor 维持 API 形状（次核不冻结）。
 */
#if !defined(ITEST_PEER_SECONDARY)

struct case_state {
	uint8_t status; /* enum itest_res_status；CASE_NONE = 未记录 */
	uint16_t reason;
};

static struct case_state cur_case[CASES_CAP];
/* 父组是否参与了本轮（套件已启动 / 收到过它的任一执行端 / 对核期待里
 * 承诺过）。没有它就无法把“本轮没涉及”与“参与了却一条结果都没回来”
 * 分开 —— 后者是缺片，不能读成通过。 */
static uint8_t armed[GROUPS_CAP];

/* 本轮逐逻辑 case 的结论（freeze 时整组抄进 snap_*）。 */
static struct itest_logic_logical_state cur_logical[LOGIC_CAP];
/* 快照里每个执行端的原始状态（只被 endpoint_status 读取）。 */
static uint8_t snap_case[CASES_CAP];

/* 对核整体运输结论：只在本轮开过会话时写。 */
struct remote_note {
	uint8_t has;
	uint8_t ok;
	uint16_t reason;
};
static struct remote_note remote_note[GROUPS_CAP];

static uint32_t cur_run;
static uint32_t last_run;
static uint32_t run_seq;
static uint8_t run_verdict = ITEST_LOGIC_NOT_RUN;
static bool frozen;

#endif /* !ITEST_PEER_SECONDARY */

static struct itest_logic_latest latest[GROUPS_CAP];
/* 最近一次整组快照里的逻辑 case 结论（只有主核冻结时写）。 */
static struct itest_logic_logical_state snap_logical[LOGIC_CAP];

/* 执行端行 -> 逻辑 case 下标（按 (group, key) 匹配，懒初始化）。 */
static uint16_t case_logical[CASES_CAP];
static bool mapped;

static bool latest_inited;

/* 零初始化的 verdict 恰好等于 ITEST_LOGIC_PASS（0），所以“还没跑过”不能
 * 靠静态零值表达：首次访问时显式落成 NOT RUN。 */
static void latest_ensure(void)
{
	if (latest_inited) {
		return;
	}
	latest_inited = true;
	for (uint16_t g = 0; g < GROUPS_N; g++) {
		latest[g].verdict = ITEST_LOGIC_NOT_RUN;
		latest[g].mask = itest_logic_group_mask(g);
		latest[g].reason = (uint16_t)ITEST_RES_R_NONE;
		latest[g].suite = NULL;
		latest[g].run = 0u;
		latest[g].pass = 0u;
		latest[g].total = 0u;
	}
}

/* 执行端 -> 逻辑 case 的归属：两个核都要能用（次核的 handle_start 也要
 * 按 selector 反查父组，逐 case 记账同理）。匹配只用 (group, key) 两列。 */
static void map_ensure(void)
{
	if (mapped) {
		return;
	}
	mapped = true;
	for (uint16_t i = 0; i < CASES_N; i++) {
		case_logical[i] = LOGIC_NONE;
		for (uint16_t l = 0; l < LOGIC_N; l++) {
			if (logicals[l].group == cases[i].group &&
			    strcmp(logicals[l].key, cases[i].key) == 0) {
				case_logical[i] = l;
				break;
			}
		}
	}
}

/* ---------------------------------------------------------------- 小工具 */

#if !defined(ITEST_PEER_SECONDARY)
static const char *logic_reason_str(uint16_t reason)
{
	switch (reason) {
	case ITEST_LOGIC_R_MISSING:
		return "missing result";
	case ITEST_LOGIC_R_TRANSPORT:
		return "cpu2 result transport incomplete";
	default:
		return itest_res_reason_str(reason);
	}
}

static const char *verdict_str(uint8_t verdict)
{
	switch (verdict) {
	case ITEST_LOGIC_PASS:
		return "PASS";
	case ITEST_LOGIC_FAIL:
		return "FAIL";
	case ITEST_LOGIC_INCOMPLETE:
		return "INCOMPLETE";
	default:
		return "NOT RUN";
	}
}

/* 端点集合的文字形状：只有三种组合，不再逐端点罗列。 */
static const char *mask_str(uint8_t mask)
{
	switch (mask) {
	case ITEST_CAT_CPU1:
		return "cpu1";
	case ITEST_CAT_CPU2:
		return "cpu2";
	case ITEST_CAT_BOTH:
		return "cpu1 <-> cpu2";
	default:
		return "-";
	}
}
#endif /* !ITEST_PEER_SECONDARY */

/* ------------------------------------------------------------- catalog 视图 */

uint16_t itest_logic_group_count(void)
{
	return GROUPS_N;
}

const struct itest_group *itest_logic_group(uint16_t index)
{
	return (index < GROUPS_N) ? &groups[index] : NULL;
}

uint16_t itest_logic_parent_count(void)
{
	return PARENTS_N;
}

const struct itest_parent *itest_logic_parent(uint16_t index)
{
	return (index < PARENTS_N) ? &parents[index] : NULL;
}

uint16_t itest_logic_logical_count(void)
{
	return LOGIC_N;
}

const struct itest_logical *itest_logic_logical(uint16_t index)
{
	return (index < LOGIC_N) ? &logicals[index] : NULL;
}

uint16_t itest_logic_case_count(void)
{
	return CASES_N;
}

const struct itest_case *itest_logic_case(uint16_t index)
{
	return (index < CASES_N) ? &cases[index] : NULL;
}

int itest_logic_parent_of_group(uint16_t group)
{
	for (uint16_t p = 0; p < PARENTS_N; p++) {
		if (parents[p].group == group) {
			return (int)p;
		}
	}
	return -1;
}

int itest_logic_group_by_selector(uint16_t selector)
{
	if (selector == 0u) {
		return -1; /* 0 = 无选择器，不会与任何父组对应 */
	}
	for (uint16_t p = 0; p < PARENTS_N; p++) {
		if (parents[p].selector == selector) {
			return (int)parents[p].group;
		}
	}
	return -1;
}

const struct itest_parent *itest_logic_parent_by_selector(uint16_t selector)
{
	if (selector == 0u) {
		return NULL; /* 0 = 无选择器，不会与任何父组对应 */
	}
	for (uint16_t p = 0; p < PARENTS_N; p++) {
		if (parents[p].selector == selector) {
			return &parents[p];
		}
	}
	return NULL;
}

uint32_t itest_logic_group_budget(uint16_t group)
{
	return (group < GROUPS_N) ? groups[group].budget_ms : 0u;
}

uint16_t itest_logic_logical_count_of_group(uint16_t group)
{
	uint16_t n = 0;

	for (uint16_t l = 0; l < LOGIC_N; l++) {
		if (logicals[l].group == group) {
			n++;
		}
	}
	return n;
}

/* 本父组的执行端行数（端点 mask 的“几条”。双端就是两倍）。 */
#if !defined(ITEST_PEER_SECONDARY)
static uint16_t endpoints_of_group(uint16_t group)
{
	uint16_t n = 0;

	for (uint16_t i = 0; i < CASES_N; i++) {
		if (cases[i].group == group && case_active(i)) {
			n++;
		}
	}
	return n;
}
#endif /* !ITEST_PEER_SECONDARY */

uint8_t itest_logic_group_mask(uint16_t index)
{
	uint8_t mask = 0;

	for (uint16_t i = 0; i < CASES_N; i++) {
		if (cases[i].group == index && case_active(i)) {
			mask |= cases[i].cpu;
		}
	}
	return mask;
}

bool itest_logic_case_active(uint16_t index)
{
	return (index < CASES_N) ? case_active(index) : false;
}

bool itest_logic_group_active(uint16_t index)
{
	if (index >= GROUPS_N) {
		return false;
	}
	for (uint16_t i = 0; i < CASES_N; i++) {
		if (cases[i].group == index && case_active(i)) {
			return true;
		}
	}
	return false;
}

const struct itest_case *itest_logic_case_of_suite(const char *suite)
{
	if (suite == NULL) {
		return NULL;
	}
	for (uint16_t i = 0; i < CASES_N; i++) {
		if (cases[i].cpu == SELF_MASK && case_active(i) &&
		    strcmp(cases[i].suite, suite) == 0) {
			return &cases[i];
		}
	}
	return NULL;
}

/* 名字 -> 父组下标：**只有**精确的 selection_id 算命中。
 *
 * 这里曾经还认三样东西（包命令、包名、套件名前缀），于是 `itest run i3c`
 * 与 `itest run i3c_t1` 都能开跑，同一个命令在 Shell / 本核循环 / 对核期待
 * 三处给出三个不同答案。父组是唯一可执行单元之后，这三条回退全部删掉：
 * 尾随字符、前缀、单 case 名都是“不认识的名字”，由调用方拒绝并且一帧不发。 */
int itest_logic_group_by_name(const char *name)
{
	if (name == NULL || name[0] == '\0') {
		return -1;
	}
	for (uint16_t g = 0; g < GROUPS_N; g++) {
		if (strcmp(groups[g].label, name) == 0) {
			return (int)g;
		}
	}
	return -1;
}

const char *itest_logic_members(const char *name)
{
	int g = itest_logic_group_by_name(name);

	return (g >= 0) ? groups[g].suites : NULL;
}

const struct itest_logic_latest *itest_logic_latest(uint16_t index)
{
	latest_ensure();
	return (index < GROUPS_N) ? &latest[index] : NULL;
}

const struct itest_logic_logical_state *itest_logic_logical_latest(
	uint16_t index)
{
	return (index < LOGIC_N) ? &snap_logical[index] : NULL;
}

/* ------------------------------------------------------------ 生命周期 */

void itest_logic_begin(uint32_t run_id)
{
	latest_ensure();
	map_ensure();
#if defined(ITEST_PEER_SECONDARY)
	ARG_UNUSED(run_id);
#else
	if (run_id == 0u || run_id == last_run) {
		run_id = (last_run != 0u) ? (last_run + 1u) : (++run_seq);
	}
	last_run = run_id;
	cur_run = run_id;

	memset(cur_case, CASE_NONE, sizeof(cur_case));
	memset(cur_logical, 0, sizeof(cur_logical));
	memset(armed, 0, sizeof(armed));
	memset(remote_note, 0, sizeof(remote_note));
	/* 端点 mask 是 catalog 的静态事实，与本轮结果无关。 */
	for (uint16_t g = 0; g < GROUPS_N; g++) {
		latest[g].mask = itest_logic_group_mask(g);
	}
	run_verdict = ITEST_LOGIC_NOT_RUN;
	frozen = false;
#endif
}

uint32_t itest_logic_next_run_id(void)
{
#if defined(ITEST_PEER_SECONDARY)
	return 0u;
#else
	if (++run_seq == 0u) {
		run_seq = 1u;
	}
	return run_seq;
#endif
}

uint32_t itest_logic_run_id(void)
{
#if defined(ITEST_PEER_SECONDARY)
	return 0u;
#else
	return cur_run;
#endif
}

void itest_logic_note_case(uint32_t case_id, uint8_t status, uint16_t reason)
{
#if defined(ITEST_PEER_SECONDARY)
	ARG_UNUSED(case_id);
	ARG_UNUSED(status);
	ARG_UNUSED(reason);
#else
	/* 同一个 case_id 可以出现在多行上（同核多角色）：必须遍历完，命中第一
	 * 条就 return 会让后面那条执行端永远拿不到结果。 */
	for (uint16_t i = 0; i < CASES_N; i++) {
		if (cases[i].id != case_id) {
			continue;
		}
		cur_case[i].status = status;
		cur_case[i].reason = reason;
		armed[cases[i].group] = 1u;
	}
#endif
}

void itest_logic_note_suite_started(const char *suite)
{
#if defined(ITEST_PEER_SECONDARY)
	ARG_UNUSED(suite);
#else
	if (suite == NULL) {
		return;
	}
	for (uint16_t i = 0; i < CASES_N; i++) {
		if (strcmp(cases[i].suite, suite) == 0) {
			armed[cases[i].group] = 1u;
		}
	}
#endif
}

void itest_logic_note_remote(int group, bool ok, uint16_t reason)
{
#if defined(ITEST_PEER_SECONDARY)
	ARG_UNUSED(group);
	ARG_UNUSED(ok);
	ARG_UNUSED(reason);
#else
	if (frozen) {
		return;
	}
	for (uint16_t g = 0; g < GROUPS_N; g++) {
		if (group >= 0 && (uint16_t)group != g) {
			continue;
		}
		remote_note[g].has = 1u;
		remote_note[g].ok = ok ? 1u : 0u;
		remote_note[g].reason = reason;
	}
#endif
}

/* ----------------------------------------------------------- case 判定 */

#if !defined(ITEST_PEER_SECONDARY)
/* 判定一条**逻辑 case**（它的全部执行端一起裁决）：
 *   - 任一执行端 FAIL                    -> FAIL（带首个失败套件）
 *   - 覆盖对核端点且对核运输不完整          -> INCOMPLETE
 *   - 收到的执行端条数少于 catalog         -> INCOMPLETE（缺片）
 *   - 收到 SKIP / NOT_RUN                -> INCOMPLETE
 *   - 全部 PASS                          -> PASS
 */
static void logical_eval(uint16_t l, uint8_t *verdict, uint16_t *reason,
			 const char **suite)
{
	bool has_fail = false;
	bool has_loose = false;
	bool has_remote = false;
	uint16_t fail_reason = ITEST_RES_R_ASSERT;
	uint16_t loose_reason = ITEST_LOGIC_R_MISSING;
	uint16_t expect = 0;
	uint16_t seen = 0;

	*verdict = ITEST_LOGIC_PASS;
	*reason = ITEST_RES_R_NONE;
	*suite = NULL;

	for (uint16_t i = 0; i < CASES_N; i++) {
		if (case_logical[i] != l) {
			continue;
		}
		/* 对核清单已明确说“这个镜像没有这条用例”：它不是本批的期待项。 */
		if (!case_active(i)) {
			continue;
		}
		/* 候选执行端（编译期静态枚举、次核可能没编入）：运输完整时它
		 * 缺席只说明"次核没有这条用例"，不参与期待集，也不算缺片。 */
		if (cur_case[i].status == CASE_NONE &&
		    (cases[i].flags & ITEST_CAT_CANDIDATE) != 0u &&
		    remote_note[logicals[l].group].has != 0u &&
		    remote_note[logicals[l].group].ok != 0u) {
			continue;
		}
		expect++;
		if (cases[i].cpu != SELF_MASK) {
			has_remote = true;
		}
		if (cur_case[i].status == CASE_NONE) {
			continue;
		}
		seen++;
		if (cur_case[i].status == ITEST_RES_FAIL) {
			if (!has_fail) {
				*suite = cases[i].suite;
				fail_reason = (cur_case[i].reason != 0u) ?
						      cur_case[i].reason :
						      (uint16_t)ITEST_RES_R_ASSERT;
			}
			has_fail = true;
		} else if (cur_case[i].status != ITEST_RES_PASS) {
			if (!has_loose) {
				*suite = cases[i].suite;
				loose_reason =
					(cur_case[i].status == ITEST_RES_SKIP) ?
						(uint16_t)ITEST_RES_R_SKIPPED :
						(uint16_t)ITEST_RES_R_NOT_RUN;
			}
			has_loose = true;
		}
	}

	if (expect == 0u) {
		/* 所有执行端都是"次核没编入的候选"：这条逻辑用例本批不存在，
		 * 按 NOT RUN 处理（group_eval 不计入总数）。真正的空逻辑 case
		 * （catalog 自身没有执行端）仍按 INCOMPLETE 报。 */
		*verdict = ITEST_LOGIC_NOT_RUN;
		*reason = ITEST_RES_R_NOT_RUN;
		return;
	}
	if (has_fail) {
		*verdict = ITEST_LOGIC_FAIL;
		*reason = fail_reason;
		return;
	}
	/* 对核端点：运输/身份/分片不完整时，已收到的那几条不能拼成 PASS。 */
	uint16_t lg = logicals[l].group;

	if (has_remote && remote_note[lg].has != 0u &&
	    remote_note[lg].ok == 0u) {
		*verdict = ITEST_LOGIC_INCOMPLETE;
		*reason = (remote_note[lg].reason != 0u) ? remote_note[lg].reason :
						       (uint16_t)ITEST_LOGIC_R_TRANSPORT;
		return;
	}
	if (seen < expect) {
		*verdict = ITEST_LOGIC_INCOMPLETE;
		*reason = ITEST_LOGIC_R_MISSING;
		return;
	}
	if (has_loose) {
		*verdict = ITEST_LOGIC_INCOMPLETE;
		*reason = loose_reason;
		return;
	}
}

/* 判定一个父组：逐逻辑 case 判定 + 汇总（PASS 数 / 总数）。
 * 结果同时写进 cur_logical[]，freeze 时整组抄进快照。
 * touched=false 表示本轮根本没涉及它（保留上一轮快照）。 */
static void group_eval(uint16_t g, uint8_t *verdict, uint16_t *reason,
		       const char **suite, uint16_t *pass_n, uint16_t *total_n,
		       bool *touched)
{
	bool any_fail = false;
	bool any_inc = false;
	bool seen = false;
	uint16_t pass = 0;
	uint16_t total = 0;

	*verdict = ITEST_LOGIC_PASS;
	*reason = ITEST_RES_R_NONE;
	*suite = NULL;

	/* 这个父组在当前镜像组合里不存在（全部执行端都是被清单裁掉的候选）：
	 * 不算“跑过”，也不保留任何分数。 */
	if (!itest_logic_group_active(g)) {
		*pass_n = 0;
		*total_n = 0;
		*touched = false;
		*verdict = ITEST_LOGIC_NOT_RUN;
		return;
	}

	for (uint16_t l = 0; l < LOGIC_N; l++) {
		if (logicals[l].group != g) {
			continue;
		}
		logical_eval(l, &cur_logical[l].verdict, &cur_logical[l].reason,
			     &cur_logical[l].suite);
		if (cur_logical[l].verdict == ITEST_LOGIC_NOT_RUN) {
			/* 全部执行端都是"次核没编入的候选"：不计入本组总数。 */
			continue;
		}
		total++;
		if (cur_logical[l].verdict == ITEST_LOGIC_PASS) {
			pass++;
		} else if (cur_logical[l].verdict == ITEST_LOGIC_FAIL) {
			if (!any_fail) {
				*suite = cur_logical[l].suite;
				*reason = cur_logical[l].reason;
			}
			any_fail = true;
		} else {
			if (!any_fail && !any_inc) {
				*suite = cur_logical[l].suite;
				*reason = cur_logical[l].reason;
			}
			any_inc = true;
		}
	}

	*pass_n = pass;
	*total_n = total;

	for (uint16_t i = 0; i < CASES_N; i++) {
		if (cases[i].group == g && cur_case[i].status != CASE_NONE) {
			seen = true;
			break;
		}
	}

	*touched = (armed[g] != 0u) || seen;
	if (!*touched) {
		*verdict = ITEST_LOGIC_NOT_RUN;
		return;
	}

	if (total == 0u) {
		*verdict = ITEST_LOGIC_INCOMPLETE;
		*reason = ITEST_LOGIC_R_MISSING;
		return;
	}
	if (any_fail) {
		*verdict = ITEST_LOGIC_FAIL;
		return;
	}
	if (any_inc) {
		*verdict = ITEST_LOGIC_INCOMPLETE;
		return;
	}
}

uint8_t itest_logic_group_current_verdict(uint16_t group)
{
	uint8_t verdict;
	uint16_t reason;
	const char *suite;
	uint16_t pass_n;
	uint16_t total_n;
	bool touched;

	if (group >= GROUPS_N) {
		return ITEST_LOGIC_NOT_RUN;
	}
	group_eval(group, &verdict, &reason, &suite, &pass_n, &total_n,
		   &touched);
	return touched ? verdict : ITEST_LOGIC_NOT_RUN;
}
#endif /* !ITEST_PEER_SECONDARY */

void itest_logic_freeze(void)
{
	latest_ensure();
	map_ensure();
#if defined(ITEST_PEER_SECONDARY)
	return;
#else
	bool any_fail = false;
	bool any_inc = false;
	bool any_pass = false;

	if (frozen) {
		return;
	}
	frozen = true;

	for (uint16_t g = 0; g < GROUPS_N; g++) {
		uint8_t v;
		uint16_t r;
		const char *s;
		uint16_t pass;
		uint16_t total;
		bool touched;

		group_eval(g, &v, &r, &s, &pass, &total, &touched);
		if (!touched) {
			/* 本轮没涉及：最近一次快照原样保留（run 字段也不动，
			 * 于是它永远指向“完整跑过它的那一批”）。 */
			continue;
		}
		latest[g].verdict = v;
		latest[g].mask = itest_logic_group_mask(g);
		latest[g].reason = r;
		latest[g].suite = s;
		latest[g].run = cur_run;
		latest[g].pass = pass;
		latest[g].total = total;

		/* 整组一次性快照：逻辑 case 结论与执行端状态都来自同一个
		 * cur_*，不跨批拼接。 */
		for (uint16_t l = 0; l < LOGIC_N; l++) {
			if (logicals[l].group == g) {
				snap_logical[l] = cur_logical[l];
			}
		}
		for (uint16_t i = 0; i < CASES_N; i++) {
			if (cases[i].group == g) {
				snap_case[i] = cur_case[i].status;
			}
		}

		if (v == ITEST_LOGIC_FAIL) {
			any_fail = true;
		} else if (v == ITEST_LOGIC_INCOMPLETE) {
			any_inc = true;
		} else if (v == ITEST_LOGIC_PASS) {
			any_pass = true;
		}
	}

	if (any_fail) {
		run_verdict = ITEST_LOGIC_FAIL;
	} else if (any_inc) {
		run_verdict = ITEST_LOGIC_INCOMPLETE;
	} else if (any_pass) {
		run_verdict = ITEST_LOGIC_PASS;
	} else {
		run_verdict = ITEST_LOGIC_NOT_RUN;
	}
#endif
}

uint8_t itest_logic_run_verdict(void)
{
#if defined(ITEST_PEER_SECONDARY)
	return ITEST_LOGIC_NOT_RUN;
#else
	return run_verdict;
#endif
}

/* ----------------------------------------------------------- 名字解析 */

enum itest_name_state itest_logic_name_state(const char *name)
{
	bool local = false;
	int g;

	if (name == NULL || name[0] == '\0') {
		return ITEST_NAME_UNKNOWN;
	}

	/* 只有精确的 selection_id 才算认识：父组是唯一可执行单元。 */
	g = itest_logic_group_by_name(name);
	if (g >= 0) {
		/* 运行期清单确认两边都没有这个组：它不是“对核的”，而是不存在。 */
		if (!itest_logic_group_active((uint16_t)g)) {
			return ITEST_NAME_UNKNOWN;
		}
		for (uint16_t i = 0; i < CASES_N; i++) {
			if (cases[i].group == (uint16_t)g &&
			    cases[i].cpu == SELF_MASK && case_active(i)) {
				local = true;
				break;
			}
		}
		return local ? ITEST_NAME_LOCAL : ITEST_NAME_REMOTE;
	}

	for (uint16_t i = 0; i < OFF_N; i++) {
		if (strcmp(off_names[i], name) == 0) {
			return ITEST_NAME_DISABLED;
		}
	}
	return ITEST_NAME_UNKNOWN;
}

/* --------------------------------------------------------------- 输出 */

/* 一个端点（核）在快照里的状态：pass / fail / missing / not run。
 * 只用于“必需端点状态”的短标注，不参与判定。 */
#if !defined(ITEST_PEER_SECONDARY)
static const char *endpoint_status(uint16_t g, uint8_t bit)
{
	bool any = false;
	bool fail = false;
	bool missing = false;
	bool loose = false;

	for (uint16_t i = 0; i < CASES_N; i++) {
		if (cases[i].group != g || cases[i].cpu != bit) {
			continue;
		}
		/* 被运行期清单裁掉的候选行不属于这个镜像组合：不能因为它没有
		 * 结果就把端点标成 missing。 */
		if (!case_active(i)) {
			continue;
		}
		any = true;
		if (snap_case[i] == CASE_NONE) {
			missing = true;
		} else if (snap_case[i] == ITEST_RES_FAIL) {
			fail = true;
		} else if (snap_case[i] != ITEST_RES_PASS) {
			loose = true;
		}
	}
	if (!any) {
		return NULL;
	}
	if (fail) {
		return "fail";
	}
	if (missing) {
		return "missing";
	}
	if (loose) {
		return "not run";
	}
	return "pass";
}
#endif /* !ITEST_PEER_SECONDARY */

/* 组的执行类标注：manual / destructive / blocked 的组不会被 `itest run all`
 * 调度，必须在 list 里显式标出来，并提示怎么手动跑、去哪儿看结果。
 * 只被主核的 print_list 使用，次核 TU 里必须裁掉（否则 -Wunused-function）。 */
#if !defined(ITEST_PEER_SECONDARY)
static void group_class_tag(uint16_t g, char *buf, size_t n)
{
	bool manual = false;
	bool destructive = false;
	bool blocked = false;

	for (uint16_t i = 0; i < CASES_N; i++) {
		const char *k;

		if (cases[i].group != g || !case_active(i)) {
			continue;
		}
		k = cases[i].klass;
		if (k == NULL) {
			continue;
		}
		if (strcmp(k, "manual") == 0) {
			manual = true;
		} else if (strcmp(k, "destructive") == 0) {
			destructive = true;
		} else if (strcmp(k, "blocked") == 0) {
			blocked = true;
		}
	}

	if (blocked) {
		(void)snprintf(buf, n, "  [blocked: never run]");
	} else if (manual && destructive) {
		(void)snprintf(buf, n, "  [manual+destructive]");
	} else if (manual) {
		(void)snprintf(buf, n, "  [manual]");
	} else if (destructive) {
		(void)snprintf(buf, n, "  [destructive]");
	} else {
		buf[0] = '\0';
	}
}
#endif /* !ITEST_PEER_SECONDARY */

void itest_logic_print_list(void)
{
#if defined(ITEST_PEER_SECONDARY)
	return;
#else
	bool any_special = false;

	/* 每个**父组**一行：名字就是 `itest run <name>` 唯一接受的写法。 */
	printk("[itest] tests (itest run <selection_id>):\n");
	for (uint16_t g = 0; g < GROUPS_N; g++) {
		char cls[48];

		/* 一行 = 一个 selection_id。两核都有同一个组也只有这一行；被
		 * 运行期清单确认“两边都没有”的组才整行消失。 */
		if (!itest_logic_group_active(g)) {
			continue;
		}
		group_class_tag(g, cls, sizeof(cls));
		if (cls[0] != '\0') {
			any_special = true;
		}
		printk("[itest]   %-26s %-14s %u logical / %u endpoint(s)%s%s\n",
		       groups[g].label, mask_str(itest_logic_group_mask(g)),
		       (unsigned int)itest_logic_logical_count_of_group(g),
		       (unsigned int)endpoints_of_group(g),
		       (groups[g].key[0] != '\0') ? "  [protocol key]" : "",
		       cls);
	}
	if (any_special) {
		printk("[itest] 注意：[manual]/[destructive] 组不进 run all；"
		       "请单独 'itest run <id>'，看本串口 PASS/FAIL 与 summary"
		       "（destructive 会复位板子）\n");
	}
	for (uint16_t i = 0; i < OFF_N; i++) {
		printk("[itest] not enabled in this selection: %s\n",
		       off_names[i]);
	}
#endif
}

void itest_logic_print_summary(void)
{
#if defined(ITEST_PEER_SECONDARY)
	return;
#else
	uint16_t pass = 0;
	uint16_t fail = 0;
	uint16_t inc = 0;
	uint16_t notrun = 0;

	latest_ensure();
	map_ensure();

	for (uint16_t g = 0; g < GROUPS_N; g++) {
		/* 当前镜像组合里不存在的父组不参与统计（与 list 同一判据）。 */
		if (!itest_logic_group_active(g)) {
			continue;
		}
		switch (latest[g].verdict) {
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

	/* 汇总前后各加一条 ====== 分隔线并各留一个空行：summary 往往紧跟在上一轮
	 * 批跑/用例输出的最后一行后面，不隔开时人读和抓取脚本都容易把它当成
	 * 上一组的一部分。 */
	printk("\n==================== itest summary ====================\n");
	if (!itest_inventory_ready()) {
		/* 清单没取到 = 对核候选行没有裁剪：这里留一条可见记录，避免
		 * “清单真的就这么大”和“协商失败”在事后无法区分。 */
		printk("[itest] note: peer inventory unavailable; peer candidate "
		       "rows were not trimmed\n");
	}
	printk("[itest] summary: pass=%u fail=%u incomplete=%u not run=%u\n",
	       (unsigned int)pass, (unsigned int)fail, (unsigned int)inc,
	       (unsigned int)notrun);

	for (uint16_t g = 0; g < GROUPS_N; g++) {
		const struct itest_logic_latest *l = &latest[g];
		char row[192];
		size_t n;

		if (!itest_logic_group_active(g)) {
			continue;
		}
		if (l->verdict == ITEST_LOGIC_NOT_RUN) {
			/* 没有快照就没有分数：0/0 会被误读成“跑了但零个”。 */
			printk("[itest]   %-26s %s\n", groups[g].label,
			       verdict_str(l->verdict));
			continue;
		}
		/* 父组一行：判定 + PASS 逻辑 case 数 / 逻辑 case 总数。
		 *
		 * 整行先在缓冲区拼好、再一次 printk：分段 printk 会让日志捕获
		 * 把“一行”拆成多条记录，也会和另一条并发输出交错。 */
		n = (size_t)snprintf(row, sizeof(row),
				     "[itest]   %-26s %-10s %u/%u",
				     groups[g].label, verdict_str(l->verdict),
				     (unsigned int)l->pass,
				     (unsigned int)l->total);
		if (n >= sizeof(row)) {
			n = sizeof(row) - 1u;
		}
		if (l->verdict != ITEST_LOGIC_PASS) {
			/* 必需端点状态：谁没好，一眼能看出是 cpu1 还是 cpu2。 */
			if ((l->mask & ITEST_CAT_CPU1) != 0u) {
				const char *st = endpoint_status(g, ITEST_CAT_CPU1);

				if (st != NULL) {
					n += (size_t)snprintf(row + n,
							      sizeof(row) - n,
							      " cpu1=%s", st);
				}
			}
			if ((l->mask & ITEST_CAT_CPU2) != 0u) {
				const char *st = endpoint_status(g, ITEST_CAT_CPU2);

				if (st != NULL) {
					n += (size_t)snprintf(row + n,
							      sizeof(row) - n,
							      " cpu2=%s", st);
				}
			}
			if (n >= sizeof(row)) {
				n = sizeof(row) - 1u;
			}
		}
		printk("%s\n", row);

		/* 只展开 FAIL / INCOMPLETE 的逻辑 case：PASS 的细节没有信息量。 */
		if (l->verdict == ITEST_LOGIC_PASS) {
			continue;
		}
		for (uint16_t li = 0; li < LOGIC_N; li++) {
			const struct itest_logic_logical_state *ls =
				&snap_logical[li];

			if (logicals[li].group != g ||
			    ls->verdict == ITEST_LOGIC_PASS ||
			    ls->verdict == ITEST_LOGIC_NOT_RUN) {
				continue;
			}
			/* 同样一行一次 printk（reason / suite 不另开一条）。 */
			if (ls->suite != NULL) {
				printk("[itest]     %-24s %-10s reason=%s suite=%s\n",
				       logicals[li].key,
				       verdict_str(ls->verdict),
				       logic_reason_str(ls->reason), ls->suite);
			} else {
				printk("[itest]     %-24s %-10s reason=%s\n",
				       logicals[li].key,
				       verdict_str(ls->verdict),
				       logic_reason_str(ls->reason));
			}
		}
	}

	printk("======================================================\n\n");
#endif
}
