/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 公共 ztest 适配层：用 stats 增量把每个用例的最终状态抄下来。
 * 契约与状态边界见 itest_casecap.h。
 *
 * 两核都用同一份实现：
 *   - 次核（结果发送端）拿 collect() 组一张表回传给 cpu1；
 *   - 主核（唯一权威输出端）拿 walk() 把本轮的逐 case 增量喂给逻辑清单，
 *     与对核报上来的帧走同一个入口、算同一个 case_id。
 * 两边共用同一套基线/增量规则，就不会出现“同一次执行两核读出不同结论”。
 */
#include "itest_casecap.h"

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <zephyr/ztest_test.h>

#include "itest_res_agg.h"

/* 身份串的两段。由 itest_app.cmake 从生成器注入，本文件不写死任何应用名。 */
#ifndef ITEST_APP_ID_STR
#define ITEST_APP_ID_STR "unknown-app"
#endif
#ifndef ITEST_CORE_ID_STR
#define ITEST_CORE_ID_STR "unknown-core"
#endif

/* 本核注册用例数的上限（快照表容量）。驱动测试全集实测约 300 条；
 * 超出时按"截断"处理，宁可判不完整也不丢某几条继续报 PASS。 */
#define ITEST_CASECAP_MAX 336

static uint32_t base_run[ITEST_CASECAP_MAX];
static uint32_t base_pass[ITEST_CASECAP_MAX];
static uint32_t base_skip[ITEST_CASECAP_MAX];
static bool base_truncated;
static bool armed;

/* 遍历顺序就是套件节点表的链接顺序：同一份镜像里稳定，快照两次一致即可，
 * 不依赖任何"序号"语义。基线只按这个顺序对齐。 */
static void cap_walk(void (*cb)(const char *suite, struct ztest_unit_test *t,
				void *arg), void *arg)
{
	for (struct ztest_suite_node *s = _ztest_suite_node_list_start;
	     s < _ztest_suite_node_list_end; s++) {
		struct ztest_unit_test *t = NULL;

		while ((t = z_ztest_get_next_test(s->name, t)) != NULL) {
			cb(s->name, t, arg);
		}
	}
}

/* 两核用同一段实现：直接遍历注册表实时计数。
 *
 * 旧实现的 secondary 快路是回快照里存的用例数，而快照只在 arm() 里赋值 ——
 * HELLO 发生在第一批 arm 之前，会把 0 报给 cpu1，cpu1 当时用
 * `cases == total - mine` 判身份，于是每批都被判不匹配。所以这里不能走
 * "快照"语义，必须是实时值。 */
uint32_t itest_casecap_registered_tests(void)
{
	uint32_t n = 0;

	for (struct ztest_suite_node *s = _ztest_suite_node_list_start;
	     s < _ztest_suite_node_list_end; s++) {
		struct ztest_unit_test *t = NULL;

		while ((t = z_ztest_get_next_test(s->name, t)) != NULL) {
			n++;
		}
	}
	return n;
}

bool itest_casecap_armed(void)
{
	return armed;
}

void itest_casecap_disarm(void)
{
	armed = false;
}

struct arm_ctx {
	uint16_t idx;
};

static void arm_cb(const char *suite, struct ztest_unit_test *t, void *arg)
{
	struct arm_ctx *ctx = arg;

	ARG_UNUSED(suite);
	if (ctx->idx >= ITEST_CASECAP_MAX) {
		base_truncated = true;
		return;
	}
	base_run[ctx->idx] = t->stats->run_count;
	base_pass[ctx->idx] = t->stats->pass_count;
	base_skip[ctx->idx] = t->stats->skip_count;
	ctx->idx++;
}

/* 记录本批开始时刻的 stats 基线。两核都会调用：次核在 START_GROUP 处，
 * 主核在 run_group_impl() 进入循环之前。之后的增量一律相对这份基线。 */
int itest_casecap_arm(uint32_t run_id)
{
	struct arm_ctx ctx = { .idx = 0 };

	ARG_UNUSED(run_id);
	base_truncated = false;
	armed = false;

	cap_walk(arm_cb, &ctx);
	armed = true;
	return 0;
}

/* 一次遍历同时服务两种消费方式：
 *   out != NULL -> 填数组（次核回传结果表）
 *   cb  != NULL -> 逐条回调（主核喂逻辑清单，省一张 160 条的中间表）
 * 两者互斥；out 模式受 max 限制，cb 模式不设上限（逻辑清单自己按生成表
 * 丢弃不属于任何逻辑测试的 id）。 */
