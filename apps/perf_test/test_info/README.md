# perf_test 吞吐记录

按日期分目录，每次实测一份报表 + 对应原始日志。

```
test_info/
  261124/                                # 2026-11-24 实测
    qsh_crypto_throughput_261124.md      # 权威报表：6 列，software 保留 0915 值
    LS102x_crypto_perf_report_20261127.md   # 对外正式报告（md 源）
    LS102x_crypto_perf_report_20261127.pdf  # 对外正式报告（交付件）
    hardware_ram.log hardware_xip.log otbn_ram.log
    case_default_cpu1.log case_default_cpu2.log
  261209/                                # 2026-12-08/09 实测（当前报告）
    LS102x_crypto_perf_report_20261209.md   # 对外正式报告
    case_default_cpu1.log case_default_cpu2.log
    hardware_ram.log hardware_ram_local.log
    hardware_xip.log otbn_ram.log otbn_xip.log
```

约定：

- 新测量按日期新建目录；对外报告沿用官方模板 `LS102x_crypto_perf_report_<YYYYMMDD>.md`，
  在本目录现有报告上**直接改数据**，不用脚本生成。
- 每个日期目录只保留报表所需的数据和对应原始日志；测试背景 / 失败过程 / 重复归档不放这里。
- `software` 列沿用 2026-09-15 历史值（原 `260915/` 目录已删，数值保留在 `261124/` 报表与
  `261209/` 报告中）。
