# i2c_all_cases 失败分析

> 骨架由 `common/failures_report.py` 生成；**`⚠️` 标记处需 agent 补**（实测值去 `serial_*.log` 挖，归因段自行判断）。

| 项 | 值 |
|---|---|
| 工程 | i2c |
| case | case_pure_i2c_100k、case_pure_i2c_1m、case_pure_i2c_400k、case_pure_i2c_alt_100k_400k |
| 执行标记 | case_pure_i2c_100k: CTRL=UNKNOWN, TGT=FAILED; case_pure_i2c_1m: CTRL=FAILED, TGT=FAILED; case_pure_i2c_400k: CTRL=FAILED, TGT=FAILED; case_pure_i2c_alt_100k_400k: CTRL=FAILED, TGT=FAILED |
| 内存兜底 | （未给出） |
| 报告 | [i2c_report.md](../i2c_all_cases/i2c_report.md) |
| 结果 | FAIL (26/92；失败 66) |

## 失败项明细

| 测试项 | 结果 | 来源 | 期望 | 实际 | 失败原因 | 证据 |
|---|---|---|---|---|---|---|
| back_to_back_8x8 | ❌ FAIL | token | 从机 8 个写帧 / 64B；8 次读 / 64B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| burst_rw | ❌ FAIL | token | 从机收 2 个写帧共 10B；读 8B pattern | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| i2c_wave | ❌ FAIL | token | 100 帧写 / 1600B、100 次读 / 1600B，pattern 全匹配；轮间 100ms 静默供示波器抓拍 | CTRL:delay_ms=100, rate_khz=100, rounds=100 | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| multi_msg_4 | ❌ FAIL | token | 2 个写段各 1B；2 个读段共 17B，数据 pattern 正确 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | CTRL:WEST_TOPDIR/810_driver_test/projects/i2c/cpu0_i2c_master/src/i2c_master_test.c: 118: ctrl_test_end: (ctrl_failed is true); TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_16 | ❌ FAIL | token | 读回 16 字节 pattern | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_1 | ❌ FAIL | token | 主机读回 0xAA；从机供出 1 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_256 | ❌ FAIL | token | 读回 256 字节 pattern；从机供出 256 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_32 | ❌ FAIL | missing | 读回 32 字节 pattern | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| read_8 | ❌ FAIL | missing | 读回 0xAA..0xB1；从机供出 8 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| target_nack_write | ❌ FAIL | missing | 触发帧被 NACK（主机返回非 0）；恢复写成功 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| write_100 | ❌ FAIL | missing | 1 帧 / 100 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| write_1 | ❌ FAIL | missing | 从机收 1 帧 / 1 字节，内容 0x80 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| write_256 | ❌ FAIL | missing | 1 帧 / 256 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| write_8 | ❌ FAIL | missing | 1 帧 / 8 字节 0x80..0x87 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| write_9 | ❌ FAIL | missing | 1 帧 / 9 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| write_read_16 | ❌ FAIL | missing | 写 16B + 读 16B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| write_read_1 | ❌ FAIL | missing | 写 1B + 读 1B；从机 write 1 / read 1 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| write_read_32 | ❌ FAIL | missing | 写 32B + 读 32B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| write_stop_read_16 | ❌ FAIL | missing | 写 16B + 读 16B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| write_stop_read_1 | ❌ FAIL | missing | 写 1B + 读 1B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| write_stop_read_32 | ❌ FAIL | missing | 写 32B + 读 32B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补（报告未给，需查 `serial_*.log`） | ⚠️ 待补 |
| back_to_back_8x8 | ❌ FAIL | token | 从机 8 个写帧 / 64B；8 次读 / 64B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| burst_rw | ❌ FAIL | token | 从机收 2 个写帧共 10B；读 8B pattern | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| i2c_wave | ❌ FAIL | token | 100 帧写 / 1600B、100 次读 / 1600B，pattern 全匹配；轮间 100ms 静默供示波器抓拍 | CTRL:delay_ms=100, rate_khz=1000, rounds=100 | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| multi_msg_4 | ❌ FAIL | token | 2 个写段各 1B；2 个读段共 17B，数据 pattern 正确 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | CTRL:WEST_TOPDIR/810_driver_test/projects/i2c/cpu0_i2c_master/src/i2c_master_test.c: 118: ctrl_test_end: (ctrl_failed is true); TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_16 | ❌ FAIL | token | 读回 16 字节 pattern | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_1 | ❌ FAIL | token | 主机读回 0xAA；从机供出 1 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_256 | ❌ FAIL | token | 读回 256 字节 pattern；从机供出 256 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_32 | ❌ FAIL | token | 读回 32 字节 pattern | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_8 | ❌ FAIL | token | 读回 0xAA..0xB1；从机供出 8 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_read_16 | ❌ FAIL | token | 写 16B + 读 16B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_read_1 | ❌ FAIL | token | 写 1B + 读 1B；从机 write 1 / read 1 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_read_32 | ❌ FAIL | token | 写 32B + 读 32B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_stop_read_16 | ❌ FAIL | token | 写 16B + 读 16B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_stop_read_1 | ❌ FAIL | token | 写 1B + 读 1B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_stop_read_32 | ❌ FAIL | token | 写 32B + 读 32B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| back_to_back_8x8 | ❌ FAIL | token | 从机 8 个写帧 / 64B；8 次读 / 64B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| burst_rw | ❌ FAIL | token | 从机收 2 个写帧共 10B；读 8B pattern | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| i2c_wave | ❌ FAIL | token | 100 帧写 / 1600B、100 次读 / 1600B，pattern 全匹配；轮间 100ms 静默供示波器抓拍 | CTRL:delay_ms=100, rate_khz=400, rounds=100 | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| multi_msg_4 | ❌ FAIL | token | 2 个写段各 1B；2 个读段共 17B，数据 pattern 正确 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | CTRL:WEST_TOPDIR/810_driver_test/projects/i2c/cpu0_i2c_master/src/i2c_master_test.c: 118: ctrl_test_end: (ctrl_failed is true); TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_16 | ❌ FAIL | token | 读回 16 字节 pattern | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_1 | ❌ FAIL | token | 主机读回 0xAA；从机供出 1 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_256 | ❌ FAIL | token | 读回 256 字节 pattern；从机供出 256 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_32 | ❌ FAIL | token | 读回 32 字节 pattern | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_8 | ❌ FAIL | token | 读回 0xAA..0xB1；从机供出 8 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_read_16 | ❌ FAIL | token | 写 16B + 读 16B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_read_1 | ❌ FAIL | token | 写 1B + 读 1B；从机 write 1 / read 1 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_read_32 | ❌ FAIL | token | 写 32B + 读 32B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_stop_read_16 | ❌ FAIL | token | 写 16B + 读 16B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_stop_read_1 | ❌ FAIL | token | 写 1B + 读 1B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_stop_read_32 | ❌ FAIL | token | 写 32B + 读 32B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| back_to_back_8x8 | ❌ FAIL | token | 从机 8 个写帧 / 64B；8 次读 / 64B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| burst_rw | ❌ FAIL | token | 从机收 2 个写帧共 10B；读 8B pattern | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| i2c_wave | ❌ FAIL | token | 100 帧写 / 1600B、100 次读 / 1600B，pattern 全匹配；轮间 100ms 静默供示波器抓拍 | CTRL:avg_us_100k=3165, avg_us_400k=884, delay_ms=100, n_100k=50, n_400k=50, rate_khz=100alt400, ratio_100k_over_400k=3.58, rounds=100 | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| multi_msg_4 | ❌ FAIL | token | 2 个写段各 1B；2 个读段共 17B，数据 pattern 正确 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | CTRL:WEST_TOPDIR/810_driver_test/projects/i2c/cpu0_i2c_master/src/i2c_master_test.c: 118: ctrl_test_end: (ctrl_failed is true); TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_16 | ❌ FAIL | token | 读回 16 字节 pattern | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_1 | ❌ FAIL | token | 主机读回 0xAA；从机供出 1 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_256 | ❌ FAIL | token | 读回 256 字节 pattern；从机供出 256 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_32 | ❌ FAIL | token | 读回 32 字节 pattern | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| read_8 | ❌ FAIL | token | 读回 0xAA..0xB1；从机供出 8 字节 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_read_16 | ❌ FAIL | token | 写 16B + 读 16B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_read_1 | ❌ FAIL | token | 写 1B + 读 1B；从机 write 1 / read 1 | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_read_32 | ❌ FAIL | token | 写 32B + 读 32B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_stop_read_16 | ❌ FAIL | token | 写 16B + 读 16B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_stop_read_1 | ❌ FAIL | token | 写 1B + 读 1B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |
| write_stop_read_32 | ❌ FAIL | token | 写 32B + 读 32B | ⚠️ 待补（报告未给，需查 `serial_*.log`） | TGT:WEST_TOPDIR/810_driver_test/projects/i2c/cpu1_i2c_slave/src/i2c_slave_test.c: 436: tgt_fini... | ⚠️ 待补 |

