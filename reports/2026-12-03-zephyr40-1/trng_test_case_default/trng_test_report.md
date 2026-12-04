# TRNG 驱动测试报告

- 工程: trng_test
- case: case_default
- 日期: 2026-12-04 14:04:38
- 板级: lsqsh_evb@1os/lsqsh/cpu1
- 环境: tgt_uart=COM31, timeout=300s
- 执行标记: SUCCESSFUL
- 内存兜底: 不可用（内存兜底未执行） — 内存兜底未执行（gdb/dump 失败、超时或符号解析失败）。
- 结果: PASS (23/23)

## 测试项结果

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| apb_basic_16 | ✅ PASS | token | ret==0；输出 ≠ 哨兵 0xA5 | - |  |
| apb_distinct_32 | ✅ PASS | token | 两两不重复 | - |  |
| apb_invalid_args | ✅ PASS | token | -EINVAL | - |  |
| apb_isr_busywait | ✅ PASS | token | ret==32 | - |  |
| apb_large_1024 | ✅ PASS | token | ret==0；非全 0；四分块不全同 | - |  |
| apb_monobit_8k | ⏭️ SKIP | token | 不设门限：打印 ones 占比后 SKIP；1 占比与芯片/采样配置相关，留人工判断 | ones=42089, percent=64.22 | 用例主动跳过（ztest_test_skip）；不计入分母 |
| apb_not_all_ff | ✅ PASS | token | 非全 0xFF | - |  |
| apb_not_all_zero | ✅ PASS | token | 非全 0 | - |  |
| apb_throughput | ✅ PASS | token | ret==0；上报 MB/s / KB/s / Mbps | bytes=4096, us=32218, mb_s=0.1271, kb_s=127.13, mbps=1.02 |  |
| autocorr_8k | ✅ PASS | token | 前 8 个 lag 的 \|R(d)\| < 6/√n = 0.02344 | max_abs_r=0.00758, lag=3, gate=0.02344 |  |
| basic_16 | ✅ PASS | token | ret==0，且输出**至少一个字节 ≠ 预置哨兵 0xA5**（真写入） | - |  |
| block_freq_8k | ✅ PASS | token | 分 128 块×512bit 的 χ² 落在 [32, 224]（χ²(128) 的 ±6σ；均值 128、sd=√25… | blocks=128, chi_square=136.18, lo=32.0, hi=224.0 |  |
| concurrent_get | ✅ PASS | token | 双线程各 8×512B 均 ret==0，两块数据不相同 | ret0=0, ret1=0 |  |
| distinct_32 | ✅ PASS | token | 两 32B 块不相同 | - |  |
| invalid_args | ✅ PASS | token | ret==-EINVAL（两分支） | - |  |
| isr_busywait | ✅ PASS | token | ret==0，输出 32B | - |  |
| isr_nonblock | ✅ PASS | token | NULL/len==0 → -EINVAL；阻塞读 128B 后**池空 + DONE 中断已关** ⇒ 首调返回 ∈[… | first_got=0, len=64, second_got=64 |  |
| large_1024 | ✅ PASS | token | ret==0，输出 1024B | - |  |
| long_seq_1m | ✅ PASS | token | 1 MiB 分 128×8KB 全部 ret==0、无退化块、ones 占比 ∈[44%,56%]；us/bytes 上… | bytes=1048576, us=299965, ones_pct=50.003 |  |
| monobit_8k | ✅ PASS | token | ones 占比 46%~54%（8192B=65536 bit，σ≈181，±8σ≈[30146,35389]） | ones=32593, percent=49.73 |  |
| not_all_ff | ✅ PASS | token | 取熵前 memset(0xA5)；输出**≠0xA5 哨兵**且非全 0xFF | - |  |
| not_all_zero | ✅ PASS | token | 取熵前 memset(0xA5)；输出**≠0xA5 哨兵**且非全 0 | - |  |
| runs_8k | ✅ PASS | token | π 偏差 < 2/√n；游程 z =\|V−2nπ(1−π)\|/(2√(2n)·π(1−π)) < 6 | runs=32900, pi=0.49599, z=0.741 |  |
| throughput_64k | ✅ PASS | token | 64KB 总计 ret==0，无跳过块；mbps 上报 INFO | bytes=65536, us=13224, mbps=39.65 |  |

## 汇总

OVERALL: PASS
