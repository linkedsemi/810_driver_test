/*
 * Copyright (c) 2026 LinkedSemi
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef I2C_TEST_PROTOCOL_H
#define I2C_TEST_PROTOCOL_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 纯 I2C 双核测试（i2c）。
 *
 * 拓扑（与 i3c_dualcore_test / i3c_i2c_switch_test 相同的物理接线）：
 *   cpu2 (master): i2c5，I2C5_scl_PJ10 / I2C5_sda_PJ11
 *   cpu1 (slave):  i2c6，I2C6_scl_PJ08 / I2C6_sda_PJ09，从机地址 0x58
 *
 * 控制器按测试项逐项下发命令，从机在 ISR 里逐字节解析并记账，
 * 收到 CMD_TEST_END 后由 dispatcher 线程运行同名 ztest 套件做判定
 * （套件名 == 测试项名，双核同名项双 PASS 才判该项 PASS）。
 *
 * 帧分类规则（从机侧）：一次写传输的首字节决定帧类型 ——
 *   'S' = 测试开始（后随 test_id）
 *   'E' = 测试结束（后随 test_id + ctrl_result）
 *   'P' = 打印汇总并结束（无载荷）
 *   其余 = 数据帧（首字节 = I2C_TEST_PATTERN_BASE）
 * 数据 pattern 首字节故意取 0x80，保证不会与控制 opcode（0x53/0x45/0x50）
 * 混淆；从机只在帧首字节区分类型，后续字节可任意。
 *
 * 结果判定与上报由 ztest 原生框架 + common/ztest_glue 完成
 * （两核固件各自 ZTEST 套件）。
 */
#define I2C_TEST_SLAVE_ADDR 0x58U	/* 从机地址（用户指定，区别于切换测试的 0x50） */

#define CMD_TEST_START      'S'	/* 0x53：后随 <test_id> */
#define CMD_TEST_END        'E'	/* 0x45：后随 <test_id> <ctrl_result> */
#define CMD_PRINT_SUMMARY   'P'	/* 0x50：从机打印汇总并发出 DONE */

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

/* i2c_wave 参数（master 侧驱动，slave 被动） */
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
	I2C_TEST_COUNT
};

/*
 * 测试项名（套件名 == 测试项名 == 字符串值）。
 *
 * target 侧 tr_record 的槽位下标 = 枚举 id（dispatcher 按 'E' 事件运行
 * 同名套件并记账）⇒ 本数组顺序即 target 的记账序，dump_results.py 的
 * TGT_TEST_NAMES 从本数组解析（单一事实源）。controller 侧按 ztest
 * 链接序记账，dump_results.py 的 CTRL_TEST_NAMES 另行硬编码（链接序）。
 */
static const char *const i2c_test_names[I2C_TEST_COUNT] = {
	[I2C_TEST_WRITE_1] = "write_1",
	[I2C_TEST_WRITE_8] = "write_8",
	[I2C_TEST_WRITE_9] = "write_9",
	[I2C_TEST_WRITE_100] = "write_100",
	[I2C_TEST_WRITE_256] = "write_256",
	[I2C_TEST_READ_1] = "read_1",
	[I2C_TEST_READ_8] = "read_8",
	[I2C_TEST_READ_16] = "read_16",
	[I2C_TEST_READ_32] = "read_32",
	[I2C_TEST_READ_256] = "read_256",
	[I2C_TEST_WRITE_READ_1] = "write_read_1",
	[I2C_TEST_WRITE_READ_16] = "write_read_16",
	[I2C_TEST_WRITE_READ_32] = "write_read_32",
	[I2C_TEST_WRITE_STOP_READ_1] = "write_stop_read_1",
	[I2C_TEST_WRITE_STOP_READ_16] = "write_stop_read_16",
	[I2C_TEST_WRITE_STOP_READ_32] = "write_stop_read_32",
	[I2C_TEST_MULTI_MSG_4] = "multi_msg_4",
	[I2C_TEST_BURST_RW] = "burst_rw",
	[I2C_TEST_QUICK_COMMAND] = "quick_command",
	[I2C_TEST_BACK_TO_BACK_8X8] = "back_to_back_8x8",
	[I2C_TEST_NACK_BAD_ADDR] = "nack_bad_addr",
	[I2C_TEST_TARGET_NACK_WRITE] = "target_nack_write",
	[I2C_TEST_WAVE] = "i2c_wave",
};

/* 单出口（SPEC_REFERENCE §6.9.3/§6.9.4）：master 转发从核行时加的核信封前缀。
 * 采集侧（acquire.split_relay_lines）按同一前缀把它们分拣回 serial_TGT.log。 */
#define I2C_TEST_PREFIX "I2C_TEST"

#ifdef __cplusplus
}
#endif

#endif /* I2C_TEST_PROTOCOL_H */
