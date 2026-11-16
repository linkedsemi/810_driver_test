/* SPDX-License-Identifier: Apache-2.0
 *
 * 骨架链路自检用例：不访问硬件，只证明框架这条链是通的。
 * 真包写法见 sample/test_pwm 与 sample/test_i2c_pure_controller。
 */
#include <zephyr/ztest.h>
#include <ztest_glue.h>

ZTEST(uart, skeleton_alive)
{
	ZT_INFO("skeleton_alive", "catalog / case / result path ok");
	zassert_true(true);
}

ZTEST_SUITE(uart, NULL, NULL, NULL, NULL, NULL);
