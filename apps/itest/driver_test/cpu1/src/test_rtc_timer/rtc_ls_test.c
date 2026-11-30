/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 硬件 RTC（rtc_ls，rtc@4006fc00，PMU 域）功能套件 —— 从
 * projects/rtc_ls_test/cpu1_rtc_test/src/rtc_test.c 移植 9 项：
 *   alarm_set_get / alarm_fires / alarm_invalid_args / alarm_supported_fields
 *   calibration_roundtrip / calibration_negative / calibration_null_arg
 *   update_callback_notsup / drift_measure
 *
 * 判据与独立工程逐条一致（阈值、黄金值、等待时长均未放宽）。只把结果记账
 * 机制从工程的 RTC_TEST_EXPECT/tr_record 换成 ztest zassert + ZT_INFO，
 * 并去掉工程自驱动 test_main（itest 由框架调度）。alarm 回调运行在 ISR
 * 上下文，仅置标志，不打印（itest CLAUDE.md ISR 禁日志）。
 *
 * 设备：硬件 RTC &rtc 与同包软件 RTC &rtc_timer 是两套独立外设
 * （0x4006fc00 vs BSTIM1+PIS+GPTIMA1 / SEC_PMU.SFT_CTRL[4]），本套件只用 &rtc。
 */

#include <stdint.h>
#include <string.h>
#include <zephyr/ztest.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/irq.h>
#include <zephyr/drivers/rtc.h>
#include <zephyr/logging/log.h>

#include "ztest_glue.h"

LOG_MODULE_REGISTER(rtc_ls_test, LOG_LEVEL_INF);

static const struct device *rtc_ls_dev = DEVICE_DT_GET(DT_NODELABEL(rtc));

/* RTC 硬件寄存器直读（reg_rtcv2_type.h：reg_rtc_t 布局 CTRL@0x00 / CALIB@0x04）。
 * 基址取自 DT 的 rtc 节点，不硬编码。用于 calibration_negative 的黄金值断言，
 * 不复用驱动自身公式反推。 */
#define RTC_LS_REG_CTRL  (*(volatile uint32_t *)(DT_REG_ADDR(DT_NODELABEL(rtc)) + 0x00))
#define RTC_LS_REG_CALIB (*(volatile uint32_t *)(DT_REG_ADDR(DT_NODELABEL(rtc)) + 0x04))
#define RTC_LS_REG_INTR  (*(volatile uint32_t *)(DT_REG_ADDR(DT_NODELABEL(rtc)) + 0x18))

/* alarm 回调在 ISR 上下文（rtc_irq_handler → alarm_cb），只置标志，不打印 */
static volatile bool alarm_triggered;

static void alarm_cb(const struct device *dev, uint16_t id, void *user_data)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(id);
	ARG_UNUSED(user_data);

	alarm_triggered = true;
}

/* 时间 → 当天秒数（跨小时进位安全，用于 delta 判定） */
static int tm_total_sec(const struct rtc_time *tm)
{
	return tm->tm_hour * 3600 + tm->tm_min * 60 + tm->tm_sec;
}

/* 闹钟全字段匹配掩码（驱动只支持完整匹配，alarm_get_supported_fields） */
static uint16_t rtc_alarm_full_mask(void)
{
	return RTC_ALARM_TIME_MASK_SECOND |
	       RTC_ALARM_TIME_MASK_MINUTE |
	       RTC_ALARM_TIME_MASK_HOUR |
	       RTC_ALARM_TIME_MASK_MONTHDAY |
	       RTC_ALARM_TIME_MASK_MONTH |
	       RTC_ALARM_TIME_MASK_YEAR;
}

/*
 * 2os itest 镜像里 PMU RTC 闹钟比较器确实命中（ALARM_EN 被清、pending=0），
 * 但 ISR 未执行（triggered=0）。ISR 表项经 ELF 核对为 {arg=RTC dev,
 * isr=rtc_irq_handler}，所以是 IRQ16 在测试时未被服务。驱动 init 虽已
 * irq_enable(16)，但在本镜像启动链（含 cpu2 bring-up）后该使能未生效/被清除。
 * 在套件 setup（测试期、boot 之后）重新断言优先级 + 使能，确保本套件期间
 * IRQ16 已武装；同时打印 IE 状态供上板日志定位。
 */
