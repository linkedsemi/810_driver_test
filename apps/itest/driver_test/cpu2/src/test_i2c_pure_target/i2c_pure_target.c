/*
 * Copyright (c) 2026 LinkedSemi
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * 纯 I2C 功能/边界/异常测试 —— cpu2 target 侧（i2c6，地址 0x58）。
 *
 * 来源：projects/i2c（cpu1_i2c_slave/src/i2c_slave_test.c，2026-11-13 版）。
 * 迁移改动：
 *   - 去掉 rlog / test_results：逐项结果直接由 ztest 记账，结构化结果走
 *     框架结果面；不再有 'P' 汇总命令（框架收口）。
 *   - test_main 的 dispatcher 启动改为 SYS_INIT（框架下 test_main 由 glue 停泊）。
 *   - 每项一个单用例 dispatch 套件：'E' 事件携带 test_id，dispatcher 按名字
 *     运行同名套件做判定。
 *   - 新增 i2c_pins 非 dispatch 套件：本组开始前把共享引脚切到 I2C。
 *
 * ISR 逐字节解析（只记账不打印）：
 *   'S' <id>            : 复位该项计数并记录 current_test_id
 *   'E' <id> <result>   : 投递 TEST_END 事件，dispatcher 运行同名 ztest 套件
 *   其他首字节          : 数据帧 —— 按 I2C_TEST_PATTERN_BASE 递增校验并累计
 */

#include "i2c_pure_test_protocol.h"

#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/logging/log.h>
#include <zephyr/ztest.h>
#include <zephyr/ztest_test.h>
#include <string.h>

LOG_MODULE_REGISTER(i2c_pure_slave_test, LOG_LEVEL_INF);

static const struct device *const slave_i2c_dev = DEVICE_DT_GET(DT_NODELABEL(i2c6));

/* 读返回缓冲：0xAA + i（controller 侧逐字节校验）。 */
static uint8_t i2c_tgt_tx_buf[256];

/* 读序列索引（每个读传输在地址阶段复位）。 */
static volatile uint16_t tgt_tx_idx;

/* 命令解析状态机（ISR 上下文：只记账）。 */
enum rx_state {
	RX_FRAME_FIRST,		/* 一次写传输的首字节 */
	RX_CMD_START_ID,	/* 已收 'S'，等 test_id */
	RX_CMD_END_ID,		/* 已收 'E'，等 test_id */
	RX_CMD_END_RESULT,	/* 已收 'E' <id>，等 ctrl_result */
	RX_DATA,		/* 数据帧剩余字节 */
	RX_IGNORE,		/* 命令帧剩余字节（忽略） */
};

static volatile enum rx_state tgt_rx_state;
static volatile uint32_t tgt_frame_bytes;	/* 当前写帧已收字节数 */
static volatile uint8_t tgt_end_id;

/* 本测试项计数（'S' 复位） */
static volatile uint8_t current_test_id;
static volatile uint32_t tgt_write_len;
static volatile uint32_t tgt_write_frames;
static volatile uint32_t tgt_read_bytes;
static volatile uint32_t tgt_read_txns;
static volatile uint32_t tgt_data_idx;		/* 当前数据帧内的 pattern 序号 */
static volatile bool tgt_data_mismatch;
static volatile bool tgt_quick_seen;
static volatile bool tgt_nack_done;

/* 'E' 到达瞬间的计数快照。
 *
 * dispatcher 是异步的：主核发完 'E' 只等 10 ms 就发下一项的 'S'，而
 * z_ztest_run_test_suite() 起套件本身有开销（实测慢于这 10 ms）。若校验直接
 * 读实时计数，会读到下一项 'S' 已清零/已覆盖的值（实测：write_1 看到 256B、
 * write_stop_read_32 的 reason 里叠着前三项文本）。因此在 ISR 收到完整的
 * 'E' <id> <result> 的瞬间把计数打包进事件，dispatcher 只校验快照。
 * （与 i3c target 的 last_read_len 快照同一做法。） */
struct tgt_stats {
	uint32_t write_len;
	uint32_t write_frames;
	uint32_t read_bytes;
	uint32_t read_txns;
	bool data_mismatch;
	bool quick_seen;
	bool nack_done;
};

