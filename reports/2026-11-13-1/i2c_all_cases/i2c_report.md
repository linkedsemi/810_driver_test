# i2c 测试报告

- 工程: i2c
- case: case_pure_i2c_100k、case_pure_i2c_1m、case_pure_i2c_400k、case_pure_i2c_alt_100k_400k
- 日期: 2026-11-13 14:38:45
- 板级: lsqsh_evb@2os
- 环境: 见 810_driver_test/README.md 外设接线记录（涉及外部路径的测试项在 COVERAGE.md 标注，SPEC_REFERENCE.md §6.6）
- 执行标记: case_pure_i2c_100k: CTRL=UNKNOWN, TGT=FAILED; case_pure_i2c_1m: CTRL=FAILED, TGT=FAILED; case_pure_i2c_400k: CTRL=FAILED, TGT=FAILED; case_pure_i2c_alt_100k_400k: CTRL=FAILED, TGT=FAILED
- case_pure_i2c_100k: 内存兜底: 不可用（内存兜底未执行） — 内存兜底未执行（gdb/dump 失败、超时或符号解析失败）。; case_pure_i2c_1m: 内存兜底: 不可用（内存兜底未执行） — 内存兜底未执行（gdb/dump 失败、超时或符号解析失败）。; case_pure_i2c_400k: 内存兜底: 不可用（内存兜底未执行） — 内存兜底未执行（gdb/dump 失败、超时或符号解析失败）。; case_pure_i2c_alt_100k_400k: 内存兜底: 不可用（内存兜底未执行） — 内存兜底未执行（gdb/dump 失败、超时或符号解析失败）。
- 结果: FAIL (26/92；失败 66)

## case_pure_i2c_100k (FAIL)

> mem-unavailable: 内存兜底未生效，token 缺失项按 FAIL 判定

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| back_to_back_8x8 | ❌ FAIL | token | 从机 8 个写帧 / 64B；8 次读 / 64B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| burst_rw | ❌ FAIL | token | 从机收 2 个写帧共 10B；读 8B pattern | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| i2c_wave | ❌ FAIL | token | 100 帧写 / 1600B、100 次读 / 1600B，pattern 全匹配；轮间 100ms 静默供示波器抓拍 | CTRL:delay_ms=100, rate_khz=100, rounds=100 | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| multi_msg_4 | ❌ FAIL | token | 2 个写段各 1B；2 个读段共 17B，数据 pattern 正确 | - | CTRL:WEST_TOPDIR/810_driver_test/projects/i2c/cpu0_i2c_master/src/i2c_master_test.c: 118: ctrl_test_end: (ctrl_failed is true); TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| nack_bad_addr | ✅ PASS | token | 坏地址写返回非 0；恢复写成功且从机收 1B | - |  |
| quick_command | ✅ PASS | token | 从机 write_requested 被调用且本帧 0 字节 | - |  |
| read_16 | ❌ FAIL | token | 读回 16 字节 pattern | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_1 | ❌ FAIL | token | 主机读回 0xAA；从机供出 1 字节 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_256 | ❌ FAIL | token | 读回 256 字节 pattern；从机供出 256 字节 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_32 | ❌ FAIL | missing | 读回 32 字节 pattern | - |  |
| read_8 | ❌ FAIL | missing | 读回 0xAA..0xB1；从机供出 8 字节 | - |  |
| target_nack_write | ❌ FAIL | missing | 触发帧被 NACK（主机返回非 0）；恢复写成功 | - |  |
| write_100 | ❌ FAIL | missing | 1 帧 / 100 字节 | - |  |
| write_1 | ❌ FAIL | missing | 从机收 1 帧 / 1 字节，内容 0x80 | - |  |
| write_256 | ❌ FAIL | missing | 1 帧 / 256 字节 | - |  |
| write_8 | ❌ FAIL | missing | 1 帧 / 8 字节 0x80..0x87 | - |  |
| write_9 | ❌ FAIL | missing | 1 帧 / 9 字节 | - |  |
| write_read_16 | ❌ FAIL | missing | 写 16B + 读 16B | - |  |
| write_read_1 | ❌ FAIL | missing | 写 1B + 读 1B；从机 write 1 / read 1 | - |  |
| write_read_32 | ❌ FAIL | missing | 写 32B + 读 32B | - |  |
| write_stop_read_16 | ❌ FAIL | missing | 写 16B + 读 16B | - |  |
| write_stop_read_1 | ❌ FAIL | missing | 写 1B + 读 1B | - |  |
| write_stop_read_32 | ❌ FAIL | missing | 写 32B + 读 32B | - |  |

