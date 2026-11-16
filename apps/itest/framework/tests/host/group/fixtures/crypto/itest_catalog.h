/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归 fixture：唯一一份权威 catalog（生成器 itest_catalog.h 的同形）。
 *
 * 三级：**父组 / 逻辑 case / 执行端**。
 *
 * crypto_test 默认选择面：**对核一行 case 都没有**（合法的 0/0）。
 * 同一个包（mbedtls）的七个成员套件折叠成**一个父组**（selection_id =
 * mbedtls，预算 = 两个包实例 timeout 之和），slow 包是另一个父组。
 *
 * 两个父组都是纯本核：cpu2 期待集为空，这是 `run all` 不能报双核 PASS
 * 的那条合法路径。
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
	X(0u, "mbedtls", "mbedtls,mbedtls_long", "mbedtls", "hash,cipher,ecc,rsa,mbedtls_thread_safety,robustness,mbedtls_long", 360000u, "") \
	X(1u, "slow_suite", "slow", "slow_suite", "slow_suite", 200u, "") \

#define ITEST_CATALOG_PARENT_COUNT 2

/* X(selector, group, selection_id, packs, budget_ms, logical_cases,
 *   endpoints, fullmatch) */
#define ITEST_CATALOG_PARENTS(X) \
	X(0xdf81u, 0u, "mbedtls", "mbedtls,mbedtls_long", 360000u, 9u, 9u, 1u) \
	X(0x71acu, 1u, "slow_suite", "slow", 200u, 1u, 1u, 1u) \

#define ITEST_CATALOG_LOGICAL_COUNT 10

/* X(index, group, key, category, endpoints, cases, fullmatch) */
#define ITEST_CATALOG_LOGICAL_CASES(X) \
	X(0u, 0u, "hash/startup", "single", 1u, 1u, 1u) \
	X(1u, 0u, "hash/vector", "single", 1u, 1u, 1u) \
	X(2u, 0u, "cipher/encrypt", "single", 1u, 1u, 1u) \
	X(3u, 0u, "cipher/decrypt", "single", 1u, 1u, 1u) \
	X(4u, 0u, "ecc", "single", 1u, 1u, 1u) \
	X(5u, 0u, "rsa", "single", 1u, 1u, 1u) \
	X(6u, 0u, "mbedtls_thread_safety", "single", 1u, 1u, 1u) \
	X(7u, 0u, "robustness", "single", 1u, 1u, 1u) \
	X(8u, 0u, "mbedtls_long", "single", 1u, 1u, 1u) \
	X(9u, 1u, "slow_suite", "single", 1u, 1u, 1u) \

#define ITEST_CATALOG_CASE_COUNT 10

/* X(case_id, group, cpu, suite, test, klass, flags, key) */
#define ITEST_CATALOG_CASES(X) \
	X(0xf72b1e5cu, 0u, 1u, "hash", "startup", "safe", 0x08u, "hash/startup") \
	X(0x5692e4a8u, 0u, 1u, "hash", "vector", "safe", 0x08u, "hash/vector") \
	X(0x9ba2c973u, 0u, 1u, "cipher", "encrypt", "safe", 0x08u, "cipher/encrypt") \
	X(0xaa9f06f7u, 0u, 1u, "cipher", "decrypt", "safe", 0x08u, "cipher/decrypt") \
	X(0x6f05e84au, 0u, 1u, "ecc", "*", "safe", 0x0au, "ecc") \
	X(0x3b9edbddu, 0u, 1u, "rsa", "*", "safe", 0x0au, "rsa") \
	X(0x1b63d418u, 0u, 1u, "mbedtls_thread_safety", "*", "safe", 0x0au, "mbedtls_thread_safety") \
	X(0x9de986d5u, 0u, 1u, "robustness", "*", "safe", 0x0au, "robustness") \
	X(0xde0677cdu, 0u, 1u, "mbedtls_long", "*", "manual", 0x0au, "mbedtls_long") \
	X(0xce4f074du, 1u, 1u, "slow_suite", "*", "manual", 0x0au, "slow_suite") \

#define ITEST_CATALOG_OFF_COUNT 3

#define ITEST_CATALOG_OFF(X) \
	X("otbn") \
	X("otbn_selftest") \
	X("perf") \

#endif /* ITEST_CATALOG_H */
