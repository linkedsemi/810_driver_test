/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 两个看门狗复位的 ztest 入口。
 *
 * 测试体本身永不返回：Phase 0 装狗、不喂、等硬件复位；复位后由各自文件里的
 * SYS_INIT 续跑 Phase 1 并在串口打出 PASS/FAIL 裁决。execution.class 标为
 * destructive，批量 `itest run all` 不会自动触发。
 */
#include <zephyr/ztest.h>

extern void wdt_destructive_main(void);
extern void wdt_pmu_reset_main(void);

ZTEST_SUITE(sec_iwdg_sec_reset, NULL, NULL, NULL, NULL, NULL);
ZTEST(sec_iwdg_sec_reset, reset)
{
	wdt_destructive_main();
}

ZTEST_SUITE(sec_iwdg_pmu_reset, NULL, NULL, NULL, NULL, NULL);
ZTEST(sec_iwdg_pmu_reset, reset)
{
	wdt_pmu_reset_main();
}
