# CLAUDE.md — perf_test 工程约定

> 本文件是本工程（`810_driver_test/apps/perf_test`）的会话规则；与上层
> [810_driver_test/CLAUDE.md](../CLAUDE.md) 冲突时，以本文件为准。

## 1. 文档产出（用户裁定）

- **不要用脚本生成 / 覆盖报告文档。** 在现有最新的文档上**直接改数据**，保留原文的文字、
  章节和分析；数据表格的章节 / 列结构以
  `test_info/261124/LS102x_crypto_perf_report_20261127.md` 为准，对比也以该报告的数值为基线。
- 报告真身：`test_info/261209/LS102x_crypto_perf_report_20261209.md`（由 261124 报告整份复制后逐表改数据）。
  新增数据只改对应表格与相关数值段落，不要另起脚本生成的骨架文件。
- 单份权威：同一天只保留一份报告，新报告覆盖旧文件，不留 `-N` 副本。
- **报告是官方交付物**：只描述 XIP / RAM 等测试环境与数据，不写具体测试 case 名、代码/工程路径、
  rwfs/窗口地址、崩溃/调试细节等本地实现信息。
- **输出报告只含本轮数据，不做历史数据对比**；历史记录仅作本地出报告时的对比参考，不写入报告。
- **报告只允许**：元信息（平台 / 版本 / 日期 / 状态 / 范围）、测试环境与方法（XIP/RAM、板卡、
  测试设置）、数据表、结论 / 分析 / 已知限制。**不得出现**：数据来源 / 测试条件 / 表格 `-` 图例 /
  原始记录留存 / “既有基准、本轮未测量、复测、补测、历史对比”等说明性或历史性文字。
- 交付前自检（必须无匹配；测试环境章节不在此列）：
  `grep -nE "数据来源|原始.*留存|表中 \`-\`|既有|本轮|复测|补测|历史对比" <报告>.md`

## 2. 测试 case 与数据口径（用户裁定）

5 个 case：

| case | 形态 |
|---|---|
| `case_default` | 2os 双核：**cpu1 XIP**（OTBN 矩阵 + TRNG + 本地 flash1）、**cpu2 RAM**（硬件矩阵 + DMA + flash 代理） |
| `case_hw_ram` | 1os 单核 RAM，硬件矩阵 |
| `case_hw_xip` | 1os 单核 XIP，硬件矩阵 |
| `case_otbn_ram` | 1os 单核 RAM，OTBN 矩阵 |
| `case_otbn_xip` | 1os 单核 XIP，OTBN 矩阵 |

- `case_default` 的实际数据就是 **cpu1 XIP + cpu2 RAM** 的组合口径。
- **若 `case_default` 的测试数据与之前的测试数据比较结果差不多，则其他 4 个 case 中与之
  重复覆盖的内容可以忽略 / 不重复报告。** 4 个单核 case 只用于补 `case_default` 未覆盖的
  档位，或需要隔离双核并发影响的场景。

## 3. 执行与安全

- 碰硬件（构建 / 烧录 / 串口）一律走 `runner`，不要在主线里直接占板。
- 不改 zephyr / 驱动源码；测试代码 / 配置改动限于本工程。
- 地址注意：`flash1` 在 cpu1 overlay 里声明 4 MB，但 rwfs 分区在 `0xf00000`（约 15 MB+），
  实测代理读写正常。本地 flash 套件不要使用超出已验证窗口的偏移。
- **运行日志落 `tmp_work`**：runner / 脚本的 stdout 日志、`ds_console.log`、`runner_state.json`
  统一放 `.claude/tmp_work/perf_test_run_logs/`，不要落在工程根；工程根只放源码 / 配置 / 报告。
- **代理 / 吞吐类测试必须设 `CONFIG_ZTEST_THREAD_PRIORITY=5`（可抢占）**。ztest 线程默认
  `-1` 协作式，与 system workqueue 同为 -1；长 CPU 侧计算会饿死 workqueue，使经 workqueue 的
  flash delegation 等操作延迟 11~18 s。实例：`case_default` 代理 flash1 erase 11~18 s → **17.8 ms**。
- **同一张表的所有行必须来自同一轮 / 同一配置**；不要把修复前后、不同 case 或不同窗口的读数
  混在一张表里（曾出现 B.1 erase 用修复后、read/write 用修复前的混用）。

## 4. 已知限制（2026-12-09）

- **XIP 上本地 flash1 read/write 会触发致命异常**：`flash1_local_read_sweep` 期间
  `timer_isr` 从 qspi1 取指得到 `0xFFFFFFFF`（Illegal instruction）。erase 短操作可过
  （约 17.7 ms）；read/write 长循环会崩。本地表改用 **RAM 变体**（代码在 SRAM）测。
- 本地 flash 的 `+1 MB` 窗口（约 16 MB）在 RAM 变体上写后回读不匹配（`-EIO`）；
  **已实测：改用 rwfs 起始窗口（0~100 KB，与代理同窗口）+ RAM 变体后，5 项全部 PASS**。
  本地表以此为准（本地 4 KB 读 45.51 MB/s vs 代理 21.01 MB/s）。

## 5. 报告审校清单（出报告前逐项过）

1. **元信息**：版本 / 数据采集日期 / 报告日期 / 镜像版本；`software` 列注明“既有基准数据、
   本轮未重测”。
2. **表文一致**：§2.2 结论、§6 分析里的数字必须与 §5 表格对应单元格一致（SHA-256 75.70、
   SHA-512 331.83、SM3 75.70、AES-128 CTR 16.78、CBC 13.83、SM4 ECB 44.02、ECDSA P-256
   keygen 438.02、RSA-2048 verify 1848.43 等）。
3. **无历史 / 无本地信息**：不出现 case 名、代码 / 工程路径、rwfs / 窗口地址、崩溃 / 调试细节、
   旧报告对比或“历史值”表述。
4. **B.1 必须代理 / 本地两表**：代理来自双核 `case_default`（修复后配置），本地来自 RAM 变体、
   rwfs 起始窗口；两表的 read/write/erase 各自同轮。
5. **`-` 的含义**：仅表示未提供 / 不适用；`software` 列是全表统一的既有基准值。
6. **关键口径**：TRNG 取单核矩阵 case（TRNG0 ~20.3 KB/s；TRNG1 RAM ~4.05–4.97、XIP ~2.39–3.37
   MB/s）；RSA keygen 逐轮单列、不取平均（素数搜索分布偏斜）；SM2 verify 相比 261124 约 **3×**
   （OTBN scheme 层，已复测确认，不是噪声）。
7. **复测一致性**：单核矩阵 RAM 侧几乎逐位一致、XIP 侧 <1%；RSA encrypt 有 ±5~9% 抖动属噪声，
   不作为回归依据。
