/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归 fixture：通用形状的唯一一份 catalog（不是某一个协议的形状）。
 *
 * 刻意不用 i3c / qspi / emmc 之类真实名字：断言只可能通过**机制**成立 ——
 * 归属、端点集合、协议键、分类、必需性全部读列，读名字的实现会立刻失效。
 *
 * 六条 group 覆盖三级模型能表达的全部组合：
 *   0 alpha  cpu1 单端（mask = CPU1）
 *   1 beta   双端：cpu1 "beta" + cpu2 "beta_t"，共享 protocol_key "b1"
 *            （协议键与 I3C 无关，机制不认协议名）
 *   2 gamma  只有对核 case（mask = CPU2）：remote-only 三态
 *   3 mr     同核多角色：两条 case 都在 cpu1、不同套件
 *   4 delta  只有对核 case 的第二个组（与 gamma 互不影响）
 *   5 pkg    同包多套件（pkg_one + pkg_two）
 *
 * service / multi_role / boot_state 这些语义在运行时**不存在**：它们是包内
 * 用例自己的事，落到这里就是普通的 case 行。
 *
 * case_id 的算法与运行期完全一致（FNV-1a32 "<app>/<core>/<suite>/<test>"，
 * 单用例套件的 token 规范化为 "*"）。run_logic.c 用 itest_res_case_id()
 * 反算并逐条核对。
 */
#ifndef ITEST_CATALOG_H
#define ITEST_CATALOG_H

#define ITEST_CAT_CPU1      1u
#define ITEST_CAT_CPU2      2u
#define ITEST_CAT_BOTH      3u

#define ITEST_CAT_DISPATCH  0x01u
#define ITEST_CAT_SYNTHETIC 0x02u
#define ITEST_CAT_DRIVE     0x04u
#define ITEST_CAT_FULLMATCH 0x08u

#define ITEST_CATALOG_GROUP_COUNT 6

#define ITEST_CATALOG_GROUPS(X) \
	X(0u, "alpha", "alpha", "alpha", "alpha", 1000u, "") \
	X(1u, "beta", "beta", "beta", "beta,beta_t", 1000u, "b1") \
	X(2u, "gamma", "gamma", "gamma", "gamma_svc", 1000u, "") \
	X(3u, "mr", "mr", "mr", "mr_ctrl,mr_obs", 1000u, "") \
	X(4u, "delta", "delta", "delta", "delta_peer", 1000u, "") \
	X(5u, "pkg", "pkg", "pkg", "pkg_one,pkg_two", 1000u, "") \

/* selector 用生成器同一套算法（fnv1a32("itest/parent/<selection_id>")
 * & 0xFFFF），所以这些数字就是真板上会看到的那些。 */
#define ITEST_CATALOG_PARENT_COUNT 6

/* X(selector, group, selection_id, packs, budget_ms, logical_cases,
 *   endpoints, fullmatch) */
#define ITEST_CATALOG_PARENTS(X) \
	X(0x6406u, 0u, "alpha", "alpha", 1000u, 1u, 1u, 1u) \
	X(0x547cu, 1u, "beta", "beta", 1000u, 1u, 2u, 1u) \
	X(0xcb07u, 2u, "gamma", "gamma", 1000u, 1u, 1u, 1u) \
	X(0x7fc1u, 3u, "mr", "mr", 1000u, 2u, 2u, 1u) \
	X(0x09f8u, 4u, "delta", "delta", 1000u, 1u, 1u, 1u) \
	X(0x837cu, 5u, "pkg", "pkg", 1000u, 2u, 2u, 1u) \

#define ITEST_CATALOG_LOGICAL_COUNT 8

/* X(index, group, key, category, endpoints, cases, fullmatch)
 * 显式声明了协议键的组（beta）用它做定位键；其余用套件名（单用例套件）
 * 或 套件/用例。执行端行靠 (group, key) 归到逻辑 case 下面。 */
#define ITEST_CATALOG_LOGICAL_CASES(X) \
	X(0u, 0u, "alpha", "single", 1u, 1u, 1u) \
	X(1u, 1u, "b1", "pair", 2u, 2u, 1u) \
	X(2u, 2u, "gamma_svc", "single", 1u, 1u, 1u) \
	X(3u, 3u, "mr_ctrl", "single", 1u, 1u, 1u) \
	X(4u, 3u, "mr_obs", "single", 1u, 1u, 1u) \
	X(5u, 4u, "delta_peer", "single", 1u, 1u, 1u) \
	X(6u, 5u, "pkg_one", "single", 1u, 1u, 1u) \
	X(7u, 5u, "pkg_two", "single", 1u, 1u, 1u) \

#define ITEST_CATALOG_CASE_COUNT 9

#define ITEST_CATALOG_CASES(X) \
	X(0x1d4ae41fu, 0u, 1u, "alpha", "*", "safe", 0x08u, "alpha") \
	X(0x735880c5u, 1u, 1u, "beta", "*", "peer", 0x08u, "b1") \
	X(0x3f6e17d9u, 1u, 2u, "beta_t", "*", "peer", 0x08u, "b1") \
	X(0xd4fecba6u, 2u, 2u, "gamma_svc", "*", "safe", 0x08u, "gamma_svc") \
	X(0x5735dc9eu, 3u, 1u, "mr_ctrl", "*", "safe", 0x08u, "mr_ctrl") \
	X(0xeac1333du, 3u, 1u, "mr_obs", "*", "safe", 0x08u, "mr_obs") \
	X(0x17e3c757u, 4u, 2u, "delta_peer", "*", "safe", 0x08u, "delta_peer") \
	X(0x193308d6u, 5u, 1u, "pkg_one", "*", "safe", 0x08u, "pkg_one") \
	X(0x01c61af0u, 5u, 1u, "pkg_two", "*", "safe", 0x08u, "pkg_two") \

#define ITEST_CATALOG_OFF_COUNT 1

#define ITEST_CATALOG_OFF(X) \
	X("zeta") \

#endif /* ITEST_CATALOG_H */