static void *rtc_ls_suite_setup(void)
{
	unsigned int irq = DT_IRQN(DT_NODELABEL(rtc));

	/* 优先级/触发模式已由驱动的 IRQ_CONNECT 在 init 时设好；这里只需在
	 * 测试期把 CLIC 的 IE 位重新置起（init 期的使能在本启动链之后未生效）。 */
	irq_enable(irq);

	printk("INFO rtc_ls_setup: irq=%u,dev_ready=%d,irqen=%d\n",
	       irq, (int)device_is_ready(rtc_ls_dev), (int)irq_is_enabled(irq));
	return NULL;
}

ZTEST_SUITE(rtc_ls, NULL, rtc_ls_suite_setup, NULL, NULL, NULL);

/* ---- 1. 闹钟 set/get 往返 ---- */
ZTEST(rtc_ls, alarm_set_get)
{
	struct rtc_time a = {
		.tm_sec = 10, .tm_min = 20, .tm_hour = 8,
		.tm_mday = 15, .tm_mon = 6, .tm_year = 126, .tm_wday = 3,
	};
	int ret = rtc_alarm_set_time(rtc_ls_dev, 0, rtc_alarm_full_mask(), &a);

	zassert_equal(ret, 0, "alarm_set_time ret %d", ret);

	struct rtc_time g = { 0 };
	uint16_t gmask = 0;

	ret = rtc_alarm_get_time(rtc_ls_dev, 0, &gmask, &g);
	zassert_equal(ret, 0, "alarm_get_time ret %d", ret);
	zassert_equal(g.tm_sec, a.tm_sec, "sec %d != %d", g.tm_sec, a.tm_sec);
	zassert_equal(g.tm_min, a.tm_min, "min %d != %d", g.tm_min, a.tm_min);
	zassert_equal(g.tm_hour, a.tm_hour, "hour %d != %d", g.tm_hour, a.tm_hour);
	zassert_equal(g.tm_mday, a.tm_mday, "mday %d != %d", g.tm_mday, a.tm_mday);
	zassert_equal(g.tm_mon, a.tm_mon, "mon %d != %d", g.tm_mon, a.tm_mon);
	zassert_equal(g.tm_year, a.tm_year, "year %d != %d", g.tm_year, a.tm_year);
	zassert_equal(g.tm_wday, a.tm_wday, "wday %d != %d", g.tm_wday, a.tm_wday);

	ZT_INFO("alarm_set_get", "hms=%02d:%02d:%02d,date=%04d-%02d-%02d",
		g.tm_hour, g.tm_min, g.tm_sec,
		g.tm_year + 1900, g.tm_mon + 1, g.tm_mday);

	/* 本项结束时撤销回调，避免影响后续项 */
	(void)rtc_alarm_set_callback(rtc_ls_dev, 0, NULL, NULL);
}

/* ---- 2/5. 闹钟触发：2026-09-01 08:00:00 → 武装 08:00:03 → 等 6s ---- */

/* 2026-09-01(二) 08:00:00 */
static const struct rtc_time rtc_ls_alarm_base = {
	.tm_sec = 0, .tm_min = 0, .tm_hour = 8,
	.tm_mday = 1, .tm_mon = 8, .tm_year = 126, .tm_wday = 2,
};

#define RTC_LS_ALARM_OFFSET_SEC  3     /* 08:00:03，约武装后 2s 响 */
#define RTC_LS_ALARM_SETTLE_MS   1000  /* set_time 后等 CUR 载入 */
#define RTC_LS_ALARM_WAIT_MS     6000  /* 约 6s 内应已响，再留余量 */

static void rtc_ls_alarm_add_sec(struct rtc_time *t, int sec)
{
	t->tm_sec += sec;
	if (t->tm_sec > 59) {
		t->tm_sec -= 60;
		t->tm_min++;
	}
	if (t->tm_min > 59) {
		t->tm_min -= 60;
		t->tm_hour++;
	}
}

/* 年月日必须仍是基准日；时分秒落在 [lo_sec, hi_sec]（当天秒数） */
static void rtc_ls_expect_now_window(const char *phase, int lo_sec, int hi_sec,
				     const struct rtc_time *now)
{
	zassert_true(now->tm_year == rtc_ls_alarm_base.tm_year &&
		     now->tm_mon == rtc_ls_alarm_base.tm_mon &&
		     now->tm_mday == rtc_ls_alarm_base.tm_mday,
		     "%s: date %04d-%02d-%02d != 2026-09-01", phase,
		     now->tm_year + 1900, now->tm_mon + 1, now->tm_mday);

	int sec = tm_total_sec(now);

	zassert_true(sec >= lo_sec && sec <= hi_sec,
		     "%s: time %02d:%02d:%02d sec=%d not in [%d,%d]", phase,
		     now->tm_hour, now->tm_min, now->tm_sec, sec, lo_sec, hi_sec);
}

