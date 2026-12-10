# i2c 测试报告

- 工程: i2c
- case: case_pure_i2c_alt_100k_400k
- 日期: 2026-12-04 13:47:50
- 板级: lsqsh_evb@2os
- 环境: 见 810_driver_test/README.md 外设接线记录（涉及外部路径的测试项在 COVERAGE.md 标注，SPEC_REFERENCE.md §6.6）
- 执行标记: CTRL=SUCCESSFUL, TGT=SUCCESSFUL
- 内存兜底: 不可用（内存兜底未执行） — 内存兜底未执行（gdb/dump 失败、超时或符号解析失败）。
- 结果: PASS (23/23)

## case_pure_i2c_alt_100k_400k (PASS)

> mem-unavailable: 内存兜底未生效，token 缺失项按 FAIL 判定

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| back_to_back_8x8 | ✅ PASS | token | 从机 8 个写帧 / 64B；8 次读 / 64B | - |  |
| burst_rw | ✅ PASS | token | 从机收 2 个写帧共 10B；读 8B pattern | - |  |
| i2c_wave | ✅ PASS | token | 20 帧写 / 320B、20 次读 / 320B，pattern 全匹配；轮间 100ms 静默供示波器抓拍 | CTRL:avg_us_100k=3150, avg_us_400k=881, delay_ms=100, n_100k=10, n_400k=10, rate_khz=100alt400, ratio_100k_over_400k=3.57, rounds=20 |  |
| multi_msg_4 | ✅ PASS | token | 2 个写段各 1B；2 个读段共 17B，数据 pattern 正确 | - |  |
| nack_bad_addr | ✅ PASS | token | 坏地址写返回非 0；恢复写成功且从机收 1B | - |  |
| quick_command | ✅ PASS | token | 从机 write_requested 被调用且本帧 0 字节 | - |  |
| read_16 | ✅ PASS | token | 读回 16 字节 pattern | - |  |
| read_1 | ✅ PASS | token | 主机读回 0xAA；从机供出 1 字节 | - |  |
| read_256 | ✅ PASS | token | 读回 256 字节 pattern；从机供出 256 字节 | - |  |
| read_32 | ✅ PASS | token | 读回 32 字节 pattern | - |  |
| read_8 | ✅ PASS | token | 读回 0xAA..0xB1；从机供出 8 字节 | - |  |
| target_nack_write | ✅ PASS | token | 触发帧被 NACK（主机返回非 0）；恢复写成功 | - |  |
| write_100 | ✅ PASS | token | 1 帧 / 100 字节 | - |  |
| write_1 | ✅ PASS | token | 从机收 1 帧 / 1 字节，内容 0x80 | - |  |
| write_256 | ✅ PASS | token | 1 帧 / 256 字节 | - |  |
| write_8 | ✅ PASS | token | 1 帧 / 8 字节 0x80..0x87 | - |  |
| write_9 | ✅ PASS | token | 1 帧 / 9 字节 | - |  |
| write_read_16 | ✅ PASS | token | 写 16B + 读 16B | - |  |
| write_read_1 | ✅ PASS | token | 写 1B + 读 1B；从机 write 1 / read 1 | - |  |
| write_read_32 | ✅ PASS | token | 写 32B + 读 32B | - |  |
| write_stop_read_16 | ✅ PASS | token | 写 16B + 读 16B | - |  |
| write_stop_read_1 | ✅ PASS | token | 写 1B + 读 1B | - |  |
| write_stop_read_32 | ✅ PASS | token | 写 32B + 读 32B | - |  |

## 汇总

OVERALL: PASS