static struct tgt_stats tgt_snap;

/* 事件队列：ISR 只投递，dispatcher 线程做套件运行。 */
enum tgt_event_type {
	TGT_EVT_TEST_END,
};

struct tgt_event {
	uint8_t type;
	uint8_t test_id;
	uint8_t ctrl_result;
	struct tgt_stats snap;
};

/* 深度 32：主核发完一项只等 10 ms 就发下一项，而每项的 ztest 套件要
 * 15~30 ms；深度 16 在连续快项（23 项毫秒级）时逼近满队列，满队列会
 * 静默丢事件（该项无结果）。快照已让迟到的校验正确，这里只需不丢事件。 */
K_MSGQ_DEFINE(i2c_tgt_event_queue, sizeof(struct tgt_event), 32, 1);

#define DISPATCHER_STACK_SIZE 2048
static K_THREAD_STACK_DEFINE(i2c_dispatcher_stack, DISPATCHER_STACK_SIZE);
static struct k_thread i2c_dispatcher_thread;

static char tgt_fail_reason[256];
static bool tgt_failed;

#define TGT_EXPECT(cond, fmt, ...) \
	do { \
		if (!(cond)) { \
			int _rem = (int)sizeof(tgt_fail_reason) - \
				   (int)strlen(tgt_fail_reason); \
			if (_rem > 0) { \
				snprintf(tgt_fail_reason + strlen(tgt_fail_reason), \
					 (size_t)_rem, fmt "; ", ##__VA_ARGS__); \
			} \
			tgt_failed = true; \
		} \
	} while (0)

static void reset_item_state(uint8_t id)
{
	current_test_id = id;
	tgt_write_len = 0;
	tgt_write_frames = 0;
	tgt_read_bytes = 0;
	tgt_read_txns = 0;
	tgt_data_idx = 0;
	tgt_data_mismatch = false;
	tgt_quick_seen = false;
	tgt_nack_done = false;
	tgt_frame_bytes = 0;
	tgt_tx_idx = 0;
	/* 判词（tgt_failed/tgt_fail_reason）只在 dispatcher 跑套件前重置。
	 * 这里也曾清这两项，但 reset_item_state() 是 ISR 上下文、由下一项的
	 * 'S' 触发：主核在上一项的校验还没跑完时就发了 'S'，会把刚写好的判词
	 * 清空 —— 实测表现为 speed_matrix 失败但 reason 为空。 */
}

static void tgt_push_byte(uint8_t val)
{
	if (val != (uint8_t)(I2C_TEST_PATTERN_BASE + tgt_data_idx)) {
		tgt_data_mismatch = true;
	}
	tgt_data_idx++;
	/* 计数无条件累加（i2c_wave 一轮累计 I2C_WAVE_ROUNDS*I2C_WAVE_LEN B）；pattern 校验在 ISR 内
	 * 逐字节完成，不依赖缓冲。 */
	tgt_write_len++;
}

/* ============ i2c6 slave 回调（逐字节） ============ */

static int tgt_i2c_read_requested_cb(struct i2c_target_config *config, uint8_t *val)
{
	ARG_UNUSED(config);

	/* 地址阶段：每个读传输从 pattern 起点开始。 */
	tgt_read_txns++;
	tgt_tx_idx = 0;
	*val = i2c_tgt_tx_buf[tgt_tx_idx++];
	return 0;
}

/* 读字节计数只在 read_processed 里累加。
 *
 * 本驱动（zephyr/drivers/i2c/i2c_ls.c 从机 TXE 分支）在主机读 N 字节时
 * 会调用 read_processed N 次：地址阶段 read_requested 供出首字节后，每个
 * TXE 都供一个，末字节的 TXE 在 NACK/STOP 之前又触发一次（多出的字节留在
 * TX FIFO，单笔读不影响主机数据）。因此 read_processed 的次数恰是主机
 * 实际取走的字节数，read_requested 不重复计数。 */
static int tgt_i2c_read_processed_cb(struct i2c_target_config *config, uint8_t *val)
{
	ARG_UNUSED(config);

	*val = i2c_tgt_tx_buf[tgt_tx_idx++];
	tgt_read_bytes++;
	return 0;
}

static int tgt_i2c_write_requested_cb(struct i2c_target_config *config)
{
	ARG_UNUSED(config);

	tgt_rx_state = RX_FRAME_FIRST;
	tgt_frame_bytes = 0;
	tgt_tx_idx = 0;
	return 0;
}

static int tgt_i2c_write_received_cb(struct i2c_target_config *config, uint8_t val)
{
	ARG_UNUSED(config);

	tgt_frame_bytes++;

	switch (tgt_rx_state) {
	case RX_FRAME_FIRST:
		if (val == CMD_TEST_START) {
			tgt_rx_state = RX_CMD_START_ID;
		} else if (val == CMD_TEST_END) {
			tgt_rx_state = RX_CMD_END_ID;
		} else if (val == I2C_TEST_NACK_MARK &&
			   current_test_id == I2C_TEST_TARGET_NACK_WRITE) {
			/* 该项的触发帧：返回非 0 让驱动置 NACK。 */
			tgt_nack_done = true;
			tgt_rx_state = RX_IGNORE;
			return -EIO;
		} else {
			tgt_rx_state = RX_DATA;
			tgt_write_frames++;
			tgt_data_idx = 0;
			tgt_push_byte(val);
		}
		break;
	case RX_CMD_START_ID:
		reset_item_state(val);
		tgt_rx_state = RX_IGNORE;
		break;
	case RX_CMD_END_ID:
		tgt_end_id = val;
		tgt_rx_state = RX_CMD_END_RESULT;
		break;
	case RX_CMD_END_RESULT:
		{
			struct tgt_event evt = {
				.type = TGT_EVT_TEST_END,
				.test_id = tgt_end_id,
				.ctrl_result = val,
				.snap = {
					.write_len = tgt_write_len,
					.write_frames = tgt_write_frames,
					.read_bytes = tgt_read_bytes,
					.read_txns = tgt_read_txns,
					.data_mismatch = tgt_data_mismatch,
					.quick_seen = tgt_quick_seen,
					.nack_done = tgt_nack_done,
				},
			};

			(void)k_msgq_put(&i2c_tgt_event_queue, &evt, K_NO_WAIT);
		}
		tgt_rx_state = RX_IGNORE;
		break;
	case RX_DATA:
		tgt_push_byte(val);
		break;
	case RX_IGNORE:
	default:
		break;
	}

	return 0;
}

static int tgt_i2c_stop_cb(struct i2c_target_config *config)
{
	ARG_UNUSED(config);

	/* quick command：地址 + STOP、无数据字节。只在 quick_command 项有意义。 */
	if (tgt_rx_state == RX_FRAME_FIRST && tgt_frame_bytes == 0 &&
	    current_test_id == I2C_TEST_QUICK_COMMAND) {
		tgt_quick_seen = true;
	}
	tgt_rx_state = RX_FRAME_FIRST;
	return 0;
}

/* ============ 判定 ============ */

static void tgt_check_write(size_t expect_len, const char *ctx)
{
	TGT_EXPECT(tgt_snap.write_frames == 1, "%s frames %u != 1",
		   ctx, (unsigned)tgt_snap.write_frames);
	TGT_EXPECT(tgt_snap.write_len == expect_len,
		   "%s write_len %u != %u", ctx,
		   (unsigned)tgt_snap.write_len, (unsigned)expect_len);
	TGT_EXPECT(!tgt_snap.data_mismatch, "%s write pattern mismatch", ctx);
}

/* 读字节数按"实际取走 N，允许每笔读多 0~1 次回调"有界判定。
 *
 * i2c_ls.c 的从机 TXE 分支每触发一次就调一次 read_processed：主机读 N 字节
 * 时回调次数可能是 N 也可能是 N+1（末字节的 TXE 在 NACK/STOP 之前抢跑，
 * 多出的那次把字节塞进 TX FIFO），实测同一镜像里 0~1 次/笔波动（3 笔 16B
 * 读实测 49 次回调）。回调次数因此不能当作字节数等值断言。
 *
 * 数据面正确性由 controller 逐字节校验（每个读项都检查 0xAA+i pattern），
 * 本侧只守住"供出量合理"：下界 = 期望字节数，上界 = 期望 + 每笔最多 1 次。
 * 真正的丢字节/多发会超出这个界。 */
static void tgt_read_bytes_expect(const char *ctx, size_t min, size_t max)
{
	TGT_EXPECT(tgt_snap.read_bytes >= min && tgt_snap.read_bytes <= max,
		   "%s read_bytes %u not in [%u,%u]", ctx,
		   (unsigned)tgt_snap.read_bytes, (unsigned)min, (unsigned)max);
}

static void tgt_check_read(size_t expect_len, const char *ctx)
{
	TGT_EXPECT(tgt_snap.read_txns == 1, "%s read_txns %u != 1",
		   ctx, (unsigned)tgt_snap.read_txns);
	tgt_read_bytes_expect(ctx, expect_len,
			      expect_len + (size_t)tgt_snap.read_txns);
}

/* repeated-START 读段是否触发地址匹配（read_requested）由驱动/硬件决定，
 * 不能作为协议点 ⇒ 只校验"实际供出的字节量"（有界，见上）。 */
static void tgt_check_read_bytes(size_t expect_len, const char *ctx)
{
	tgt_read_bytes_expect(ctx, expect_len,
			      expect_len + (size_t)tgt_snap.read_txns);
}

static void validate_write_1(void)
{
	tgt_check_write(1, "write_1");
}

static void validate_write_8(void)
{
	tgt_check_write(8, "write_8");
}

static void validate_write_9(void)
{
	tgt_check_write(9, "write_9");
}

static void validate_write_100(void)
{
	tgt_check_write(100, "write_100");
}

static void validate_write_256(void)
{
	tgt_check_write(256, "write_256");
}

static void validate_read_1(void)
{
	tgt_check_read(1, "read_1");
}

static void validate_read_8(void)
{
	tgt_check_read(8, "read_8");
}

static void validate_read_16(void)
{
	tgt_check_read(16, "read_16");
}

static void validate_read_32(void)
{
	tgt_check_read(32, "read_32");
}

static void validate_read_256(void)
{
	tgt_check_read(256, "read_256");
}

static void validate_write_read_1(void)
{
	tgt_check_write(1, "write_read_1");
	tgt_check_read_bytes(1, "write_read_1");
}

static void validate_write_read_16(void)
{
	tgt_check_write(16, "write_read_16");
	tgt_check_read_bytes(16, "write_read_16");
}

static void validate_write_read_32(void)
{
	tgt_check_write(32, "write_read_32");
	tgt_check_read_bytes(32, "write_read_32");
}

static void validate_write_stop_read_1(void)
{
	tgt_check_write(1, "write_stop_read_1");
	tgt_check_read(1, "write_stop_read_1");
}

static void validate_write_stop_read_16(void)
{
	tgt_check_write(16, "write_stop_read_16");
	tgt_check_read(16, "write_stop_read_16");
}

static void validate_write_stop_read_32(void)
{
	tgt_check_write(32, "write_stop_read_32");
	tgt_check_read(32, "write_stop_read_32");
}

/* multi_msg_4 暂时屏蔽（2026-11-13 用户裁定）：驱动从机侧不支持
 * repeated-START 多段。恢复时把本函数、下面的套件/用例块与 suite.yaml
 * 条目一并取消注释，见 reports/2026-11-13-1/itest_driver_test/
 * i2c_repeated_start_multi_msg-驱动问题单.md。
static void validate_multi_msg_4(void)
{
	TGT_EXPECT(tgt_snap.write_frames == 2, "multi_msg_4 frames %u != 2",
		   (unsigned)tgt_snap.write_frames);
	TGT_EXPECT(tgt_snap.write_len == 2, "multi_msg_4 write_len %u != 2",
		   (unsigned)tgt_snap.write_len);
	TGT_EXPECT(!tgt_snap.data_mismatch, "multi_msg_4 write pattern mismatch");
	tgt_check_read_bytes(17, "multi_msg_4");
}
*/

static void validate_burst_rw(void)
{
	/* burst write = 一帧 [start_addr][8B]；burst read = 一帧 [start_addr] + 读 8B */
	TGT_EXPECT(tgt_snap.write_frames == 2, "burst_rw frames %u != 2",
		   (unsigned)tgt_snap.write_frames);
	TGT_EXPECT(tgt_snap.write_len == 10, "burst_rw write_len %u != 10",
		   (unsigned)tgt_snap.write_len);
	TGT_EXPECT(!tgt_snap.data_mismatch, "burst_rw write pattern mismatch");
	tgt_check_read_bytes(8, "burst_rw");
}

static void validate_quick_command(void)
{
	TGT_EXPECT(tgt_snap.quick_seen, "quick_command not observed");
}

static void validate_back_to_back_8x8(void)
{
	TGT_EXPECT(tgt_snap.write_frames == 8, "back_to_back frames %u != 8",
		   (unsigned)tgt_snap.write_frames);
	TGT_EXPECT(tgt_snap.write_len == 64, "back_to_back write_len %u != 64",
		   (unsigned)tgt_snap.write_len);
	TGT_EXPECT(!tgt_snap.data_mismatch, "back_to_back write pattern mismatch");
	TGT_EXPECT(tgt_snap.read_txns == 8, "back_to_back read_txns %u != 8",
		   (unsigned)tgt_snap.read_txns);
	tgt_read_bytes_expect("back_to_back", 64, 64 + 8);
}

static void validate_nack_bad_addr(void)
{
	/* 坏地址帧不会到达本从机；只校验恢复写。 */
	tgt_check_write(1, "nack_bad_addr recovery");
}

static void validate_target_nack_write(void)
{
	TGT_EXPECT(tgt_snap.nack_done, "target NACK frame not received");
	/* NACK 帧本身不计数据帧，恢复写计 1 帧 1 字节。 */
	tgt_check_write(1, "target_nack_write recovery");
}

static void validate_i2c_wave(void)
{
	TGT_EXPECT(tgt_snap.write_frames == I2C_WAVE_ROUNDS,
		   "i2c_wave frames %u != %d",
		   (unsigned)tgt_snap.write_frames, I2C_WAVE_ROUNDS);
	TGT_EXPECT(tgt_snap.write_len == (uint32_t)I2C_WAVE_ROUNDS * I2C_WAVE_LEN,
		   "i2c_wave write_bytes %u != %d",
		   (unsigned)tgt_snap.write_len, I2C_WAVE_ROUNDS * (int)I2C_WAVE_LEN);
	TGT_EXPECT(!tgt_snap.data_mismatch, "i2c_wave write pattern mismatch");
	TGT_EXPECT(tgt_snap.read_txns == I2C_WAVE_ROUNDS,
		   "i2c_wave read_txns %u != %d",
		   (unsigned)tgt_snap.read_txns, I2C_WAVE_ROUNDS);
	tgt_read_bytes_expect("i2c_wave",
			      (size_t)I2C_WAVE_ROUNDS * I2C_WAVE_LEN,
			      (size_t)I2C_WAVE_ROUNDS * (I2C_WAVE_LEN + 1));
}

/* speed_matrix：三档速率各一笔 16B 写 + 16B 读。 */
static void validate_speed_matrix(void)
{
	TGT_EXPECT(tgt_snap.write_frames == 3, "speed_matrix frames %u != 3",
		   (unsigned)tgt_snap.write_frames);
	TGT_EXPECT(tgt_snap.write_len == 48, "speed_matrix write_len %u != 48",
		   (unsigned)tgt_snap.write_len);
	TGT_EXPECT(!tgt_snap.data_mismatch, "speed_matrix write pattern mismatch");
	TGT_EXPECT(tgt_snap.read_txns == 3, "speed_matrix read_txns %u != 3",
		   (unsigned)tgt_snap.read_txns);
	tgt_read_bytes_expect("speed_matrix", 48, 48 + 3);
}

static void tgt_finish(void)
{
	/* 失败时把快照计数直接打出来：ztest 的 reason 只有 256 B，且判词一旦
	 * 被外部清掉就只剩空行，光看断言看不出是"哪条计数不对"。 */
	if (tgt_failed) {
		printk("[cpu2] tgt_fail: frames=%u wlen=%u rbytes=%u rtxns=%u "
		       "mism=%d quick=%d nack=%d\n",
		       (unsigned)tgt_snap.write_frames,
		       (unsigned)tgt_snap.write_len,
		       (unsigned)tgt_snap.read_bytes,
		       (unsigned)tgt_snap.read_txns,
		       (int)tgt_snap.data_mismatch,
		       (int)tgt_snap.quick_seen,
		       (int)tgt_snap.nack_done);
	}
	zassert_false(tgt_failed, "%s", tgt_fail_reason);
}

/* ========== Target ztest suites ==========
 *
 * 24 个单测试套件：套件名 == 测试项名（i2c_test_names[] 的字符串值，
 * strcmp 查表依赖，必须逐字符一致），dispatcher 按 'E' 携带的 test_id
 * 运行期调 z_ztest_run_test_suite() 运行对应套件。
 * 无 setup/before/after/teardown：校验全部基于 dispatcher 事件驱动的状态。
 */

/* 引脚模式用例：本组开始前把 i2c6 的共享引脚切到 I2C。
 *
 * 放在对核的组内用例里而不是套件 setup：框架跑一级组时先让对核把整组跑完，
 * 所以 cpu1 的 controller 拿总线之前，这条用例一定已经跑完。上一组（i3c）
 * 可能把这对引脚留在 I3C，这里显式切到 I2C；组间不做收尾恢复。 */
PINCTRL_DT_DEV_CONFIG_DECLARE(DT_NODELABEL(i3c6));

ZTEST_SUITE(i2c_pins, NULL, NULL, NULL, NULL, NULL);

ZTEST(i2c_pins, switch_io)
{
	int rc = pinctrl_apply_state(PINCTRL_DT_DEV_CONFIG_GET(DT_NODELABEL(i3c6)),
				     PINCTRL_STATE_PRIV_START);

	zassert_ok(rc, "switch i3c6 pins to I2C failed: %d", rc);
	zassert_true(device_is_ready(slave_i2c_dev), "i2c6 not ready");
}

ZTEST_SUITE(i2c_write_1, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_write_8, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_write_9, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_write_100, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_write_256, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_read_1, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_read_8, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_read_16, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_read_32, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_read_256, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_write_read_1, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_write_read_16, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_write_read_32, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_write_stop_read_1, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_write_stop_read_16, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_write_stop_read_32, NULL, NULL, NULL, NULL, NULL);
/* ZTEST_SUITE(i2c_multi_msg_4, ...)：暂时屏蔽（见 validate_multi_msg_4 上方说明） */
ZTEST_SUITE(i2c_burst_rw, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_quick_command, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_back_to_back_8x8, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_nack_bad_addr, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_target_nack_write, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_wave, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(i2c_speed_matrix, NULL, NULL, NULL, NULL, NULL);

ZTEST(i2c_write_1, i2c_write_1)
{
	validate_write_1();
	tgt_finish();
}

ZTEST(i2c_write_8, i2c_write_8)
{
	validate_write_8();
	tgt_finish();
}

ZTEST(i2c_write_9, i2c_write_9)
{
	validate_write_9();
	tgt_finish();
}

ZTEST(i2c_write_100, i2c_write_100)
{
	validate_write_100();
	tgt_finish();
}

ZTEST(i2c_write_256, i2c_write_256)
{
	validate_write_256();
	tgt_finish();
}

ZTEST(i2c_read_1, i2c_read_1)
{
	validate_read_1();
	tgt_finish();
}

ZTEST(i2c_read_8, i2c_read_8)
{
	validate_read_8();
	tgt_finish();
}

ZTEST(i2c_read_16, i2c_read_16)
{
	validate_read_16();
	tgt_finish();
}

ZTEST(i2c_read_32, i2c_read_32)
{
	validate_read_32();
	tgt_finish();
}

ZTEST(i2c_read_256, i2c_read_256)
{
	validate_read_256();
	tgt_finish();
}

ZTEST(i2c_write_read_1, i2c_write_read_1)
{
	validate_write_read_1();
	tgt_finish();
}

ZTEST(i2c_write_read_16, i2c_write_read_16)
{
	validate_write_read_16();
	tgt_finish();
}

ZTEST(i2c_write_read_32, i2c_write_read_32)
{
	validate_write_read_32();
	tgt_finish();
}

ZTEST(i2c_write_stop_read_1, i2c_write_stop_read_1)
{
	validate_write_stop_read_1();
	tgt_finish();
}

ZTEST(i2c_write_stop_read_16, i2c_write_stop_read_16)
{
	validate_write_stop_read_16();
	tgt_finish();
}

ZTEST(i2c_write_stop_read_32, i2c_write_stop_read_32)
{
	validate_write_stop_read_32();
	tgt_finish();
}

/* ZTEST(i2c_multi_msg_4, ...)：暂时屏蔽（见 validate_multi_msg_4 上方说明） */

ZTEST(i2c_burst_rw, i2c_burst_rw)
{
	validate_burst_rw();
	tgt_finish();
}

ZTEST(i2c_quick_command, i2c_quick_command)
{
	validate_quick_command();
	tgt_finish();
}

ZTEST(i2c_back_to_back_8x8, i2c_back_to_back_8x8)
{
	validate_back_to_back_8x8();
	tgt_finish();
}

ZTEST(i2c_nack_bad_addr, i2c_nack_bad_addr)
{
	validate_nack_bad_addr();
	tgt_finish();
}

ZTEST(i2c_target_nack_write, i2c_target_nack_write)
{
	validate_target_nack_write();
	tgt_finish();
}

ZTEST(i2c_wave, i2c_wave)
{
	validate_i2c_wave();
	tgt_finish();
}

ZTEST(i2c_speed_matrix, i2c_speed_matrix)
{
	validate_speed_matrix();
	tgt_finish();
}

/* ========== dispatcher ========== */

static void dispatcher_entry(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	while (true) {
		struct tgt_event evt;
		int ret = k_msgq_get(&i2c_tgt_event_queue, &evt, K_FOREVER);

		if (ret != 0) {
			continue;
		}

		if (evt.type == TGT_EVT_TEST_END && evt.test_id < I2C_TEST_COUNT) {
			/* 校验只针对 'E' 时刻的快照；判词每次重新初始化，避免
			 * 上一项的失败原因串到本项。 */
			tgt_snap = evt.snap;
			tgt_failed = false;
			tgt_fail_reason[0] = '\0';
			/* One console, two cores: name the core that is about to
			 * run this suite so its ztest lines are not mistaken for
			 * cpu1's.  Printed on this core's own UART5. */
			printk("[cpu2] %s\n", i2c_test_names[evt.test_id]);
			z_ztest_run_test_suite(i2c_test_names[evt.test_id],
					       false, 1, 1, NULL);
		}
	}
}

/* ============ 启动期：注册 target 并起 dispatcher ============ */

static struct i2c_target_callbacks i2c_cb = {
	.write_requested = tgt_i2c_write_requested_cb,
	.write_received = tgt_i2c_write_received_cb,
	.read_requested = tgt_i2c_read_requested_cb,
	.read_processed = tgt_i2c_read_processed_cb,
	.stop = tgt_i2c_stop_cb,
};

static struct i2c_target_config i2c_cfg = {
	.address = I2C_TEST_SLAVE_ADDR,
	.callbacks = &i2c_cb,
};

static int i2c_pure_target_boot(void)
{
	int rc;

	for (int i = 0; i < (int)sizeof(i2c_tgt_tx_buf); i++) {
		i2c_tgt_tx_buf[i] = (uint8_t)(I2C_TEST_READ_BASE + i);
	}

	reset_item_state(0);
	tgt_rx_state = RX_FRAME_FIRST;

	/* 只注册；引脚由 i2c_pins 用例在 I2C 组开始时切换。 */
	rc = i2c_target_register(slave_i2c_dev, &i2c_cfg);
	if (rc != 0) {
		LOG_ERR("i2c_target_register failed: %d", rc);
		return rc;
	}

	k_thread_create(&i2c_dispatcher_thread, i2c_dispatcher_stack,
			K_THREAD_STACK_SIZEOF(i2c_dispatcher_stack),
			dispatcher_entry, NULL, NULL, NULL,
			K_PRIO_COOP(5), 0, K_NO_WAIT);
	return 0;
}

SYS_INIT(i2c_pure_target_boot, APPLICATION, 80);