## case_pure_i2c_1m (FAIL)

> mem-unavailable: 内存兜底未生效，token 缺失项按 FAIL 判定

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| back_to_back_8x8 | ❌ FAIL | token | 从机 8 个写帧 / 64B；8 次读 / 64B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| burst_rw | ❌ FAIL | token | 从机收 2 个写帧共 10B；读 8B pattern | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| i2c_wave | ❌ FAIL | token | 100 帧写 / 1600B、100 次读 / 1600B，pattern 全匹配；轮间 100ms 静默供示波器抓拍 | CTRL:delay_ms=100, rate_khz=1000, rounds=100 | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| multi_msg_4 | ❌ FAIL | token | 2 个写段各 1B；2 个读段共 17B，数据 pattern 正确 | - | CTRL:WEST_TOPDIR/810_driver_test/projects/i2c/cpu0_i2c_master/src/i2c_master_test.c: 118: ctrl_test_end: (ctrl_failed is true); TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| nack_bad_addr | ✅ PASS | token | 坏地址写返回非 0；恢复写成功且从机收 1B | - |  |
| quick_command | ✅ PASS | token | 从机 write_requested 被调用且本帧 0 字节 | - |  |
| read_16 | ❌ FAIL | token | 读回 16 字节 pattern | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_1 | ❌ FAIL | token | 主机读回 0xAA；从机供出 1 字节 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_256 | ❌ FAIL | token | 读回 256 字节 pattern；从机供出 256 字节 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_32 | ❌ FAIL | token | 读回 32 字节 pattern | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_8 | ❌ FAIL | token | 读回 0xAA..0xB1；从机供出 8 字节 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| target_nack_write | ✅ PASS | token | 触发帧被 NACK（主机返回非 0）；恢复写成功 | - |  |
| write_100 | ✅ PASS | token | 1 帧 / 100 字节 | - |  |
| write_1 | ✅ PASS | token | 从机收 1 帧 / 1 字节，内容 0x80 | - |  |
| write_256 | ✅ PASS | token | 1 帧 / 256 字节 | - |  |
| write_8 | ✅ PASS | token | 1 帧 / 8 字节 0x80..0x87 | - |  |
| write_9 | ✅ PASS | token | 1 帧 / 9 字节 | - |  |
| write_read_16 | ❌ FAIL | token | 写 16B + 读 16B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_read_1 | ❌ FAIL | token | 写 1B + 读 1B；从机 write 1 / read 1 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_read_32 | ❌ FAIL | token | 写 32B + 读 32B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_stop_read_16 | ❌ FAIL | token | 写 16B + 读 16B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_stop_read_1 | ❌ FAIL | token | 写 1B + 读 1B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_stop_read_32 | ❌ FAIL | token | 写 32B + 读 32B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |

## case_pure_i2c_400k (FAIL)

