/*
 * Copyright (c) 2026 LinkedSemi
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * 纯 I2C 测试 —— cpu2 master 侧（i2c5，从机地址 0x58）。
 *
 * 每个测试项一个 ZTEST：先发 CMD_TEST_START <id>（从机 ISR 复位该项记账），
 * 执行本项的真实 I2C 传输，最后发 CMD_TEST_END <id> <result>（从机
 * dispatcher 运行同名 ztest 套件做判定）。断言失败由 zassert 输出，
 * harness 按双核同名项双 PASS 判该项通过。
 *
 * 总线速率取自设备树 i2c5.bus-frequency（case 的 controller.overlay 决定）；
 * CONFIG_I2C_TEST_WAVE_ALT_RATE=y 时 i2c_wave 在 100K/400K 间逐轮交替。
 */

#include "i2c_test_protocol.h"

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/sys/time_units.h>
#include <zephyr/logging/log.h>
#include <zephyr/ztest.h>
#include <string.h>

#include "ztest_glue.h"
#include "rlog.h"
#include "test_results.h"

LOG_MODULE_REGISTER(i2c_master_test, LOG_LEVEL_INF);

const struct device *master_i2c_dev = DEVICE_DT_GET(DT_NODELABEL(i2c5));

/* 每项传输缓冲：最大 512B（write_256 / read_256 / wave 用 16B）。 */
static uint8_t ctrl_wbuf[512];
static uint8_t ctrl_rbuf[512];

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

/* 总线速率档：由 device tree 的 bus-frequency 导出（case overlay 选择）。 */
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
	/* 从机 dispatcher 收到 'E' 后运行同名 ztest 并输出逐项行；本核顺手
	 * drain，既给从核 mbox FIFO 腾空间，也让报告行及时汇入主核串口。 */
	k_sleep(K_MSEC(10));
	(void)rlog_relay_drain();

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

static void *i2c_ctrl_setup(void)
{
	LOG_INF("[CPU2 I2C_CTRL] master test started");

	if (!device_is_ready(master_i2c_dev)) {
		LOG_ERR("i2c5 not ready");
	}
	k_sleep(K_MSEC(20));
	return NULL;
}

/* 全部测试项跑完后通知从机打印汇总并发出 DONE（主核据此结束等待）。 */
static void i2c_ctrl_after(void *fixture)
{
	const uint8_t cmd = CMD_PRINT_SUMMARY;

	ARG_UNUSED(fixture);

	(void)ctrl_send_cmd(&cmd, 1);
	/* 从核收到 'P' 后由 dispatcher 重打汇总并发 DONE（单出口经 RLOG 回传）。
	 * 固定 20ms 睡眠会错过 DONE：改为在上限内持续 drain，直到收到 DONE。 */
	(void)rlog_wait_secondary_done(RLOG_TX_TIMEOUT_MS);
	(void)rlog_relay_drain();
}

ZTEST_SUITE(i2c, NULL, i2c_ctrl_setup, NULL, i2c_ctrl_after, NULL);

/* ========== 各测试项 ========== */

ZTEST(i2c, write_1)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_1)) {
		ctrl_test_end(I2C_TEST_WRITE_1);
		return;
	}
	ctrl_write(1, "write_1");
	ctrl_test_end(I2C_TEST_WRITE_1);
}

ZTEST(i2c, write_8)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_8)) {
		ctrl_test_end(I2C_TEST_WRITE_8);
		return;
	}
	ctrl_write(8, "write_8");
	ctrl_test_end(I2C_TEST_WRITE_8);
}

ZTEST(i2c, write_9)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_9)) {
		ctrl_test_end(I2C_TEST_WRITE_9);
		return;
	}
	ctrl_write(9, "write_9");
	ctrl_test_end(I2C_TEST_WRITE_9);
}

ZTEST(i2c, write_100)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_100)) {
		ctrl_test_end(I2C_TEST_WRITE_100);
		return;
	}
	ctrl_write(100, "write_100");
	ctrl_test_end(I2C_TEST_WRITE_100);
}

ZTEST(i2c, write_256)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_256)) {
		ctrl_test_end(I2C_TEST_WRITE_256);
		return;
	}
	ctrl_write(256, "write_256");
	ctrl_test_end(I2C_TEST_WRITE_256);
}

ZTEST(i2c, read_1)
{
	if (!ctrl_test_begin(I2C_TEST_READ_1)) {
		ctrl_test_end(I2C_TEST_READ_1);
		return;
	}
	ctrl_read(1, "read_1");
	ctrl_test_end(I2C_TEST_READ_1);
}

ZTEST(i2c, read_8)
{
	if (!ctrl_test_begin(I2C_TEST_READ_8)) {
		ctrl_test_end(I2C_TEST_READ_8);
		return;
	}
	ctrl_read(8, "read_8");
	ctrl_test_end(I2C_TEST_READ_8);
}

