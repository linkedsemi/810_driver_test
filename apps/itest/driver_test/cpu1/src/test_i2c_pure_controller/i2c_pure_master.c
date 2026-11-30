/*
 * Copyright (c) 2026 LinkedSemi
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * 纯 I2C 功能/边界/异常测试 —— cpu1 controller 侧（i2c5，从机地址 0x58）。
 *
 * 来源：projects/i2c（cpu0_i2c_master/src/i2c_master_test.c，2026-11-13 版）。
 * 迁移改动：
 *   - 去掉 rlog / test_results / ztest_glue 之外的 810 归档件；结构化结果由
 *     框架结果面收集，逐项输出走 ztest。
 *   - 去掉 CMD_PRINT_SUMMARY / 'P' 收尾：对核的 dispatch 套件由框架收口，
 *     不需要从核打汇总。
 *   - 每个测试项仍是「'S' <id> → 真实 I2C 传输 → 'E' <id> <result>」，
 *     从机在 'E' 时运行同名套件做判定。
 *   - 新增 speed_matrix：运行时在 100K/400K/1M 三档各跑一遍 16B 写读并计时，
 *     覆盖原工程四个按 DT bus-frequency 分档的 case（单镜像只能运行时切档）。
 *
 * 引脚：i3c5 与 i2c5 共用 PJ10/PJ11；平台给 i3c5 配了 no-bus-init、给 i2c5
 * 配了 pinctrl-noinit，本套件 setup 把引脚切到 i3c5 的 "pinmux_i2c" 状态。
 */

#include "i2c_pure_test_protocol.h"

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/sys/time_units.h>
#include <zephyr/logging/log.h>
#include <zephyr/ztest.h>
#include <zephyr/drivers/pinctrl.h>
#include <string.h>

#include "ztest_glue.h"

LOG_MODULE_REGISTER(i2c_pure_master_test, LOG_LEVEL_INF);

/* 套件 setup 要用这张 pinctrl 表，必须先声明再使用。 */
PINCTRL_DT_DEV_CONFIG_DECLARE(DT_NODELABEL(i3c5));

static const struct device *const master_i2c_dev = DEVICE_DT_GET(DT_NODELABEL(i2c5));

/* 每项传输缓冲：本包用例长度上限 256B（write_256 / read_256 / wave 用 16B），
 * 原 512B 无任何用例使用；降到 256B 与对核 target 缓冲同宽。 */
static uint8_t ctrl_wbuf[256];
static uint8_t ctrl_rbuf[256];

static char ctrl_fail_reason[256];
static bool ctrl_failed;