static int rtc_ls_arm_alarm_at_offset(int sec)
{
	struct rtc_time a = rtc_ls_alarm_base;

	rtc_ls_alarm_add_sec(&a, sec);
	alarm_triggered = false;

	int ret = rtc_alarm_set_callback(rtc_ls_dev, 0, alarm_cb, NULL);

	if (ret != 0) {
		return ret;
	}

	ret = rtc_alarm_set_time(rtc_ls_dev, 0, rtc_alarm_full_mask(), &a);
	if (ret == 0) {
		ZT_INFO("alarm_fires", "alarm_at=%04d-%02d-%02d %02d:%02d:%02d",
			a.tm_year + 1900, a.tm_mon + 1, a.tm_mday,
			a.tm_hour, a.tm_min, a.tm_sec);
	}
	return ret;
}

static void rtc_ls_expect_alarm_fired(const char *phase)
{
	struct rtc_time now = { 0 };
	int get_ret = rtc_get_time(rtc_ls_dev, &now);
	int pending = rtc_alarm_is_pending(rtc_ls_dev, 0);
	/* 武装约在 08:00:01，等 8s → 约 08:00:09；闹钟 08:00:03 */
	const int lo = 8 * 3600 + 3;   /* >= 08:00:03 */
	const int hi = 8 * 3600 + 15;  /* <= 08:00:15 */

	/* 现场诊断（不改判据）：CTRL 是否仍 ALARM_EN、硬件 INTR 是否置位、
	 * CLIC 侧 IRQ16 是否使能 —— 用于区分"比较器未命中" / "ISR 未投递"。 */
	printk("INFO alarm_fires: diag:ctrl=0x%08x,intr=0x%08x,irqen=%d\n",
	       (unsigned)RTC_LS_REG_CTRL, (unsigned)RTC_LS_REG_INTR,
	       (int)irq_is_enabled(DT_IRQN(DT_NODELABEL(rtc))));

	if (get_ret == 0) {
		ZT_INFO("alarm_fires",
			"%s:triggered=%d,pending=%d,now=%04d-%02d-%02d %02d:%02d:%02d",
			phase, (int)alarm_triggered, pending,
			now.tm_year + 1900, now.tm_mon + 1, now.tm_mday,
			now.tm_hour, now.tm_min, now.tm_sec);
	} else {
		ZT_INFO("alarm_fires",
			"%s:triggered=%d,pending=%d,get_time_ret=%d",
			phase, (int)alarm_triggered, pending, get_ret);
	}

	zassert_true(alarm_triggered, "%s: alarm callback not seen in %ds", phase,
		     RTC_LS_ALARM_WAIT_MS / 1000);
	zassert_equal(pending, 0, "%s: alarm still pending after fire", phase);
	zassert_equal(get_ret, 0, "%s: rtc_get_time ret %d", phase, get_ret);
	rtc_ls_expect_now_window(phase, lo, hi, &now);
}