ZTEST(i2c, read_16)
{
	if (!ctrl_test_begin(I2C_TEST_READ_16)) {
		ctrl_test_end(I2C_TEST_READ_16);
		return;
	}
	ctrl_read(16, "read_16");
	ctrl_test_end(I2C_TEST_READ_16);
}

ZTEST(i2c, read_32)
{
	if (!ctrl_test_begin(I2C_TEST_READ_32)) {
		ctrl_test_end(I2C_TEST_READ_32);
		return;
	}
	ctrl_read(32, "read_32");
	ctrl_test_end(I2C_TEST_READ_32);
}

ZTEST(i2c, read_256)
{
	if (!ctrl_test_begin(I2C_TEST_READ_256)) {
		ctrl_test_end(I2C_TEST_READ_256);
		return;
	}
	ctrl_read(256, "read_256");
	ctrl_test_end(I2C_TEST_READ_256);
}

ZTEST(i2c, write_read_1)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_READ_1)) {
		ctrl_test_end(I2C_TEST_WRITE_READ_1);
		return;
	}
	ctrl_write_read(1, 1, "write_read_1");
	ctrl_test_end(I2C_TEST_WRITE_READ_1);
}

ZTEST(i2c, write_read_16)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_READ_16)) {
		ctrl_test_end(I2C_TEST_WRITE_READ_16);
		return;
	}
	ctrl_write_read(16, 16, "write_read_16");
	ctrl_test_end(I2C_TEST_WRITE_READ_16);
}

ZTEST(i2c, write_read_32)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_READ_32)) {
		ctrl_test_end(I2C_TEST_WRITE_READ_32);
		return;
	}
	ctrl_write_read(32, 32, "write_read_32");
	ctrl_test_end(I2C_TEST_WRITE_READ_32);
}

ZTEST(i2c, write_stop_read_1)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_STOP_READ_1)) {
		ctrl_test_end(I2C_TEST_WRITE_STOP_READ_1);
		return;
	}
	ctrl_write_stop_read(1, 1, "write_stop_read_1");
	ctrl_test_end(I2C_TEST_WRITE_STOP_READ_1);
}

ZTEST(i2c, write_stop_read_16)
{
	if (!ctrl_test_begin(I2C_TEST_WRITE_STOP_READ_16)) {
		ctrl_test_end(I2C_TEST_WRITE_STOP_READ_16);
		return;
	}
	ctrl_write_stop_read(16, 16, "write_stop_read_16");
	ctrl_test_end(I2C_TEST_WRITE_STOP_READ_16);
}

ZTEST(i2c, write_stop_read_32)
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
 * 软件适配只支持 2 段读写，不支持 4 段。
 * 缺陷记录见 reports/2026-11-13-1/itest_driver_test/i2c_repeated_start_multi_msg-驱动问题单.md
 * 驱动修复后把下面整块恢复即可（对核同名套件在 i2c_slave_test.c 中一并恢复）。
 *