#define CTRL_EXPECT(cond, fmt, ...) \
	do { \
		if (!(cond)) { \
			int _rem = (int)sizeof(ctrl_fail_reason) - \
				   (int)strlen(ctrl_fail_reason); \
			if (_rem > 0) { \
				snprintf(ctrl_fail_reason + strlen(ctrl_fail_reason), \
					 (size_t)_rem, fmt "; ", ##__VA_ARGS__); \
			} \
			ctrl_failed = true; \
		} \
	} while (0)

/* 总线速率档：由 device tree 的 bus-frequency 导出（平台默认 400K）。 */
static uint32_t ctrl_dt_speed(void)
{
	uint32_t hz = DT_PROP_OR(DT_NODELABEL(i2c5), bus_frequency, 400000);

	if (hz >= 1000000U) {
		return I2C_SPEED_FAST_PLUS;
	}
	if (hz >= 400000U) {
		return I2C_SPEED_FAST;
	}
	return I2C_SPEED_STANDARD;
}

/* 应用速率档并读回 dev_data->config：i2c_configure 在本驱动里是无条件
 * return 0（i2c_runtime_configure 只记账），单独断言返回值是恒真断言；
 * 读回 I2C_SPEED_GET 才是"档位真的写进去了"的副作用判据。 */
static void ctrl_apply_speed(uint32_t speed, const char *ctx)
{
	uint32_t cfg = 0;
	int ret = i2c_configure(master_i2c_dev,
				I2C_SPEED_SET(speed) | I2C_MODE_CONTROLLER);

	CTRL_EXPECT(ret == 0, "%s i2c_configure rc=%d", ctx, ret);
	if (i2c_get_config(master_i2c_dev, &cfg) == 0) {
		CTRL_EXPECT(I2C_SPEED_GET(cfg) == speed,
			    "%s stored speed 0x%x != 0x%x", ctx,
			    (unsigned)I2C_SPEED_GET(cfg), (unsigned)speed);
	}
}

static int ctrl_send_cmd(const uint8_t *data, size_t len)
{
	return i2c_write(master_i2c_dev, data, len, I2C_TEST_SLAVE_ADDR);
}

static bool ctrl_test_begin(enum i2c_test_id id)
{
	ctrl_failed = false;
	ctrl_fail_reason[0] = '\0';

	ctrl_apply_speed(ctrl_dt_speed(), "begin");

	int ret = ctrl_send_cmd((const uint8_t[]){ CMD_TEST_START, (uint8_t)id }, 2);

	CTRL_EXPECT(ret == 0, "CMD_TEST_START id=%d rc=%d", (int)id, ret);

	/* 从机在 ISR 里同步处理两字节命令；留一点余量给 dispatcher。 */
	k_sleep(K_MSEC(5));

	return !ctrl_failed;
}

static void ctrl_test_end(enum i2c_test_id id)
{
	uint8_t result = ctrl_failed ? I2C_TEST_RESULT_FAIL : I2C_TEST_RESULT_PASS;
	int ret = ctrl_send_cmd((const uint8_t[]){ CMD_TEST_END, (uint8_t)id, result }, 3);

	CTRL_EXPECT(ret == 0, "CMD_TEST_END id=%d rc=%d", (int)id, ret);
	/* 从机 dispatcher 收到 'E' 后运行同名 ztest 并输出逐项行。 */
	k_sleep(K_MSEC(10));

	zassert_false(ctrl_failed, "%s", ctrl_fail_reason);
}

/* 写 pattern：首字节固定 0x80（从机据此识别数据帧），后续递增。 */
static void ctrl_fill_pattern(size_t len)
{
	for (size_t i = 0; i < len; i++) {
		ctrl_wbuf[i] = (uint8_t)(I2C_TEST_PATTERN_BASE + i);
	}
}

static void ctrl_check_read(size_t len, const char *ctx)
{
	for (size_t i = 0; i < len; i++) {
		uint8_t expected = (uint8_t)(I2C_TEST_READ_BASE + i);

		CTRL_EXPECT(ctrl_rbuf[i] == expected,
			    "%s byte[%zu] 0x%02x != 0x%02x",
			    ctx, i, ctrl_rbuf[i], expected);
	}
}

static void ctrl_write(size_t len, const char *ctx)
{
	int ret;

	ctrl_fill_pattern(len);
	ret = i2c_write(master_i2c_dev, ctrl_wbuf, len, I2C_TEST_SLAVE_ADDR);
	CTRL_EXPECT(ret == 0, "%s i2c_write(%zu) rc=%d", ctx, len, ret);
}

static void ctrl_read(size_t len, const char *ctx)
{
	int ret;

	ret = i2c_read(master_i2c_dev, ctrl_rbuf, len, I2C_TEST_SLAVE_ADDR);
	CTRL_EXPECT(ret == 0, "%s i2c_read(%zu) rc=%d", ctx, len, ret);
	if (ret == 0) {
		ctrl_check_read(len, ctx);
	}
}

static void ctrl_write_read(size_t wlen, size_t rlen, const char *ctx)
{
	int ret;

	ctrl_fill_pattern(wlen);
	ret = i2c_write_read(master_i2c_dev, I2C_TEST_SLAVE_ADDR,
			     ctrl_wbuf, wlen, ctrl_rbuf, rlen);
	CTRL_EXPECT(ret == 0, "%s i2c_write_read(%zu,%zu) rc=%d",
		    ctx, wlen, rlen, ret);
	if (ret == 0) {
		ctrl_check_read(rlen, ctx);
	}
}

static void ctrl_write_stop_read(size_t wlen, size_t rlen, const char *ctx)
{
	ctrl_write(wlen, ctx);
	ctrl_read(rlen, ctx);
}

/* ========== ztest suite ========== */

static void *ctrl_suite_setup(void);

ZTEST_SUITE(i2c_pure_ctrl, NULL, ctrl_suite_setup, NULL, NULL, NULL);

/* 套件 setup：把共享引脚从 I3C 默认态切到 I2C。
 *
 * 放在 setup 而不是"第一个用例"：ztest 的用例执行顺序不是源码顺序，用例间
 * 的先后不可依赖；setup 一定在所有用例之前执行。组间不做收尾恢复 —— 下一组
 * i3c 的 i3c_pins 会把引脚切回去。 */
static void *ctrl_suite_setup(void)
{
	int rc = pinctrl_apply_state(PINCTRL_DT_DEV_CONFIG_GET(DT_NODELABEL(i3c5)),
				     PINCTRL_STATE_PRIV_START);

	zassert_ok(rc, "switch i3c5 pins to I2C failed: %d", rc);
	k_sleep(K_MSEC(20));	/* 等对核 target 完成注册 */
	return NULL;
}

/* ========== 各测试项 ========== */

ZTEST(i2c_pure_ctrl, write_1)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_1)) {
		ctrl_test_end(I2C_TEST_WRITE_1);
		return;
	}
	ctrl_write(1, "write_1");
	ctrl_test_end(I2C_TEST_WRITE_1);
}

