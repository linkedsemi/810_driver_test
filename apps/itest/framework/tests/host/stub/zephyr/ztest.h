/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的最小 ztest 替身。
 *
 * 目的与 zephyr/kernel.h 那份替身一致：让 core/itest_run.c **原封不动**地
 * 在主机上编译并运行，于是断言打在固件真代码上（选择器、期待集、会话门、
 * deadline 武装/停组/结论），而不是打在"照着固件再写一遍"的模型上。
 *
 * 只实现 itest_run.c / itest_watchdog.c 用到的那点 ztest 面：
 *   - 套件注册表的两个边界符号（真实固件里是链接器段的起止）；
 *   - 遍历某个套件里的用例（suite_totals 用）；
 *   - 跑一个套件（z_ztest_run_test_suite）。
 *
 * 注册表的实现（以及"卡住"的注入）在 tests/host/group/group_rt.c。
 */
#ifndef HOST_STUB_ZEPHYR_ZTEST_H_
#define HOST_STUB_ZEPHYR_ZTEST_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 与 Zephyr 的 ztest_suite_stats 同名同义：runner 只取这两个计数。 */
struct ztest_suite_stats {
	uint32_t run_count;
	uint32_t pass_count;
	uint32_t fail_count;
	uint32_t skip_count;
};

struct ztest_unit_test {
	const char *name;
	struct ztest_suite_stats *stats;
};

struct ztest_suite_node {
	const char *name;
};

/* 真实固件里这两个是**数组**（链接器段边界），itest_run.c 用
 * `for (s = start; s < end; s++)` 遍历。主机上没有链接器段，就把它们做成
 * 一对指针：遍历写法逐字不变，运行期由 host_ztest_install() 指到替身表。 */
extern struct ztest_suite_node *_ztest_suite_node_list_start;
extern struct ztest_suite_node *_ztest_suite_node_list_end;

/* 返回 suite 里的下一个用例；prev 为 NULL 时返回第一个，走到末尾返回 NULL。 */
struct ztest_unit_test *z_ztest_get_next_test(const char *suite,
					      struct ztest_unit_test *prev);

/* 跑一个套件（真实签名：名字、打乱、重复次数、重试次数、用户数据）。 */
int z_ztest_run_test_suite(const char *name, bool shuffle, int repeat,
			   int retry, void *data);

#endif /* HOST_STUB_ZEPHYR_ZTEST_H_ */
