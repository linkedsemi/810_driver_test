/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 公共 ztest 适配层：把"每个用例的最终状态"抄成一张可传输的表。
 *
 * 采集点为什么在**组结束之后**，而不是 after_each / 规则钩子：
 * ------------------------------------------------------------------
 * ztest 的 `run_test_rules`(is_before=false) 在 `ztest.c` 里是
 * **先**跑规则、**后**把结果累加进 `test->stats`
 * （见 ztest.c:711 vs :860-866），所以任何 after_each 钩子读到的都是
 * 上一轮的数字。真正的最终判定是 `get_final_test_result()`（ztest.c:738），
 * 它只把结论交给 `Z_TC_END_RESULT` 和 stats。因此**唯一可靠、且不需要改
 * 内核**的采集点是：套件返回之后，比对 `struct ztest_unit_test.stats` 的
 * 增量。
 *
 * 这个办法顺带解决了最大的一个坑：I3C target 的 34 个套件不是由批量运行
 * 器启动的，而是厂家 dispatcher 收到总线 test-id 后直接调
 * `z_ztest_run_test_suite()`。任何"在 runner 里记账"的方案都会漏掉它们，
 * 而 stats 增量对"谁启动的"完全不敏感 —— 厂家测试主体里一行 MBOX 代码
 * 都不用加。
 *
 * 能捕获的状态边界（必须如实说明）：
 *   - PASS / FAIL / SKIP：来自 ztest 定稿的 stats，可信；
 *   - NOT_RUN：本层不产出。一次都没执行的用例在 stats 上没有增量，
 *     由 CPU1 用权威表判"缺片"-> INCOMPLETE；
 *   - 卡死（用例不返回）：stats 没有增量，本层看不到。表现为 CPU1 侧
 *     组超时 -> TIMEOUT/INCOMPLETE，而不是一条假 PASS；
 *   - 一个用例执行期间又并发跑了别的套件：增量会归到各自的 test 上，
 *     不受影响（stats 是 per-test 的）。
 */
#ifndef ITEST_CASECAP_H
#define ITEST_CASECAP_H

#include <stdbool.h>
#include <stdint.h>

#include "itest_res_proto.h"

/* 一条采集结果：线上只发 rec，suite/test 只留在本核打印。 */
struct itest_casecap_entry {
	struct itest_res_case rec;
	const char *suite;
	const char *test;
};

/* 记录"本批开始时刻"的 stats 快照。两核都会调用（次核在 START_GROUP，
 * 主核在进入本轮循环之前）。返回 0，或 -ENOSPC（注册用例数超过本地容量，
 * *truncated 之后仍然可用）。 */
int itest_casecap_arm(uint32_t run_id);

/* 组已定稿：按增量产出本批执行的用例。返回条数；*truncated 为 true 表示
 * 超过 max 或本地容量，结果必须按不完整处理。 */
/* 等所有套件的 ztest 计数落定（有 run 无 pass 即视为仍在跑），最多 max_ms。 */
void itest_casecap_settle(uint32_t max_ms);

uint16_t itest_casecap_collect(struct itest_casecap_entry *out, uint16_t max,
			       bool *truncated);

/* 同上，但逐条回调而不是填数组（主核把本轮增量直接喂给逻辑清单）。
 * 与 collect() 同源同规则，不设条数上限；未 arm 时不产出任何条目。 */
void itest_casecap_walk(void (*cb)(const struct itest_casecap_entry *e,
				   void *arg), void *arg);

bool itest_casecap_armed(void);
void itest_casecap_disarm(void);

/* 本核注册的用例总数（用于日志与"零执行"判据）。 */
uint32_t itest_casecap_registered_tests(void);

/* 本核注册用例清单（不看执行状态）：与结果行同源同规则——单用例套件的
 * token 归一为 "*"，case_id 用同一个 itest_res_case_id()。次核启动后用它
 * 回答主核的清单请求，主核据此裁剪编译期静态枚举的候选行。
 * 返回写入 out 的条数；注册总数写进 *total（可选）。总数大于 max 时说明
 * 清单被截断，调用方必须按“不可信”处理，不能拿半张表裁剪。 */
uint16_t itest_casecap_inventory_ids(uint32_t *out, uint16_t max,
				     uint16_t *total);

#endif /* ITEST_CASECAP_H */
