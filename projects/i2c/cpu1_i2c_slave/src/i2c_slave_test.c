/*
 * Copyright (c) 2026 LinkedSemi
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * 纯 I2C 测试 —— cpu1 slave 侧（i2c6，地址 0x58）。
 *
 * ISR 逐字节解析（只记账不打印，§4.2）：
 *   'S' <id>            : 复位该项计数并记录 current_test_id
 *   'E' <id> <result>   : 投递 TEST_END 事件，dispatcher 运行同名 ztest 套件
 *   'P'                 : 投递 PRINT_SUMMARY 事件，打印汇总并发 DONE
 *   其他首字节          : 数据帧 —— 按 I2C_TEST_PATTERN_BASE 递增校验并累计
 *
 * 校验在 validate_<item>() 内按 dispatcher 事件驱动的状态进行；
 * 每个测试项一个单测试套件（套件名 == 测试项名），由 z_ztest_run_test_suite()
 * 按名称运行期调用。
 */

#include "i2c_slave_test.h"
#include "i2c_test_protocol.h"

#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/logging/log.h>
#include <zephyr/ztest.h>
#include <zephyr/ztest_test.h>
#include <string.h>

#include "rlog.h"
#include "test_results.h"

LOG_MODULE_REGISTER(i2c_slave_test, LOG_LEVEL_INF);

const struct device *slave_i2c_dev = DEVICE_DT_GET(DT_NODELABEL(i2c6));

/* 读返回缓冲：0xAA + i（master 侧逐字节校验）。 */
uint8_t tgt_tx_buf[256];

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
static volatile uint8_t tgt_write_data[512];
static volatile uint32_t tgt_write_len;
static volatile uint32_t tgt_write_frames;
static volatile uint32_t tgt_read_bytes;
static volatile uint32_t tgt_read_txns;
static volatile uint32_t tgt_data_idx;		/* 当前数据帧内的 pattern 序号 */
static volatile bool tgt_data_mismatch;
static volatile bool tgt_quick_seen;
static volatile bool tgt_nack_done;

/* 事件队列：ISR 只投递，dispatcher 线程做套件运行/打印。 */
enum tgt_event_type {
	TGT_EVT_TEST_END,
	TGT_EVT_PRINT_SUMMARY,
};

struct tgt_event {
	uint8_t type;
	uint8_t test_id;
	uint8_t ctrl_result;
};

K_MSGQ_DEFINE(tgt_event_queue, sizeof(struct tgt_event), 16, 1);

#define DISPATCHER_STACK_SIZE 2048
static K_THREAD_STACK_DEFINE(dispatcher_stack, DISPATCHER_STACK_SIZE);
static struct k_thread dispatcher_thread;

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
	tgt_failed = false;
	tgt_fail_reason[0] = '\0';
}

static void tgt_push_byte(uint8_t val)
{
	if (val != (uint8_t)(I2C_TEST_PATTERN_BASE + tgt_data_idx)) {
		tgt_data_mismatch = true;
	}
	tgt_data_idx++;
	/* 计数无条件累加（i2c_wave 一轮累计 ROUNDS*LEN B > 缓冲 512B），缓冲只留前
	 * 512B 供调试；pattern 校验在 ISR 内逐字节完成，不依赖缓冲。 */
	if (tgt_write_len < sizeof(tgt_write_data)) {
		tgt_write_data[tgt_write_len] = val;
	}
	tgt_write_len++;
}

/* ============ i2c6 slave 回调（逐字节） ============ */

static int tgt_i2c_read_requested_cb(struct i2c_target_config *config, uint8_t *val)
{
	ARG_UNUSED(config);

	/* 地址阶段：每个读传输从 pattern 起点开始。 */
	tgt_read_txns++;
	tgt_tx_idx = 0;
	*val = tgt_tx_buf[tgt_tx_idx++];
	tgt_read_bytes++;
	return 0;
}