## 归因

⚠️ **待 agent 填写**：这些失败项指向什么 —— 驱动 / 用例 / 环境 / 数据未采集无法判定。**无法判定就明写「无法判定」并列出还缺什么证据**。

## 备注

⚠️ **待 agent 填写**（可选：与上次回归的差异、KNOWN_ISSUES 编号等）

## 归因与实测证据（agent 补充，2026-11-13）

### 每核逐项通过数（23 项 + 波形项 i2c_wave 含在 23 项内）

| case | CTRL (cpu2 master) | TGT (cpu1 slave) | 双核同项 PASS |
|---|---|---|---|
| case_pure_i2c_100k（首轮） | 8/23（read_32 起 14 项无 token，运行停住） | 2/23（同上 14 项无 token） | 2/23 |
| case_pure_i2c_100k（复测） | 22/23（仅 multi_msg_4 FAIL） | 8/23 | 8/23 |
| case_pure_i2c_1m | 22/23（仅 multi_msg_4 FAIL） | 8/23 | 8/23 |
| case_pure_i2c_400k | 22/23（仅 multi_msg_4 FAIL） | 8/23 | 8/23 |
| case_pure_i2c_alt_100k_400k | 22/23（仅 multi_msg_4 FAIL） | 8/23 | 8/23 |

