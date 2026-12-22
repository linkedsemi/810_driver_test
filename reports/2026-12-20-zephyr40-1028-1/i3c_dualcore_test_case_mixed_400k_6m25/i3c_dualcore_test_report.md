# i3c_dualcore_test 测试报告

- 工程: i3c_dualcore_test
- case: case_mixed_400k_6m25
- 日期: 2026-12-22 15:48:51
- 板级: ls1028_evb@ram
- 环境: 见 810_driver_test/README.md 外设接线记录（涉及外部路径的测试项在 COVERAGE.md 标注，SPEC_REFERENCE.md §6.6）
- 执行标记: CTRL=SUCCESSFUL, TGT=None
- 内存兜底: 不可用（内存兜底未执行） — 内存兜底未执行（gdb/dump 失败、超时或符号解析失败）。
- 结果: PASS (36/36)

## case_mixed_400k_6m25 (PASS)

> mem-unavailable: 内存兜底未生效，token 缺失项按 FAIL 判定

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| api_neg_paths | ✅ PASS | token | 全部 -EINVAL，事后正常读 OK | - |  |
| back_to_back_8x8 | ✅ PASS | token | 8 次全部成功、数据正确 | - |  |
| big_256 | ✅ PASS | token | 256B 写入+读回 == pattern | - |  |
| ccc_basic | ✅ PASS | token | CCC 完成、响应状态 == 期望值 | - |  |
| ccc_rapid_8 | ✅ PASS | token | getpid x8 全部成功、PID 非零 | - |  |
| daa_discovery | ✅ PASS | token | 发现成功，target 分配到动态地址 | - |  |
| hot_join | ✅ PASS | token | HJ 被识别并处理，无 URUN | - |  |
| ibi | ✅ PASS | token | IBI 事件触发且数据 == pattern | - |  |
| ibi_neg_paths | ✅ PASS | token | 三个返回值精确匹配 | - |  |
| ibi_stop_no_cb | ✅ PASS | token | IBI 正常收到；target 探针 read == 0（IBI 终态 STOP 未经 stop_cb 上报） | CTRL:probe=0 |  |
| multi_msg_short_read | ✅ PASS | token | 前三段 num_xfer 正确、rd1 pattern 对；恢复读 8B pattern 对 | - |  |
| nack_bad_addr | ✅ PASS | token | 不挂死；读不得伪造数据（actual==0 或报错）；事后正常读 OK | - |  |
| normal_stop_cb | ✅ PASS | token | target 探针 read == 1（普通写自己的 STOP 触发 stop_cb） | CTRL:probe=1 |  |
| read_32_direct | ✅ PASS | token | 读回 32B == 预期 pattern | - |  |
| read_master_abort | ✅ PASS | token | 读 32 取 8 后，下一笔读从 pattern 起点对齐 | - |  |
| read_underrun_16_32 | ✅ PASS | token | 读 32 实际收 16，不挂死，恢复读 OK | - |  |
| read_underrun_8_16 | ✅ PASS | token | 读 16 实际收 8，不挂死，恢复读 OK | - |  |
| read_underrun_stress | ✅ PASS | token | 8 轮 actual==8 且 pattern 对；恢复读 ret==0/actual==16 | - |  |
| setaasa | ✅ PASS | token | RSTDAA 后 GETPID@0x32 必须 NACK（旧地址已清）；SETAASA 后 GETPID@0x5A 成功… | - |  |
| setdasa | ✅ PASS | token | RSTDAA 后 GETPID@0x32 必须 NACK；SETDASA@0x5A 分配 0x45：GETPID@0x4… | - |  |
| short_read_then_nack | ✅ PASS | token | 每轮短读 actual==8、恢复读 ret==0/actual==8/pattern 对 | - |  |
| write_100 | ✅ PASS | token | 100B 全部写入无 NACK | - |  |
| write_8 | ✅ PASS | token | 8B 写入无 NACK（SERRWARN 无） | - |  |
| write_dummy_read_16 | ✅ PASS | token | 写段任意 dummy 数（0-128）均能预填；INFO dummy_max_ok=128 | CTRL:dummy_max_ok=128 |  |
| write_dummy_read_len | ✅ PASS | token | 全部组合读满且 pattern 正确；INFO max_len_ok=64 | CTRL:max_len_ok=64 |  |
| write_indexed_read_16 | ✅ PASS | token | 3 索引（0x00/0x10/0x20）读回 tgt_tx_buf[idx..idx+15] 全部匹配 pattern | - |  |
| write_read_15 | ✅ PASS | token | 读回 15B == 写入值；target 侧校验写段占位字节 0xA5 | - |  |
| write_read_16 | ✅ PASS | token | 读回 16B == 写入值；target 侧校验写段占位字节 0xA5 | - |  |
| write_read_17 | ✅ PASS | token | 读回 17B == 写入值 | - |  |
| write_read_1 | ✅ PASS | token | 读回 1B == 写入值；target 侧另校验写段占位字节 0xA5 原样到达 | - |  |
| write_read_32 | ✅ PASS | token | 读回 32B == 写入值 | - |  |
| write_stop_read_15 | ✅ PASS | token | 停后读回 15B == 写入值；target 侧校验写段占位字节 0xA5 | - |  |
| write_stop_read_16 | ✅ PASS | token | 停后读回 16B == 写入值；target 侧校验写段占位字节 0xA5 | - |  |
| write_stop_read_17 | ✅ PASS | token | 停后读回 17B == 写入值 | - |  |
| write_stop_read_1 | ✅ PASS | token | 停后读回 1B == 写入值；target 侧校验写段占位字节 0xA5 | - |  |
| write_stop_read_32 | ✅ PASS | token | 停后读回 32B == 写入值 | - |  |

## 汇总

OVERALL: PASS