ZTEST(i2c_pure_ctrl, write_8)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_8)) {
		ctrl_test_end(I2C_TEST_WRITE_8);
		return;
	}
	ctrl_write(8, "write_8");
	ctrl_test_end(I2C_TEST_WRITE_8);
}

ZTEST(i2c_pure_ctrl, write_9)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_9)) {
		ctrl_test_end(I2C_TEST_WRITE_9);
		return;
	}
	ctrl_write(9, "write_9");
	ctrl_test_end(I2C_TEST_WRITE_9);
}

ZTEST(i2c_pure_ctrl, write_100)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_100)) {
		ctrl_test_end(I2C_TEST_WRITE_100);
		return;
	}
	ctrl_write(100, "write_100");
	ctrl_test_end(I2C_TEST_WRITE_100);
}

ZTEST(i2c_pure_ctrl, write_256)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_256)) {
		ctrl_test_end(I2C_TEST_WRITE_256);
		return;
	}
	ctrl_write(256, "write_256");
	ctrl_test_end(I2C_TEST_WRITE_256);
}

ZTEST(i2c_pure_ctrl, read_1)
{
	if (!ctrl_test_begin(I2C_TEST_READ_1)) {
		ctrl_test_end(I2C_TEST_READ_1);
		return;
	}
	ctrl_read(1, "read_1");
	ctrl_test_end(I2C_TEST_READ_1);
}

ZTEST(i2c_pure_ctrl, read_8)
{
	if (!ctrl_test_begin(I2C_TEST_READ_8)) {
		ctrl_test_end(I2C_TEST_READ_8);
		return;
	}
	ctrl_read(8, "read_8");
	ctrl_test_end(I2C_TEST_READ_8);
}

ZTEST(i2c_pure_ctrl, read_16)
{
	if (!ctrl_test_begin(I2C_TEST_READ_16)) {
		ctrl_test_end(I2C_TEST_READ_16);
		return;
	}
	ctrl_read(16, "read_16");
	ctrl_test_end(I2C_TEST_READ_16);
}

ZTEST(i2c_pure_ctrl, read_32)
{
	if (!ctrl_test_begin(I2C_TEST_READ_32)) {
		ctrl_test_end(I2C_TEST_READ_32);
		return;
	}
	ctrl_read(32, "read_32");
	ctrl_test_end(I2C_TEST_READ_32);
}

ZTEST(i2c_pure_ctrl, read_256)
{
	if (!ctrl_test_begin(I2C_TEST_READ_256)) {
		ctrl_test_end(I2C_TEST_READ_256);
		return;
	}
	ctrl_read(256, "read_256");
	ctrl_test_end(I2C_TEST_READ_256);
}

ZTEST(i2c_pure_ctrl, write_read_1)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_READ_1)) {
		ctrl_test_end(I2C_TEST_WRITE_READ_1);
		return;
	}
	ctrl_write_read(1, 1, "write_read_1");
	ctrl_test_end(I2C_TEST_WRITE_READ_1);
}