### 统一根因：从核读路径计数多 1（TGT，15 项）

- 现象：所有**含读事务**的项，从核 `tgt_read_bytes` 比期望多 1（实际供出 N 字节记 N+1）；纯写项（write_* / nack_bad_addr / quick_command / target_nack_write）两核全 PASS。
- 实测原文（`i2c_case_pure_i2c_1m/serial_TGT.log`，400k / alt 三速率逐字一致）：
  `back_to_back read_bytes 72 != 64;`（8 次读，每次 +1）、`burst_rw read_bytes 9 != 8;`、`i2c_wave read_bytes 1700 != 1600;`、`read_1 read_bytes 2 != 1;`、`read_8 read_bytes 9 != 8;`、`read_16 read_bytes 17 != 16;`、`read_32 read_bytes 33 != 32;`、`read_256 read_bytes 257 != 256;`、`write_read_1/16/32`、`write_stop_read_1/16/32` 同形（+1）。
- 代码位置：`i2c_slave_test.c` 的 `tgt_i2c_read_requested_cb`（:136-148，供首字节并 `tgt_read_bytes++`）与 `tgt_i2c_read_processed_cb`（:150-157，后续字节同样 `tgt_read_bytes++`）；驱动 `zephyr/drivers/i2c/i2c_ls.c:590-594` 在 TXE 中断调用 `read_processed`，实测每 N 字节读调用 N 次 `read_processed`（末字节后仍有一次）⇒ 计数 = 1 + N = N+1。
- 归因：**用例缺陷（从核读计数口径与驱动回调次数不符）**；单读项主机侧数据全部 PASS，说明总线数据面本身正确。

### multi_msg_4（CTRL + TGT 双核失败，独立根因）

- CTRL 原文：`Assertion failed at .../cpu0_i2c_master/src/i2c_master_test.c:118: ctrl_test_end: (ctrl_failed is true)`，读段数据整体前移 1 字节：`multi_msg_4 rd[0] 0xab != 0xaa; rd[1] 0xaa != 0xab; ... rd[7] 0xb0 != 0xb1;`
- TGT 原文：`multi_msg_4 frames 1 != 2; multi_msg_4 write pattern mismatch; multi_msg_4 read_bytes 18 != 17;`（100k 首轮 19 != 17）。
- 现象与 repeated-START 读段中 `read_requested` 提供的主机首字节被 `read_processed` 覆盖一致（首字节丢失 + 计数 +1）；1m/400k/alt 三速率一致，非偶发。
- 归因：**用例缺陷（多段 / repeated-START 场景的期望与驱动回调约定不符）**。

### case_pure_i2c_100k 首轮运行停住（复测未复现）

- 首轮 CTRL 末行 `START - read_32`、TGT 末行 `Running TESTSUITE read_32`，静默 10s 后被判 done ⇒ read_32 及之后 14 项无 token（报告标 `missing`，非断言失败）。
- 复测（`--case case_pure_i2c_100k --skip-build`）跑完全部 23 项，未复现停住；TGT 读项仍全 FAIL（同统一根因）。⇒ 停住为一次性时序异常，不影响判定（100k 仍因 TGT 读项 FAIL）。
- 复测证据：`810_driver_test/tmp/i2c_retry100k_1/i2c_case_pure_i2c_100k/`（非交付面）。

### 结论

4 个 case 均 FAIL：15 项由从核读路径 +1 计数导致，1 项（multi_msg_4）为多段读失败，CTRL 侧仅 multi_msg_4 失败；8 项纯写用例两核 PASS。失败为确定性、可复现，非环境或 flaky。
