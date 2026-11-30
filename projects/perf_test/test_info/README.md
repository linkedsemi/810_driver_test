# perf_test 吞吐记录

按日期分目录，每次实测一份报表 + 对应原始日志。

```
test_info/
  260915/                                # 0915 原始基线（不改动）
    qsh_crypto_throughput_260915.md      # 原 0915 报表（software 列来源）
    software_ram software_xip ...        # 0915 原始运行日志
  261124/                                # 2026-11-24 实测
    qsh_crypto_throughput_261124.md      # 权威报表：6 列，software 保留 0915 值
    LS102x_crypto_perf_report_20261127.md   # 对外正式报告（md 源）
    LS102x_crypto_perf_report_20261127.pdf  # 对外正式报告（交付件）
    hardware_ram.log hardware_xip.log otbn_ram.log
    case_default_cpu1.log case_default_cpu2.log
```

约定：

- 新测量按日期新建目录与 `qsh_crypto_throughput_<YYMMDD>.md`。
- `260915/` 只保留原始基线，不再往里写新报告。
- 每个日期目录只保留报表所需的数据和对应原始日志；测试背景/失败过程/重复归档不放这里。