ZTEST(i2c_pure_ctrl, write_read_16)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_READ_16)) {
		ctrl_test_end(I2C_TEST_WRITE_READ_16);
		return;
	}
	ctrl_write_read(16, 16, "write_read_16");
	ctrl_test_end(I2C_TEST_WRITE_READ_16);
}

ZTEST(i2c_pure_ctrl, write_read_32)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_READ_32)) {
		ctrl_test_end(I2C_TEST_WRITE_READ_32);
		return;
	}
	ctrl_write_read(32, 32, "write_read_32");
	ctrl_test_end(I2C_TEST_WRITE_READ_32);
}

ZTEST(i2c_pure_ctrl, write_stop_read_1)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_STOP_READ_1)) {
		ctrl_test_end(I2C_TEST_WRITE_STOP_READ_1);
		return;
	}
	ctrl_write_stop_read(1, 1, "write_stop_read_1");
	ctrl_test_end(I2C_TEST_WRITE_STOP_READ_1);
}

ZTEST(i2c_pure_ctrl, write_stop_read_16)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_STOP_READ_16)) {
		ctrl_test_end(I2C_TEST_WRITE_STOP_READ_16);
		return;
	}
	ctrl_write_stop_read(16, 16, "write_stop_read_16");
	ctrl_test_end(I2C_TEST_WRITE_STOP_READ_16);
}

ZTEST(i2c_pure_ctrl, write_stop_read_32)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_STOP_READ_32)) {
		ctrl_test_end(I2C_TEST_WRITE_STOP_READ_32);
		return;
	}
	ctrl_write_stop_read(32, 32, "write_stop_read_32");
	ctrl_test_end(I2C_TEST_WRITE_STOP_READ_32);
}

/* multi_msg_4（一个 transfer 内 W1→R1→W1→R16，段间 RESTART、无 STOP）
 * 2026-11-13 按用户裁定暂时屏蔽：驱动从机侧不支持 repeated-START 多段
 * （第 2 写段不触发 write_requested；上一读段的预取字节使下一读段前移 1）。
 * 缺陷记录见 reports/2026-11-13-1/itest_driver_test/i2c_repeated_start_multi_msg-驱动问题单.md
 * 驱动修复后把下面整块恢复即可（对核同名套件在 i2c_pure_target.c 中一并恢复）。
 *
ZTEST(i2c_pure_ctrl, multi_msg_4)
{
	struct i2c_msg msgs[4];
	int ret;

	if (!ctrl_test_begin(I2C_TEST_MULTI_MSG_4)) {
		ctrl_test_end(I2C_TEST_MULTI_MSG_4);
		return;
	}

	ctrl_fill_pattern(2);
	msgs[0].buf = &ctrl_wbuf[0];
	msgs[0].len = 1;
	msgs[0].flags = I2C_MSG_WRITE;
	msgs[1].buf = &ctrl_rbuf[0];
	msgs[1].len = 1;
	msgs[1].flags = I2C_MSG_READ | I2C_MSG_RESTART;
	// 每个数据帧的首字节都必须是 pattern 起点 0x80（从机按帧首字节
	// 识别数据帧并复位帧内序号）。
	msgs[2].buf = &ctrl_wbuf[0];
	msgs[2].len = 1;
	msgs[2].flags = I2C_MSG_WRITE | I2C_MSG_RESTART;
	msgs[3].buf = &ctrl_rbuf[1];
	msgs[3].len = 16;
	msgs[3].flags = I2C_MSG_READ | I2C_MSG_RESTART | I2C_MSG_STOP;

	ret = i2c_transfer(master_i2c_dev, msgs, 4, I2C_TEST_SLAVE_ADDR);

	CTRL_EXPECT(ret == 0, "multi_msg_4 i2c_transfer rc=%d", ret);
	if (ret == 0) {
		CTRL_EXPECT(ctrl_rbuf[0] == (uint8_t)I2C_TEST_READ_BASE,
			    "multi_msg_4 rd0 0x%02x != 0x%02x",
			    ctrl_rbuf[0], I2C_TEST_READ_BASE);
		for (size_t i = 0; i < 16; i++) {
			uint8_t expected = (uint8_t)(I2C_TEST_READ_BASE + i);

			CTRL_EXPECT(ctrl_rbuf[1 + i] == expected,
				    "multi_msg_4 rd[%zu] 0x%02x != 0x%02x",
				    i, ctrl_rbuf[1 + i], expected);
		}
	}
	ctrl_test_end(I2C_TEST_MULTI_MSG_4);
}
*/