ZTEST(i2c, multi_msg_4)
{
	struct i2c_msg msgs[4];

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

	int ret = i2c_transfer(master_i2c_dev, msgs, 4, I2C_TEST_SLAVE_ADDR);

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

ZTEST(i2c, burst_rw)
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

ZTEST(i2c, quick_command)
{
	uint8_t dummy = 0;

	if (!ctrl_test_begin(I2C_TEST_QUICK_COMMAND)) {
		ctrl_test_end(I2C_TEST_QUICK_COMMAND);
		return;
	}

	/* len == 0 ⇒ 驱动走 quick command 分支（只发地址 + STOP，无数据字节）。 */
	int ret = i2c_write(master_i2c_dev, &dummy, 0, I2C_TEST_SLAVE_ADDR);

	CTRL_EXPECT(ret == 0, "quick_command i2c_write(0) rc=%d", ret);
	ctrl_test_end(I2C_TEST_QUICK_COMMAND);
}

ZTEST(i2c, back_to_back_8x8)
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

ZTEST(i2c, nack_bad_addr)
{
	uint8_t b = I2C_TEST_PATTERN_BASE;

	if (!ctrl_test_begin(I2C_TEST_NACK_BAD_ADDR)) {
		ctrl_test_end(I2C_TEST_NACK_BAD_ADDR);
		return;
	}

	int ret = i2c_write(master_i2c_dev, &b, 1, I2C_TEST_BAD_ADDR);

	CTRL_EXPECT(ret != 0, "bad-addr write unexpectedly rc=%d", ret);

	/* 地址失效类操作后必须恢复寻址（qsh-test-gen §1.6 第 10 条）。 */
	k_sleep(K_MSEC(5));
	ret = i2c_write(master_i2c_dev, &b, 1, I2C_TEST_SLAVE_ADDR);
	CTRL_EXPECT(ret == 0, "nack_bad_addr recovery rc=%d", ret);
	ctrl_test_end(I2C_TEST_NACK_BAD_ADDR);
}

ZTEST(i2c, target_nack_write)
{
	uint8_t frame[4] = {
		I2C_TEST_NACK_MARK,
		(uint8_t)I2C_TEST_PATTERN_BASE,
		(uint8_t)(I2C_TEST_PATTERN_BASE + 1),
		(uint8_t)(I2C_TEST_PATTERN_BASE + 2),
	};
	uint8_t b = I2C_TEST_PATTERN_BASE;

	if (!ctrl_test_begin(I2C_TEST_TARGET_NACK_WRITE)) {
		ctrl_test_end(I2C_TEST_TARGET_NACK_WRITE);
		return;
	}

	/* 从机收到首字节 0x58 后对该帧置 NACK ⇒ 主机写到第 2 字节前失败。 */
	int ret = i2c_write(master_i2c_dev, frame, sizeof(frame),
			    I2C_TEST_SLAVE_ADDR);

	CTRL_EXPECT(ret != 0, "target NACK not observed: rc=%d", ret);

	k_sleep(K_MSEC(5));
	ret = i2c_write(master_i2c_dev, &b, 1, I2C_TEST_SLAVE_ADDR);
	CTRL_EXPECT(ret == 0, "target_nack_write recovery rc=%d", ret);
	ctrl_test_end(I2C_TEST_TARGET_NACK_WRITE);
}

ZTEST(i2c, i2c_wave)
{
#if defined(CONFIG_I2C_TEST_WAVE_ALT_RATE)
	uint32_t cyc_100k = 0, cyc_400k = 0;
	uint32_t n_100k = 0, n_400k = 0;
#endif

	if (!ctrl_test_begin(I2C_TEST_WAVE)) {
		ctrl_test_end(I2C_TEST_WAVE);
		return;
	}

	for (int round = 0; round < I2C_WAVE_ROUNDS; round++) {
#if defined(CONFIG_I2C_TEST_WAVE_ALT_RATE)
		uint32_t speed = (round & 1) ? I2C_SPEED_FAST : I2C_SPEED_STANDARD;
		uint32_t t0;

		ctrl_apply_speed(speed, "wave");
		t0 = k_cycle_get_32();
#endif
		ctrl_write(I2C_WAVE_LEN, "i2c_wave");
		ctrl_read(I2C_WAVE_LEN, "i2c_wave");

#if defined(CONFIG_I2C_TEST_WAVE_ALT_RATE)
		{
			uint32_t dt = k_cycle_get_32() - t0;

			if (speed == I2C_SPEED_STANDARD) {
				cyc_100k += dt;
				n_100k++;
			} else {
				cyc_400k += dt;
				n_400k++;
			}
		}
#endif
		k_sleep(K_MSEC(I2C_WAVE_ROUND_DELAY_MS));
	}

#if defined(CONFIG_I2C_TEST_WAVE_ALT_RATE)
	{
		uint32_t avg_us_100k = n_100k ? k_cyc_to_us_floor32(cyc_100k / n_100k) : 0;
		uint32_t avg_us_400k = n_400k ? k_cyc_to_us_floor32(cyc_400k / n_400k) : 0;
		uint32_t ratio_x100 = avg_us_400k ?
			(uint32_t)(((uint64_t)avg_us_100k * 100U) / avg_us_400k) : 0;

		ZT_INFO("i2c_wave",
			"rounds=%d,delay_ms=%d,rate_khz=100alt400,n_100k=%u,n_400k=%u,"
			"avg_us_100k=%u,avg_us_400k=%u,ratio_100k_over_400k=%u.%02u",
			I2C_WAVE_ROUNDS, I2C_WAVE_ROUND_DELAY_MS,
			n_100k, n_400k, avg_us_100k, avg_us_400k,
			ratio_x100 / 100U, ratio_x100 % 100U);

		/* 自证运行时速率切换生效（理论比值 ~4；固定软件开销稀释后
		 * 取 [2.5, 6.0]，超界说明切换没生效，须查根因）。 */
		CTRL_EXPECT(avg_us_100k > avg_us_400k,
			    "100K avg_us=%u not > 400K avg_us=%u",
			    avg_us_100k, avg_us_400k);
		CTRL_EXPECT(ratio_x100 >= 250U && ratio_x100 <= 600U,
			    "100K/400K ratio %u.%02u out of [2.50,6.00]",
			    ratio_x100 / 100U, ratio_x100 % 100U);
	}
#else
	ZT_INFO("i2c_wave", "rounds=%d,delay_ms=%d,rate_khz=%u",
		I2C_WAVE_ROUNDS, I2C_WAVE_ROUND_DELAY_MS,
		ctrl_dt_speed() == I2C_SPEED_FAST_PLUS ? 1000U :
		(ctrl_dt_speed() == I2C_SPEED_FAST ? 400U : 100U));
#endif
	ctrl_test_end(I2C_TEST_WAVE);
}