static int tgt_i2c_read_processed_cb(struct i2c_target_config *config, uint8_t *val)
{
	ARG_UNUSED(config);

	*val = tgt_tx_buf[tgt_tx_idx++];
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
		} else if (val == CMD_PRINT_SUMMARY) {
			struct tgt_event evt = { .type = TGT_EVT_PRINT_SUMMARY };

			(void)k_msgq_put(&tgt_event_queue, &evt, K_NO_WAIT);
			tgt_rx_state = RX_IGNORE;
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
			};

			(void)k_msgq_put(&tgt_event_queue, &evt, K_NO_WAIT);
		}
		tgt_rx_state = RX_IGNORE;
		break;
	case RX_DATA:
		/* repeated START 时硬件可能不再产生地址匹配中断（驱动 workaround
		 * 注释亦如此），新写段首字节会直接落到 RX_DATA；按协议
		 * "数据帧首字节 = PATTERN_BASE" 复位帧内序号并另起一帧。 */
		if (val == (uint8_t)I2C_TEST_PATTERN_BASE) {
			tgt_write_frames++;
			tgt_data_idx = 0;
		}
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
	TGT_EXPECT(tgt_write_frames == 1, "%s frames %u != 1",
		   ctx, (unsigned)tgt_write_frames);
	TGT_EXPECT(tgt_write_len == expect_len,
		   "%s write_len %u != %u", ctx,
		   (unsigned)tgt_write_len, (unsigned)expect_len);
	TGT_EXPECT(!tgt_data_mismatch, "%s write pattern mismatch", ctx);
}

/* i2c_ls 的 target TXE 处理按 FIFO 空位预取（FIFO 深度 8）：master 只时钟
 * N 字节时，read_processed 可能被多调用几次（实测 +2），这些是控制器预取、
 * 并未真正发到总线。数据正确性由 master 侧逐字节校验；从机这里只要求
 * "至少供出 expect_len 字节，且不超过 expect_len + FIFO 深度"——既防止少供，
 * 也能抓住真正的失控多供（例如整段重复发送）。 */
#define TGT_READ_PREFETCH_MAX 8U

static bool tgt_read_count_ok(size_t expect_len)
{
	return tgt_read_bytes >= expect_len &&
	       tgt_read_bytes <= expect_len + TGT_READ_PREFETCH_MAX;
}

/* 多读事务场景：每个读事务都可能预取若干字节，上限按事务数放宽。
 * 数据正确性仍由 master 侧逐字节校验。 */
static bool tgt_read_count_ok_multi(size_t expect_len, uint32_t txns)
{
	return tgt_read_bytes >= expect_len &&
	       tgt_read_bytes <= expect_len + TGT_READ_PREFETCH_MAX * txns;
}

static void tgt_check_read(size_t expect_len, const char *ctx)
{
	TGT_EXPECT(tgt_read_txns == 1, "%s read_txns %u != 1",
		   ctx, (unsigned)tgt_read_txns);
	TGT_EXPECT(tgt_read_count_ok(expect_len),
		   "%s read_bytes %u out of [%u, %u]", ctx,
		   (unsigned)tgt_read_bytes, (unsigned)expect_len,
		   (unsigned)(expect_len + TGT_READ_PREFETCH_MAX));
}

/* repeated-START 读段是否触发地址匹配（read_requested）由驱动/硬件决定，
 * 不能作为协议点 ⇒ 只校验"实际供出的字节数"（read_requested 与
 * read_processed 都计数，与走哪条回调无关）。 */