struct collect_ctx {
	struct itest_casecap_entry *out;
	void (*cb)(const struct itest_casecap_entry *e, void *arg);
	void *cb_arg;
	uint16_t max;
	uint16_t n;
	bool truncated;
	uint16_t idx;
};

static uint8_t status_of(uint32_t d_run, uint32_t d_pass, uint32_t d_fail,
			 uint32_t d_skip, uint16_t *reason)
{
	if (d_run == 0) {
		return ITEST_RES_NOT_RUN;
	}
	if (d_fail != 0) {
		*reason = ITEST_RES_R_ASSERT;
		return ITEST_RES_FAIL;
	}
	if (d_pass != 0) {
		*reason = ITEST_RES_R_NONE;
		return ITEST_RES_PASS;
	}
	if (d_skip != 0) {
		*reason = ITEST_RES_R_SKIPPED;
		return ITEST_RES_SKIP;
	}
	/* 跑了但三个计数都没动：只可能是被 ztest 判成 SKIP 且没记账，
	 * 或 stats 被外部清零。按 NOT_RUN 上报，绝不按 PASS。 */
	*reason = ITEST_RES_R_NOT_RUN;
	return ITEST_RES_NOT_RUN;
}

/* 单用例套件（I3C target 那 34 项）：生成器无法从源码里稳定枚举用例名时，
 * 两侧统一用 "*" 作为规范 token。判据是"该套件只注册了一个用例"，
 * 与用例叫什么无关，所以两侧一定得出同一个 case_id。 */
static bool suite_is_single(const char *suite)
{
	struct ztest_unit_test *t = NULL;
	int n = 0;

	while ((t = z_ztest_get_next_test(suite, t)) != NULL) {
		n++;
		if (n > 1) {
			return false;
		}
	}
	return n == 1;
}

/* 产出一条结果：数组模式写进 out[]，回调模式直接交给调用方。 */
static void emit(struct collect_ctx *ctx, const char *suite, const char *test,
		 uint32_t case_id, uint8_t status, uint16_t reason,
		 uint8_t flags)
{
	struct itest_casecap_entry *e;

	if (ctx->cb != NULL) {
		struct itest_casecap_entry one;

		one.rec.case_id = case_id;
		one.rec.status = status;
		one.rec.flags = flags;
		one.rec.reason = reason;
		one.suite = suite;
		one.test = test;
		ctx->cb(&one, ctx->cb_arg);
		ctx->n++;
		return;
	}

	if (ctx->n >= ctx->max) {
		ctx->truncated = true;
		return;
	}
	e = &ctx->out[ctx->n];
	e->rec.case_id = case_id;
	e->rec.status = status;
	e->rec.flags = flags;
	e->rec.reason = reason;
	e->suite = suite;
	e->test = test;
	ctx->n++;
}

static void collect_cb(const char *suite, struct ztest_unit_test *t, void *arg)
{
	struct collect_ctx *ctx = arg;
	uint32_t cur_run = t->stats->run_count;
	uint32_t cur_pass = t->stats->pass_count;
	uint32_t cur_skip = t->stats->skip_count;
	uint32_t b_run = 0, b_pass = 0, b_skip = 0;
	uint32_t d_run, d_pass, d_skip, d_fail;
	uint16_t reason = ITEST_RES_R_NONE;
	uint8_t status;
	const char *token;
	uint8_t flags = 0;

	if (ctx->idx < ITEST_CASECAP_MAX) {
		b_run = base_run[ctx->idx];
		b_pass = base_pass[ctx->idx];
		b_skip = base_skip[ctx->idx];
	} else {
		/* 快照被截断：没有基线就无法算增量，只能把这一条当"不确定"，
		 * 让上层判不完整，而不是拿累计值冒充本次结果。 */
		ctx->truncated = true;
		ctx->idx++;
		return;
	}
	ctx->idx++;

	d_run = (cur_run >= b_run) ? (cur_run - b_run) : cur_run;
	d_pass = (cur_pass >= b_pass) ? (cur_pass - b_pass) : cur_pass;
	d_skip = (cur_skip >= b_skip) ? (cur_skip - b_skip) : cur_skip;
	/* fail 由 run/pass/skip 推出（ztest 对三者各记一次）。 */
	d_fail = (d_run > d_pass + d_skip) ? (d_run - d_pass - d_skip) : 0u;

	if (d_run == 0) {
		return; /* 本次没执行：不产出条目（缺片由 CPU1 的权威表判） */
	}

	if (suite_is_single(suite)) {
		token = ITEST_CASE_TOKEN_ANY;
		flags |= ITEST_RES_CF_SYNTHETIC;
	} else {
		token = t->name;
	}
	status = status_of(d_run, d_pass, d_fail, d_skip, &reason);
	if (status == ITEST_RES_NOT_RUN && d_run != 0) {
		flags |= ITEST_RES_CF_ZERO;
	}
	if (status == ITEST_RES_FAIL) {
		/* LOCAL(810) diagnostic: the peer console is otherwise quiet, and a
		 * FAIL here with every suite printing PASS means the delta math is
		 * off -- show the numbers instead of guessing. */
		printk("[itest-cpu2] casecap FAIL %s/%s run=%u pass=%u skip=%u\n",
		       suite, token, (unsigned int)d_run, (unsigned int)d_pass,
		       (unsigned int)d_skip);
	}

	emit(ctx, suite, token,
	     itest_res_case_id(ITEST_APP_ID_STR, ITEST_CORE_ID_STR, suite,
			       token),
	     status, reason, flags);
}

