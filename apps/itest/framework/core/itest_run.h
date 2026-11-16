/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Safe group runner for the integrated firmware.
 *
 * `ztest run-all` is unsafe on this board: the merged image contains eMMC
 * format, on-board NOR erase and boot-flash write tests. This layer decides
 * **what** runs and **on which core**:
 *
 *   The only executable unit is a catalog **parent group** (a selection_id).
 *   `itest run <selection_id>` runs that whole group; there is no suite
 *   prefix, no pack name and no single-case entry point.
 *
 * Selection shapes:
 *   <selection_id>  one parent group, every logical case in it
 *   all             both cores (cpu1 drives cpu2 first, then runs its own)
 *   all-local       this core only (also the no-argument `itest run`)
 *
 * Inside a group each **execution endpoint** (one catalog case row) is still
 * classified by its `class:` column, so the runner never starts a blocked or
 * dispatcher-driven suite by accident:
 *
 *   safe        - ordinary suite, runs in a batch
 *   peer        - needs the other core alive as a companion
 *   manual      - misconfigures protection or resets this hart: only runs
 *                 when its **parent group** is named (never in a batch)
 *   destructive - erase/format suites: only inside their parent group
 *   blocked     - writes the flash the XIP image runs from, never started
 *
 * The 34 I3C target suites are `peer` for display, but a batch never starts
 * them: they are dispatcher-driven and run only when the controller asks
 * (see dispatcher_driven()).
 */
#ifndef ITEST_RUN_H
#define ITEST_RUN_H

#include <stdbool.h>
#include <stdint.h>

/* itest_run_group() 的结论。0 之外都算不通过，但两者含义不同：
 *   FAIL       跑了，有真失败；
 *   INCOMPLETE 没跑全（缺核 / 零项 / 对核结果收不齐），绝不能显示成 PASS。 */
#define ITEST_RUN_PASS       0
#define ITEST_RUN_FAIL       1
#define ITEST_RUN_INCOMPLETE 2

enum itest_suite_class {
	ITEST_SUITE_SAFE = 0,
	ITEST_SUITE_DESTRUCTIVE,
	ITEST_SUITE_BLOCKED,
	ITEST_SUITE_PEER,
	ITEST_SUITE_MANUAL,
	/* 未在生成表里声明分类。这是一个“声明缺口”，不是运行时可以猜的东西：
	 * 它不会被任何批量（run all / run safe）选中，只有明确点名才跑；
	 * 若它出现在批量里，说明生成侧的 suite.yaml / 分类表漏了这一项。 */
	ITEST_SUITE_UNDECLARED,
};

void itest_run_list(void);
int  itest_run_group(const char *group);
void itest_run_summary(void);

/* True when this core would run at least one suite for `group` (a parent
 * selection_id, `all` or `all-local`).  An unknown name never matches:
 * "not a selection_id" is a command-line error, not an empty batch. */
bool itest_run_local_matches(const char *group);

/* Totals of the most recent itest_run_group() call on THIS core.  The peer
 * packs the same two numbers into its ACK so cpu1 can print a combined
 * summary (see itest_peer_request_run_ex). */
void itest_run_last_totals(uint32_t *pass, uint32_t *fail, int *suites);

/* Cumulative pass/fail/cases of the dispatcher-driven target suites on this
 * core.
 *
 * 仅作诊断（任务 8 后不再参与结论）：cpu1 的权威结论来自 `itest_rsync`
 * 逐 case 收齐的结果表 + `itest_res_agg` 的重组判定，不再用“跑前跑后取
 * 差值”的累计量比对。两者语义不同：累计量不能区分“本批没跑”与“本批跑了
 * 但结果丢了”。保留这两个接口是因为 ITEST_CTRL_TARGET_STATS 仍在枚举中，
 * 删它会改动控制消息的类型编号。 */
void itest_run_dispatcher_totals(uint32_t *pass, uint32_t *fail,
				 uint32_t *cases);

/* Number of dispatcher-driven suites registered on this core (a constant for
 * a given image). 诊断用途，同上。 */
uint32_t itest_run_dispatcher_suite_count(void);

#endif /* ITEST_RUN_H */
