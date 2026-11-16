/*
 * Copyright (c) 2026 LinkedSemi
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef I2C_PURE_TEST_PROTOCOL_H
#define I2C_PURE_TEST_PROTOCOL_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 纯 I2C 双核测试（selection_id = i2c）。
 *
 * 拓扑：
 *   cpu1 (controller): i2c5，I2C5_scl_PJ10 / I2C5_sda_PJ11
 *   cpu2 (target):     i2c6，I2C6_scl_PJ08 / I2C6_sda_PJ09，从机地址 0x58
 *
 * 控制器按测试项逐项下发命令，从机在 ISR 里逐字节解析并记账，
 * 收到 CMD_TEST_END 后由 dispatcher 线程运行同名 ztest 套件做判定
 * （套件名 == 测试项名）。
 *
 * 帧分类规则（从机侧）：一次写传输的首字节决定帧类型 ——
 *   'S' = 测试开始（后随 test_id）
 *   'E' = 测试结束（后随 test_id + ctrl_result）
 *   其余 = 数据帧（首字节 = I2C_TEST_PATTERN_BASE）
 * 数据 pattern 首字节故意取 0x80，保证不会与控制 opcode（0x53/0x45）
 * 混淆；从机只在帧首字节区分类型，后续字节可任意。
 */

#define I2C_TEST_SLAVE_ADDR 0x58U	/* 从机地址 */

#define CMD_TEST_START      'S'	/* 0x53：后随 <test_id> */
#define CMD_TEST_END        'E'	/* 0x45：后随 <test_id> <ctrl_result> */

/* 写数据 pattern 首字节（从机据此判定"这是数据帧而不是命令帧"） */
#define I2C_TEST_PATTERN_BASE 0x80U

/* 读返回 pattern 基址：从机预填 tgt_tx_buf[i] = 0xAA + i */
#define I2C_TEST_READ_BASE    0xAAU

/* target_nack_write 的触发首字节：从机收到它时把该帧 NACK 掉 */
#define I2C_TEST_NACK_MARK    0x58U

/* 未注册地址（nack_bad_addr 用；不是本从机地址） */
#define I2C_TEST_BAD_ADDR     0x33U

/* 控制结果码（CMD_TEST_END 载荷） */
#define I2C_TEST_RESULT_PASS  0
#define I2C_TEST_RESULT_FAIL  1

/* i2c_wave 参数（controller 侧驱动，target 被动） */
#define I2C_WAVE_ROUNDS         20
#define I2C_WAVE_ROUND_DELAY_MS 100
#define I2C_WAVE_LEN            16U

/*
 * Test IDs shared by controller and target.
 *
 * The order must match i2c_test_names[] below.
 */
enum i2c_test_id {
	I2C_TEST_WRITE_1 = 0,
	I2C_TEST_WRITE_8,
	I2C_TEST_WRITE_9,
	I2C_TEST_WRITE_100,
	I2C_TEST_WRITE_256,
	I2C_TEST_READ_1,
	I2C_TEST_READ_8,
	I2C_TEST_READ_16,
	I2C_TEST_READ_32,
	I2C_TEST_READ_256,
	I2C_TEST_WRITE_READ_1,
	I2C_TEST_WRITE_READ_16,
	I2C_TEST_WRITE_READ_32,
	I2C_TEST_WRITE_STOP_READ_1,
	I2C_TEST_WRITE_STOP_READ_16,
	I2C_TEST_WRITE_STOP_READ_32,
	I2C_TEST_MULTI_MSG_4,
	I2C_TEST_BURST_RW,
	I2C_TEST_QUICK_COMMAND,
	I2C_TEST_BACK_TO_BACK_8X8,
	I2C_TEST_NACK_BAD_ADDR,
	I2C_TEST_TARGET_NACK_WRITE,
	I2C_TEST_WAVE,
	I2C_TEST_SPEED_MATRIX,
	I2C_TEST_COUNT
};

/*
 * 测试项名（套件名 == 测试项名 == 字符串值）。
 *
 * target 侧 dispatcher 按 'E' 事件运行同名套件；本数组顺序即 target 的
 * 记账序，必须与 enum 顺序一致。
 */
static const char *const i2c_test_names[I2C_TEST_COUNT] = {
	[I2C_TEST_WRITE_1] = "i2c_write_1",
	[I2C_TEST_WRITE_8] = "i2c_write_8",
	[I2C_TEST_WRITE_9] = "i2c_write_9",
	[I2C_TEST_WRITE_100] = "i2c_write_100",
	[I2C_TEST_WRITE_256] = "i2c_write_256",
	[I2C_TEST_READ_1] = "i2c_read_1",
	[I2C_TEST_READ_8] = "i2c_read_8",
	[I2C_TEST_READ_16] = "i2c_read_16",
	[I2C_TEST_READ_32] = "i2c_read_32",
	[I2C_TEST_READ_256] = "i2c_read_256",
	[I2C_TEST_WRITE_READ_1] = "i2c_write_read_1",
	[I2C_TEST_WRITE_READ_16] = "i2c_write_read_16",
	[I2C_TEST_WRITE_READ_32] = "i2c_write_read_32",
	[I2C_TEST_WRITE_STOP_READ_1] = "i2c_write_stop_read_1",
	[I2C_TEST_WRITE_STOP_READ_16] = "i2c_write_stop_read_16",
	[I2C_TEST_WRITE_STOP_READ_32] = "i2c_write_stop_read_32",
	[I2C_TEST_MULTI_MSG_4] = "i2c_multi_msg_4",
	[I2C_TEST_BURST_RW] = "i2c_burst_rw",
	[I2C_TEST_QUICK_COMMAND] = "i2c_quick_command",
	[I2C_TEST_BACK_TO_BACK_8X8] = "i2c_back_to_back_8x8",
	[I2C_TEST_NACK_BAD_ADDR] = "i2c_nack_bad_addr",
	[I2C_TEST_TARGET_NACK_WRITE] = "i2c_target_nack_write",
	[I2C_TEST_WAVE] = "i2c_wave",
	[I2C_TEST_SPEED_MATRIX] = "i2c_speed_matrix",
};

#ifdef __cplusplus
}
#endif

#endif /* I2C_PURE_TEST_PROTOCOL_H */