/* True while some registered test has started but not accounted a result
 * (run_count > pass + skip).  A deliberately failing test also stays in that
 * state, hence the caller's bounded wait. */
static void midrun_cb(const char *suite, struct ztest_unit_test *t, void *arg)
{
	bool *busy = arg;

	ARG_UNUSED(suite);
	if (t->stats == NULL) {
		return;
	}
	if (t->stats->run_count > (t->stats->pass_count + t->stats->skip_count)) {
		*busy = true;
	}
}

/* Wait (bounded) until no suite is mid-run, so a result table built right
 * after FINISH cannot capture "run=1, pass=0" for a suite that is still
 * executing.  Observed as an intermittent target-side FAIL of
 * write_stop_read_32 in back-to-back i3c runs. */
void itest_casecap_settle(uint32_t max_ms)
{
	uint32_t deadline = k_uptime_get_32() + max_ms;

	for (;;) {
		bool busy = false;

		cap_walk(midrun_cb, &busy);
		if (!busy) {
			return;
		}
		if ((int32_t)(k_uptime_get_32() - deadline) >= 0) {
			return;
		}
		k_msleep(5);
	}
}

uint16_t itest_casecap_collect(struct itest_casecap_entry *out, uint16_t max,
			       bool *truncated)
{
	struct collect_ctx ctx = {
		.out = out,
		.max = max,
	};

	if (truncated != NULL) {
		*truncated = false;
	}
	if (!armed || out == NULL) {
		if (truncated != NULL) {
			*truncated = true;
		}
		return 0;
	}
	ctx.truncated = base_truncated;
	cap_walk(collect_cb, &ctx);
	if (truncated != NULL) {
		*truncated = ctx.truncated;
	}
	return ctx.n;
}

void itest_casecap_walk(void (*cb)(const struct itest_casecap_entry *e,
				   void *arg), void *arg)
{
	struct collect_ctx ctx = {
		.cb = cb,
		.cb_arg = arg,
	};

	/* 未 arm（不属于任何一轮）时没有基线，增量没有意义：宁可不产出，
	 * 让逻辑清单保持“本轮没涉及”，也不拿累计值造结论。 */
	if (cb == NULL || !armed) {
		return;
	}
	ctx.truncated = base_truncated;
	cap_walk(collect_cb, &ctx);
}

/* 注册清单：只回答“这个镜像里有哪些用例”，不看 stats、不要求 arm。
 * token 归一规则与 collect_cb 完全一致，所以主核用同一份 case_id 就能
 * 对上编译期 catalog 的行。 */
struct inv_ctx {
	uint32_t *out;
	uint16_t max;
	uint16_t n;
	uint16_t total;
};

static void inv_cb(const char *suite, struct ztest_unit_test *t, void *arg)
{
	struct inv_ctx *ctx = arg;
	const char *token;

	ctx->total++;
	if (ctx->n >= ctx->max) {
		return;
	}
	token = suite_is_single(suite) ? ITEST_CASE_TOKEN_ANY : t->name;
	ctx->out[ctx->n++] = itest_res_case_id(ITEST_APP_ID_STR,
					       ITEST_CORE_ID_STR, suite, token);
}

uint16_t itest_casecap_inventory_ids(uint32_t *out, uint16_t max,
				     uint16_t *total)
{
	struct inv_ctx ctx = {
		.out = out,
		.max = max,
	};

	if (total != NULL) {
		*total = 0;
	}
	if (out == NULL || max == 0u) {
		return 0;
	}
	cap_walk(inv_cb, &ctx);
	if (total != NULL) {
		*total = ctx.total;
	}
	return ctx.n;
}