ZTEST(rtc_ls, alarm_fires)
{
	int ret = rtc_set_time(rtc_ls_dev, &rtc_ls_alarm_base);

	zassert_equal(ret, 0, "rtc_set_time ret %d", ret);

	/* set 08:00:00 后等 1s，get 期望 ~08:00:01，允许 ±1s */
	k_sleep(K_MSEC(RTC_LS_ALARM_SETTLE_MS));

	struct rtc_time after_set = { 0 };
	const int expect_sec = tm_total_sec(&rtc_ls_alarm_base) + 1; /* 08:00:01 */

	ret = rtc_get_time(rtc_ls_dev, &after_set);
	zassert_equal(ret, 0, "get after set ret %d", ret);

	int delta = tm_total_sec(&after_set) - expect_sec;

	ZT_INFO("alarm_fires",
		"after_set:now=%04d-%02d-%02d %02d:%02d:%02d,expect=08:00:01,delta_s=%d",
		after_set.tm_year + 1900, after_set.tm_mon + 1, after_set.tm_mday,
		after_set.tm_hour, after_set.tm_min, after_set.tm_sec, delta);
	zassert_true(after_set.tm_year == rtc_ls_alarm_base.tm_year &&
		     after_set.tm_mon == rtc_ls_alarm_base.tm_mon &&
		     after_set.tm_mday == rtc_ls_alarm_base.tm_mday,
		     "after_set: date %04d-%02d-%02d != 2026-09-01",
		     after_set.tm_year + 1900, after_set.tm_mon + 1,
		     after_set.tm_mday);
	zassert_true(delta >= -1 && delta <= 1,
		     "after_set: delta %ds out of ±1s (got %02d:%02d:%02d)",
		     delta, after_set.tm_hour, after_set.tm_min, after_set.tm_sec);

	ret = rtc_ls_arm_alarm_at_offset(RTC_LS_ALARM_OFFSET_SEC);
	zassert_equal(ret, 0, "rtc_alarm_set_time ret %d", ret);
	zassert_equal(rtc_alarm_is_pending(rtc_ls_dev, 0), 1,
		      "alarm not pending after set");

	k_sleep(K_MSEC(RTC_LS_ALARM_WAIT_MS));
	rtc_ls_expect_alarm_fired("fire1");

	/* 撤销回调 */
	(void)rtc_alarm_set_callback(rtc_ls_dev, 0, NULL, NULL);
}

/* ---- 3. 非法闹钟时间 → -EINVAL ---- */
ZTEST(rtc_ls, alarm_invalid_args)
{
	struct rtc_time bad = {
		.tm_sec = 99, .tm_min = 0, .tm_hour = 0,
		.tm_mday = 1, .tm_mon = 0, .tm_year = 126, .tm_wday = 0,
	};
	int ret = rtc_alarm_set_time(rtc_ls_dev, 0, 0, &bad);

	zassert_equal(ret, -EINVAL, "alarm sec=99 ret %d", ret);
}

/* ---- 4. supported_fields 契约 + callback 注册/注销 ---- */
ZTEST(rtc_ls, alarm_supported_fields)
{
	const uint16_t expect = RTC_ALARM_TIME_MASK_SECOND |
				RTC_ALARM_TIME_MASK_MINUTE |
				RTC_ALARM_TIME_MASK_HOUR |
				RTC_ALARM_TIME_MASK_MONTHDAY |
				RTC_ALARM_TIME_MASK_MONTH |
				RTC_ALARM_TIME_MASK_YEAR;
	uint16_t mask = 0;
	int ret = rtc_alarm_get_supported_fields(rtc_ls_dev, 0, &mask);

	zassert_equal(ret, 0, "alarm_get_supported_fields ret %d", ret);
	ZT_INFO("alarm_supported_fields", "mask=0x%04x,expect=0x%04x", mask, expect);
	zassert_equal(mask, expect, "supported mask 0x%04x != 0x%04x", mask, expect);

	zassert_equal(rtc_alarm_set_callback(rtc_ls_dev, 0, alarm_cb, NULL), 0,
		      "alarm_set_callback(cb) failed");
	zassert_equal(rtc_alarm_set_callback(rtc_ls_dev, 0, NULL, NULL), 0,
		      "alarm_set_callback(NULL) failed");

	/* 结束时保持"无回调" */
	(void)rtc_alarm_set_callback(rtc_ls_dev, 0, NULL, NULL);
}

/* ---- 5. 校准往返：+1e8 ppb → get 回读 == 1e8 ---- */
ZTEST(rtc_ls, calibration_roundtrip)
{
	int ret = rtc_set_calibration(rtc_ls_dev, 100000000);

	zassert_equal(ret, 0, "set_calibration ret %d", ret);

	int32_t ppb = 0;

	ret = rtc_get_calibration(rtc_ls_dev, &ppb);
	zassert_equal(ret, 0, "get_calibration ret %d", ret);
	ZT_INFO("calibration_roundtrip", "ppb=%d", (int)ppb);
	zassert_equal(ppb, 100000000, "ppb %d != 100000000", (int)ppb);

	(void)rtc_set_calibration(rtc_ls_dev, 0); /* 恢复默认 */
}