static void tgt_check_read_bytes(size_t expect_len, const char *ctx)
{
	TGT_EXPECT(tgt_read_count_ok(expect_len),
		   "%s read_bytes %u out of [%u, %u]", ctx,
		   (unsigned)tgt_read_bytes, (unsigned)expect_len,
		   (unsigned)(expect_len + TGT_READ_PREFETCH_MAX));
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
 * repeated-START 多段；软件适配只支持 2 段读写，不支持 4 段。
 * 恢复时把本函数、下面的套件/用例块与主控侧用例一并取消注释，见
 * reports/2026-11-13-1/itest_driver_test/i2c_repeated_start_multi_msg-驱动问题单.md。
static void validate_multi_msg_4(void)
{
	TGT_EXPECT(tgt_write_frames == 2, "multi_msg_4 frames %u != 2",
		   (unsigned)tgt_write_frames);
	TGT_EXPECT(tgt_write_len == 2, "multi_msg_4 write_len %u != 2",
		   (unsigned)tgt_write_len);
	TGT_EXPECT(!tgt_data_mismatch, "multi_msg_4 write pattern mismatch");
	tgt_check_read_bytes(17, "multi_msg_4");
}
*/

static void validate_burst_rw(void)
{
	/* burst write = 一帧 [start_addr][8B]；burst read = 一帧 [start_addr] + 读 8B */
	TGT_EXPECT(tgt_write_frames == 2, "burst_rw frames %u != 2",
		   (unsigned)tgt_write_frames);
	TGT_EXPECT(tgt_write_len == 10, "burst_rw write_len %u != 10",
		   (unsigned)tgt_write_len);
	TGT_EXPECT(!tgt_data_mismatch, "burst_rw write pattern mismatch");
	tgt_check_read_bytes(8, "burst_rw");
}

static void validate_quick_command(void)
{
	TGT_EXPECT(tgt_quick_seen, "quick_command not observed");
}

static void validate_back_to_back_8x8(void)
{
	TGT_EXPECT(tgt_write_frames == 8, "back_to_back frames %u != 8",
		   (unsigned)tgt_write_frames);
	TGT_EXPECT(tgt_write_len == 64, "back_to_back write_len %u != 64",
		   (unsigned)tgt_write_len);
	TGT_EXPECT(!tgt_data_mismatch, "back_to_back write pattern mismatch");
	TGT_EXPECT(tgt_read_txns == 8, "back_to_back read_txns %u != 8",
		   (unsigned)tgt_read_txns);
	TGT_EXPECT(tgt_read_count_ok_multi(64U, 8U),
		   "back_to_back read_bytes %u out of [64, %u]",
		   (unsigned)tgt_read_bytes,
		   (unsigned)(64U + TGT_READ_PREFETCH_MAX * 8U));
}

static void validate_nack_bad_addr(void)
{
	/* 坏地址帧不会到达本从机；只校验恢复写。 */
	tgt_check_write(1, "nack_bad_addr recovery");
}

static void validate_target_nack_write(void)
{
	TGT_EXPECT(tgt_nack_done, "target NACK frame not received");
	/* NACK 帧本身不计数据帧，恢复写计 1 帧 1 字节。 */
	tgt_check_write(1, "target_nack_write recovery");
}

static void validate_i2c_wave(void)
{
	TGT_EXPECT(tgt_write_frames == I2C_WAVE_ROUNDS,
		   "i2c_wave frames %u != %d",
		   (unsigned)tgt_write_frames, I2C_WAVE_ROUNDS);
	TGT_EXPECT(tgt_write_len == (uint32_t)I2C_WAVE_ROUNDS * I2C_WAVE_LEN,
		   "i2c_wave write_bytes %u != %d",
		   (unsigned)tgt_write_len, I2C_WAVE_ROUNDS * (int)I2C_WAVE_LEN);
	TGT_EXPECT(!tgt_data_mismatch, "i2c_wave write pattern mismatch");
	TGT_EXPECT(tgt_read_txns == I2C_WAVE_ROUNDS,
		   "i2c_wave read_txns %u != %d",
		   (unsigned)tgt_read_txns, I2C_WAVE_ROUNDS);
	TGT_EXPECT(tgt_read_count_ok_multi((size_t)I2C_WAVE_ROUNDS * I2C_WAVE_LEN,
					   I2C_WAVE_ROUNDS),
		   "i2c_wave read_bytes %u out of [%d, %u]",
		   (unsigned)tgt_read_bytes,
		   I2C_WAVE_ROUNDS * (int)I2C_WAVE_LEN,
		   (unsigned)((uint32_t)I2C_WAVE_ROUNDS *
			      (I2C_WAVE_LEN + TGT_READ_PREFETCH_MAX)));
}

static void tgt_finish(void)
{
	if (current_test_id < I2C_TEST_COUNT) {
		tr_record(current_test_id,
			  tgt_failed ? TR_FAIL : TR_PASS,
			  "%s", tgt_fail_reason);
	}

	k_sleep(K_MSEC(20));
	zassert_false(tgt_failed, "%s", tgt_fail_reason);
}

static void tgt_print_summary_and_done(void)
{
	bool any_fail = false;

	for (int i = 0; i < I2C_TEST_COUNT; i++) {
		if (test_results[i] == TR_FAIL) {
			any_fail = true;
			break;
		}
	}

	/* DONE 必须是本核发出的最后一条（§6.9.3）：之后不再有逐项输出。 */
	rlog_emit_done(!any_fail, any_fail ? "PROJECT EXECUTION FAILED"
					   : "PROJECT EXECUTION SUCCESSFUL");
}

/* 每项一个命名套件 + 一个同名 ZTEST：dispatcher 按 test_id 运行对应套件。 */
#define TGT_SUITE(item) ZTEST_SUITE(item, NULL, NULL, NULL, NULL, NULL)

TGT_SUITE(write_1);
TGT_SUITE(write_8);
TGT_SUITE(write_9);
TGT_SUITE(write_100);
TGT_SUITE(write_256);
TGT_SUITE(read_1);
TGT_SUITE(read_8);
TGT_SUITE(read_16);
TGT_SUITE(read_32);
TGT_SUITE(read_256);
TGT_SUITE(write_read_1);
TGT_SUITE(write_read_16);
TGT_SUITE(write_read_32);
TGT_SUITE(write_stop_read_1);
TGT_SUITE(write_stop_read_16);
TGT_SUITE(write_stop_read_32);
/* TGT_SUITE(multi_msg_4)：暂时屏蔽（见 validate_multi_msg_4 上方说明） */
TGT_SUITE(burst_rw);
TGT_SUITE(quick_command);
TGT_SUITE(back_to_back_8x8);
TGT_SUITE(nack_bad_addr);
TGT_SUITE(target_nack_write);
TGT_SUITE(i2c_wave);

#define TGT_ZTEST(item) \
	ZTEST(item, item) \
	{ \
		validate_##item(); \
		tgt_finish(); \
	}

TGT_ZTEST(write_1)
TGT_ZTEST(write_8)
TGT_ZTEST(write_9)
TGT_ZTEST(write_100)
TGT_ZTEST(write_256)
TGT_ZTEST(read_1)
TGT_ZTEST(read_8)
TGT_ZTEST(read_16)
TGT_ZTEST(read_32)
TGT_ZTEST(read_256)
TGT_ZTEST(write_read_1)
TGT_ZTEST(write_read_16)
TGT_ZTEST(write_read_32)
TGT_ZTEST(write_stop_read_1)
TGT_ZTEST(write_stop_read_16)
TGT_ZTEST(write_stop_read_32)
/* TGT_ZTEST(multi_msg_4)：暂时屏蔽（见 validate_multi_msg_4 上方说明） */
TGT_ZTEST(burst_rw)
TGT_ZTEST(quick_command)
TGT_ZTEST(back_to_back_8x8)
TGT_ZTEST(nack_bad_addr)
TGT_ZTEST(target_nack_write)
TGT_ZTEST(i2c_wave)

static void dispatcher_entry(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	while (true) {
		struct tgt_event evt;
		int ret = k_msgq_get(&tgt_event_queue, &evt, K_FOREVER);

		if (ret != 0) {
			continue;
		}

		switch (evt.type) {
		case TGT_EVT_TEST_END:
			current_test_id = evt.test_id;
			if (evt.test_id < I2C_TEST_COUNT) {
				/* 单出口：本核名标进主核流，便于人读日志对齐。 */
				rlog_emitf("[cpu2] %s", i2c_test_names[evt.test_id]);
				z_ztest_run_test_suite(i2c_test_names[evt.test_id],
						       false, 1, 1, NULL);
			}
			break;
		case TGT_EVT_PRINT_SUMMARY:
			tgt_print_summary_and_done();
			break;
		default:
			break;
		}
	}
}

void target_test_init(void)
{
	static struct i2c_target_callbacks callbacks = {
		.write_requested = tgt_i2c_write_requested_cb,
		.write_received = tgt_i2c_write_received_cb,
		.read_requested = tgt_i2c_read_requested_cb,
		.read_processed = tgt_i2c_read_processed_cb,
		.stop = tgt_i2c_stop_cb,
	};
	static struct i2c_target_config cfg = {
		.address = I2C_TEST_SLAVE_ADDR,
		.callbacks = &callbacks,
	};

	for (int i = 0; i < (int)sizeof(tgt_tx_buf); i++) {
		tgt_tx_buf[i] = (uint8_t)(I2C_TEST_READ_BASE + i);
	}

	reset_item_state(0);
	tgt_rx_state = RX_FRAME_FIRST;

	tr_init(I2C_TEST_COUNT);

	int ret = i2c_target_register(slave_i2c_dev, &cfg);

	if (ret != 0) {
		LOG_ERR("i2c_target_register failed: %d", ret);
	}
}

void target_dispatcher_run(void)
{
	k_thread_create(&dispatcher_thread, dispatcher_stack,
			K_THREAD_STACK_SIZEOF(dispatcher_stack),
			dispatcher_entry, NULL, NULL, NULL,
			K_PRIO_COOP(5), 0, K_NO_WAIT);

	/* Never return: 返回会让 ztest 强 main() 进 LOG_PANIC（§4.1 8ms 死窗）。 */
	k_thread_join(&dispatcher_thread, K_FOREVER);
}
