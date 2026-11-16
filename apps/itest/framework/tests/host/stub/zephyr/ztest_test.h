/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Zephyr 把 z_ztest_*（内部接口）放在 ztest_test.h 里；主机回归的替身只有
 * 一份，直接转发，避免两份声明漂移。
 */
#ifndef HOST_STUB_ZEPHYR_ZTEST_TEST_H_
#define HOST_STUB_ZEPHYR_ZTEST_TEST_H_

#include <zephyr/ztest.h>

#endif /* HOST_STUB_ZEPHYR_ZTEST_TEST_H_ */