/* ---- 6. 负校准值：直读 CALIB/CTRL 黄金值（独立手算，不复用驱动公式） ---- */
ZTEST(rtc_ls, calibration_negative)
{
	int ret = rtc_set_calibration(rtc_ls_dev, -100000000);

	zassert_equal(ret, 0, "set_calibration(-1e8) ret %d", ret);

	/* 驱动负值路径唯一出口 return 0，必须断言写入硬件的值：
	 *   RTC_CALIB_MAX_PPB = 1e9，cfg->cyc_1hz = DT cyc-1hz = 32768
	 *   calibration = -1e8：
	 *     floor_custom_divisor(-1e8, 1e9) = -1 ⇒ cyc_1hz_act = 32767
	 *     calib_cyc = 60 + (-1e8 % 1e9)*60/1e9 = 60 - 6 = 54
	 *   CALIB = (54<<24) | ((32767-1) & 0xFFFFF) = 0x36007FFE，并置 CTRL.BIT1 */
	uint32_t calib_reg = RTC_LS_REG_CALIB;
	uint32_t ctrl_reg = RTC_LS_REG_CTRL;

	ZT_INFO("calibration_negative", "calib_reg=0x%08x,ctrl=0x%08x",
		(unsigned)calib_reg, (unsigned)ctrl_reg);
	zassert_equal(calib_reg, 0x36007FFEU,
		      "CALIB reg 0x%08x != golden 0x36007FFE", (unsigned)calib_reg);
	zassert_true((ctrl_reg & 0x2U) != 0U,
		     "CTRL.CALIB_EN(BIT1) not set: ctrl=0x%08x", (unsigned)ctrl_reg);

	(void)rtc_set_calibration(rtc_ls_dev, 0);
}

/* ---- 7. get_calibration(NULL) → -EINVAL ---- */
ZTEST(rtc_ls, calibration_null_arg)
{
	int ret = rtc_get_calibration(rtc_ls_dev, NULL);

	zassert_equal(ret, -EINVAL, "get_calibration(NULL) ret %d", ret);
}

/* ---- 8. rtc_update_set_callback 桩：-ENOTSUP ---- */
ZTEST(rtc_ls, update_callback_notsup)
{
#if defined(CONFIG_RTC_UPDATE)
	int ret = rtc_update_set_callback(rtc_ls_dev, NULL, NULL);

	ZT_INFO("update_callback_notsup", "ret=%d", ret);
	zassert_equal(ret, -ENOTSUP, "update_set_callback ret %d != -ENOTSUP", ret);
#else
	ZT_INFO("update_callback_notsup", "skipped=CONFIG_RTC_UPDATE_off");
	zassert_true(false, "CONFIG_RTC_UPDATE not enabled");
#endif
}

/* ---- 9. 走时偏差：以 k_uptime 为参考测 10s 内偏差（统计/性质） ---- */
ZTEST(rtc_ls, drift_measure)
{
	struct rtc_time base = {
		.tm_sec = 0, .tm_min = 0, .tm_hour = 12,
		.tm_mday = 15, .tm_mon = 6, .tm_year = 126, .tm_wday = 3,
	};
	struct rtc_time t1 = { 0 };
	struct rtc_time t2 = { 0 };
	int64_t u1;
	int64_t u2;

	int ret = rtc_set_time(rtc_ls_dev, &base);

	zassert_equal(ret, 0, "set base ret %d", ret);

	k_sleep(K_MSEC(100)); /* 等 CUR 载入 */
	ret = rtc_get_time(rtc_ls_dev, &t1);
	u1 = k_uptime_get();
	zassert_equal(ret, 0, "get#1 ret %d", ret);

	k_sleep(K_MSEC(10000));

	ret = rtc_get_time(rtc_ls_dev, &t2);
	u2 = k_uptime_get();
	zassert_equal(ret, 0, "get#2 ret %d", ret);

	int64_t rtc_ms = (int64_t)(tm_total_sec(&t2) - tm_total_sec(&t1)) * 1000;
	int64_t up_ms = u2 - u1;
	int64_t drift_ms = rtc_ms - up_ms;

	ZT_INFO("drift_measure", "rtc_ms=%lld,uptime_ms=%lld,drift_ms=%lld",
		(long long)rtc_ms, (long long)up_ms, (long long)drift_ms);
	zassert_true(up_ms > 9000 && up_ms < 12000,
		     "uptime delta %lld ms out of (9000,12000)", (long long)up_ms);
	zassert_true(drift_ms >= -1000 && drift_ms <= 1000,
		     "rtc drift %lld ms out of ±1000", (long long)drift_ms);
}
