/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归 fixture：**完全匿名**的多套件父组。
 *
 * 这里没有任何真实外设、协议或包的名字：父组叫 anvil / beacon，成员套件
 * 叫 s_one..s_four，用例叫 w1/w2。它的唯一用途是证明
 * “运行时不需要任何按框架名称的特判”：
 *
 *   - 一个父组把一个 peer 套件和两个 manual 套件折在一起（anvil，7 条
 *     逻辑 case），另一个父组只有一条 safe 套件（beacon，2 条）；
 *   - 谁是安全项、谁要点名、谁要双端，全部由 case 行的 klass 列决定；
 *   - 选择面只有 selection_id（anvil / beacon），套件名 `s_one` 不是
 *     可执行单元，被关闭的名字 `ghost` 只是 NOT ENABLED；
 *   - 分数按逻辑 case 数（7 / 2）计，与套件个数（3 / 1）无关。
 *
 * 如果框架里还藏着任何 `if (名字是 i3c/qspi/...)` 的分支，这份 fixture
 * 的结论就会与 QSPI / driver 那两份不同 —— 那正是它存在的意义。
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

#define ITEST_CATALOG_GROUP_COUNT 2

/* X(index, label, pack, command, suites, budget_ms, protocol_key) */
#define ITEST_CATALOG_GROUPS(X) \
	X(0u, "anvil", "anvil", "anvil", "s_one,s_two,s_three", 60000u, "") \
	X(1u, "beacon", "beacon", "beacon", "s_four", 60000u, "") \

#define ITEST_CATALOG_PARENT_COUNT 2

/* X(selector, group, selection_id, packs, budget_ms, logical_cases,
 *   endpoints, fullmatch) */
#define ITEST_CATALOG_PARENTS(X) \
	X(0x52b0u, 0u, "anvil", "anvil", 60000u, 7u, 7u, 1u) \
	X(0xc65au, 1u, "beacon", "beacon", 60000u, 2u, 2u, 1u) \

#define ITEST_CATALOG_LOGICAL_COUNT 9

/* X(index, group, key, category, endpoints, cases, fullmatch) */
#define ITEST_CATALOG_LOGICAL_CASES(X) \
	X(0u, 0u, "s_one/w1", "single", 1u, 1u, 1u) \
	X(1u, 0u, "s_one/w2", "single", 1u, 1u, 1u) \
	X(2u, 0u, "s_one/w3", "single", 1u, 1u, 1u) \
	X(3u, 0u, "s_two/w1", "single", 1u, 1u, 1u) \
	X(4u, 0u, "s_two/w2", "single", 1u, 1u, 1u) \
	X(5u, 0u, "s_three/w1", "single", 1u, 1u, 1u) \
	X(6u, 0u, "s_three/w2", "single", 1u, 1u, 1u) \
	X(7u, 1u, "s_four/w1", "single", 1u, 1u, 1u) \
	X(8u, 1u, "s_four/w2", "single", 1u, 1u, 1u) \

#define ITEST_CATALOG_CASE_COUNT 9

/* X(case_id, group, cpu, suite, test, klass, flags, key) */
#define ITEST_CATALOG_CASES(X) \
	X(0x5531a885u, 0u, 1u, "s_one", "w1", "peer", 0x08u, "s_one/w1") \
	X(0x5231a3ccu, 0u, 1u, "s_one", "w2", "peer", 0x08u, "s_one/w2") \
	X(0x5331a55fu, 0u, 1u, "s_one", "w3", "peer", 0x08u, "s_one/w3") \
	X(0x50d45567u, 0u, 1u, "s_two", "w1", "manual", 0x08u, "s_two/w1") \
	X(0x51d456fau, 0u, 1u, "s_two", "w2", "manual", 0x08u, "s_two/w2") \
	X(0xbffe2741u, 0u, 1u, "s_three", "w1", "manual", 0x08u, "s_three/w1") \
	X(0xbcfe2288u, 0u, 1u, "s_three", "w2", "manual", 0x08u, "s_three/w2") \
	X(0xa8997a25u, 1u, 1u, "s_four", "w1", "safe", 0x08u, "s_four/w1") \
	X(0xa599756cu, 1u, 1u, "s_four", "w2", "safe", 0x08u, "s_four/w2") \

#define ITEST_CATALOG_OFF_COUNT 1

#define ITEST_CATALOG_OFF(X) \
	X("ghost") \

#endif /* ITEST_CATALOG_H */