ZTEST(i2c_pure_ctrl, burst_rw)
{
	int ret;

	if (!ctrl_test_begin(I2C_TEST_BURST_RW)) {
		ctrl_test_end(I2C_TEST_BURST_RW);
		return;
	}

	ctrl_fill_pattern(9);
	/* burst write：[start_addr][data...] */
	ret = i2c_burst_write(master_i2c_dev, I2C_TEST_SLAVE_ADDR,
			      I2C_TEST_PATTERN_BASE, &ctrl_wbuf[1], 8);
	CTRL_EXPECT(ret == 0, "burst_rw write rc=%d", ret);

	/* burst read：[start_addr] + read N（repeated START） */
	ret = i2c_burst_read(master_i2c_dev, I2C_TEST_SLAVE_ADDR,
			     I2C_TEST_PATTERN_BASE, ctrl_rbuf, 8);
	CTRL_EXPECT(ret == 0, "burst_rw read rc=%d", ret);
	if (ret == 0) {
		ctrl_check_read(8, "burst_rw");
	}
	ctrl_test_end(I2C_TEST_BURST_RW);
}

ZTEST(i2c_pure_ctrl, quick_command)
{
	uint8_t dummy = 0;
	int ret;

	if (!ctrl_test_begin(I2C_TEST_QUICK_COMMAND)) {
		ctrl_test_end(I2C_TEST_QUICK_COMMAND);
		return;
	}

	/* len == 0 ⇒ 驱动走 quick command 分支（只发地址 + STOP，无数据字节）。 */
	ret = i2c_write(master_i2c_dev, &dummy, 0, I2C_TEST_SLAVE_ADDR);

	CTRL_EXPECT(ret == 0, "quick_command i2c_write(0) rc=%d", ret);
	ctrl_test_end(I2C_TEST_QUICK_COMMAND);
}

ZTEST(i2c_pure_ctrl, back_to_back_8x8)
{
	if (!ctrl_test_begin(I2C_TEST_BACK_TO_BACK_8X8)) {
		ctrl_test_end(I2C_TEST_BACK_TO_BACK_8X8);
		return;
	}

	for (int i = 0; i < 8; i++) {
		ctrl_write(8, "back_to_back_8x8");
		ctrl_read(8, "back_to_back_8x8");
	}
	ctrl_test_end(I2C_TEST_BACK_TO_BACK_8X8);
}

ZTEST(i2c_pure_ctrl, nack_bad_addr)
{
	uint8_t b = I2C_TEST_PATTERN_BASE;
	int ret;

	if (!ctrl_test_begin(I2C_TEST_NACK_BAD_ADDR)) {
		ctrl_test_end(I2C_TEST_NACK_BAD_ADDR);
		return;
	}

	ret = i2c_write(master_i2c_dev, &b, 1, I2C_TEST_BAD_ADDR);

	CTRL_EXPECT(ret != 0, "bad-addr write unexpectedly rc=%d", ret);

	/* 地址失效类操作后必须恢复寻址（qsh-test-gen §1.6 第 10 条）。 */
	k_sleep(K_MSEC(5));
	ret = i2c_write(master_i2c_dev, &b, 1, I2C_TEST_SLAVE_ADDR);
	CTRL_EXPECT(ret == 0, "nack_bad_addr recovery rc=%d", ret);
	ctrl_test_end(I2C_TEST_NACK_BAD_ADDR);
}