> mem-unavailable: 内存兜底未生效，token 缺失项按 FAIL 判定

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| back_to_back_8x8 | ❌ FAIL | token | 从机 8 个写帧 / 64B；8 次读 / 64B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| burst_rw | ❌ FAIL | token | 从机收 2 个写帧共 10B；读 8B pattern | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| i2c_wave | ❌ FAIL | token | 100 帧写 / 1600B、100 次读 / 1600B，pattern 全匹配；轮间 100ms 静默供示波器抓拍 | CTRL:delay_ms=100, rate_khz=400, rounds=100 | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| multi_msg_4 | ❌ FAIL | token | 2 个写段各 1B；2 个读段共 17B，数据 pattern 正确 | - | CTRL:WEST_TOPDIR/810_driver_test/projects/i2c/cpu0_i2c_master/src/i2c_master_test.c: 118: ctrl_test_end: (ctrl_failed is true); TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| nack_bad_addr | ✅ PASS | token | 坏地址写返回非 0；恢复写成功且从机收 1B | - |  |
| quick_command | ✅ PASS | token | 从机 write_requested 被调用且本帧 0 字节 | - |  |
| read_16 | ❌ FAIL | token | 读回 16 字节 pattern | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_1 | ❌ FAIL | token | 主机读回 0xAA；从机供出 1 字节 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_256 | ❌ FAIL | token | 读回 256 字节 pattern；从机供出 256 字节 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_32 | ❌ FAIL | token | 读回 32 字节 pattern | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_8 | ❌ FAIL | token | 读回 0xAA..0xB1；从机供出 8 字节 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| target_nack_write | ✅ PASS | token | 触发帧被 NACK（主机返回非 0）；恢复写成功 | - |  |
| write_100 | ✅ PASS | token | 1 帧 / 100 字节 | - |  |
| write_1 | ✅ PASS | token | 从机收 1 帧 / 1 字节，内容 0x80 | - |  |
| write_256 | ✅ PASS | token | 1 帧 / 256 字节 | - |  |
| write_8 | ✅ PASS | token | 1 帧 / 8 字节 0x80..0x87 | - |  |
| write_9 | ✅ PASS | token | 1 帧 / 9 字节 | - |  |
| write_read_16 | ❌ FAIL | token | 写 16B + 读 16B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_read_1 | ❌ FAIL | token | 写 1B + 读 1B；从机 write 1 / read 1 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_read_32 | ❌ FAIL | token | 写 32B + 读 32B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_stop_read_16 | ❌ FAIL | token | 写 16B + 读 16B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_stop_read_1 | ❌ FAIL | token | 写 1B + 读 1B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_stop_read_32 | ❌ FAIL | token | 写 32B + 读 32B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |

## case_pure_i2c_alt_100k_400k (FAIL)

> mem-unavailable: 内存兜底未生效，token 缺失项按 FAIL 判定

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| back_to_back_8x8 | ❌ FAIL | token | 从机 8 个写帧 / 64B；8 次读 / 64B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| burst_rw | ❌ FAIL | token | 从机收 2 个写帧共 10B；读 8B pattern | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| i2c_wave | ❌ FAIL | token | 100 帧写 / 1600B、100 次读 / 1600B，pattern 全匹配；轮间 100ms 静默供示波器抓拍 | CTRL:avg_us_100k=3165, avg_us_400k=884, delay_ms=100, n_100k=50, n_400k=50, rate_khz=100alt400, ratio_100k_over_400k=3.58, rounds=100 | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| multi_msg_4 | ❌ FAIL | token | 2 个写段各 1B；2 个读段共 17B，数据 pattern 正确 | - | CTRL:WEST_TOPDIR/810_driver_test/projects/i2c/cpu0_i2c_master/src/i2c_master_test.c: 118: ctrl_test_end: (ctrl_failed is true); TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| nack_bad_addr | ✅ PASS | token | 坏地址写返回非 0；恢复写成功且从机收 1B | - |  |
| quick_command | ✅ PASS | token | 从机 write_requested 被调用且本帧 0 字节 | - |  |
| read_16 | ❌ FAIL | token | 读回 16 字节 pattern | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_1 | ❌ FAIL | token | 主机读回 0xAA；从机供出 1 字节 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_256 | ❌ FAIL | token | 读回 256 字节 pattern；从机供出 256 字节 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_32 | ❌ FAIL | token | 读回 32 字节 pattern | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| read_8 | ❌ FAIL | token | 读回 0xAA..0xB1；从机供出 8 字节 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| target_nack_write | ✅ PASS | token | 触发帧被 NACK（主机返回非 0）；恢复写成功 | - |  |
| write_100 | ✅ PASS | token | 1 帧 / 100 字节 | - |  |
| write_1 | ✅ PASS | token | 从机收 1 帧 / 1 字节，内容 0x80 | - |  |
| write_256 | ✅ PASS | token | 1 帧 / 256 字节 | - |  |
| write_8 | ✅ PASS | token | 1 帧 / 8 字节 0x80..0x87 | - |  |
| write_9 | ✅ PASS | token | 1 帧 / 9 字节 | - |  |
| write_read_16 | ❌ FAIL | token | 写 16B + 读 16B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_read_1 | ❌ FAIL | token | 写 1B + 读 1B；从机 write 1 / read 1 | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_read_32 | ❌ FAIL | token | 写 32B + 读 32B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_stop_read_16 | ❌ FAIL | token | 写 16B + 读 16B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_stop_read_1 | ❌ FAIL | token | 写 1B + 读 1B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |
| write_stop_read_32 | ❌ FAIL | token | 写 32B + 读 32B | - | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... |

## 汇总

OVERALL: FAIL