ZTEST(i2c_pure_ctrl, target_nack_write)
{
	uint8_t frame[4] = {
		I2C_TEST_NACK_MARK,
		(uint8_t)I2C_TEST_PATTERN_BASE,
		(uint8_t)(I2C_TEST_PATTERN_BASE + 1),
		(uint8_t)(I2C_TEST_PATTERN_BASE + 2),
	};
	uint8_t b = I2C_TEST_PATTERN_BASE;
	int ret;

	if (!ctrl_test_begin(I2C_TEST_TARGET_NACK_WRITE)) {
		ctrl_test_end(I2C_TEST_TARGET_NACK_WRITE);
		return;
	}

	/* 从机收到首字节 0x58 后对该帧置 NACK ⇒ 主机写到第 2 字节前失败。 */
	ret = i2c_write(master_i2c_dev, frame, sizeof(frame),
			I2C_TEST_SLAVE_ADDR);

	CTRL_EXPECT(ret != 0, "target NACK not observed: rc=%d", ret);

	k_sleep(K_MSEC(5));
	ret = i2c_write(master_i2c_dev, &b, 1, I2C_TEST_SLAVE_ADDR);
	CTRL_EXPECT(ret == 0, "target_nack_write recovery rc=%d", ret);
	ctrl_test_end(I2C_TEST_TARGET_NACK_WRITE);
}

/* 波形观测：20 轮 × 16B 写读，轮间 100ms 静默（示波器单次触发可抓拍）。 */
ZTEST(i2c_pure_ctrl, i2c_wave)
{
	if (!ctrl_test_begin(I2C_TEST_WAVE)) {
		ctrl_test_end(I2C_TEST_WAVE);
		return;
	}

	for (int round = 0; round < I2C_WAVE_ROUNDS; round++) {
		ctrl_write(I2C_WAVE_LEN, "i2c_wave");
		ctrl_read(I2C_WAVE_LEN, "i2c_wave");
		k_sleep(K_MSEC(I2C_WAVE_ROUND_DELAY_MS));
	}

	ZT_INFO("i2c_wave", "rounds=%d,delay_ms=%d,rate_khz=400",
		I2C_WAVE_ROUNDS, I2C_WAVE_ROUND_DELAY_MS);
	ctrl_test_end(I2C_TEST_WAVE);
}

/* 运行时速率档矩阵：原工程按 DT bus-frequency 分了 100K/400K/1M 三个 case，
 * 单个套件镜像里只能运行时切档（i2c_configure + i2c_reenable 延迟生效）。
 * 每档跑一组 16B 写 + 16B 读（功能正确性），并对 100K/400K 两档计时自证
 * 切档真的生效（只调 i2c_configure 不算证据）。 */
ZTEST(i2c_pure_ctrl, speed_matrix)
{
	static const struct {
		uint32_t speed;
		const char *ctx;
	} stages[] = {
		{ I2C_SPEED_STANDARD,   "speed_100k" },
		{ I2C_SPEED_FAST,       "speed_400k" },
		{ I2C_SPEED_FAST_PLUS,  "speed_1m" },
	};
	uint32_t cyc_100k = 0, cyc_400k = 0;

	if (!ctrl_test_begin(I2C_TEST_SPEED_MATRIX)) {
		ctrl_test_end(I2C_TEST_SPEED_MATRIX);
		return;
	}

	for (size_t i = 0; i < ARRAY_SIZE(stages); i++) {
		uint32_t t0;

		ctrl_apply_speed(stages[i].speed, stages[i].ctx);
		k_sleep(K_MSEC(2));
		t0 = k_cycle_get_32();
		ctrl_write(16, stages[i].ctx);
		ctrl_read(16, stages[i].ctx);

		if (stages[i].speed == I2C_SPEED_STANDARD) {
			cyc_100k = k_cycle_get_32() - t0;
		} else if (stages[i].speed == I2C_SPEED_FAST) {
			cyc_400k = k_cycle_get_32() - t0;
		}
	}

	/* 自证运行时切档生效：100K 一轮写读必须明显慢于 400K。 */
	CTRL_EXPECT(cyc_100k > cyc_400k,
		    "runtime speed switch not effective: 100k %u cyc <= 400k %u cyc",
		    cyc_100k, cyc_400k);
	ZT_INFO("speed_matrix", "cyc_100k=%u,cyc_400k=%u",
		cyc_100k, cyc_400k);

	/* 下一项/下一轮回到 DT 档（400K）。 */
	ctrl_apply_speed(ctrl_dt_speed(), "restore");
	ctrl_test_end(I2C_TEST_SPEED_MATRIX);
}
