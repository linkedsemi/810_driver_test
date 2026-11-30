# 2026-11-18 — 合并固件与 prot 移植/交付（历史轮次）

> 本轮把 `driver_test` 与 `crypto_test` 合并成**一个主固件**（cpu1 + cpu2 一次烧录），
> 按 prot 口径裁剪；合并后 `crypto_test` 已删除（源码归档在
> [../../archive/](../../archive/)）。**权威事实**见顶层
> [PORTING.md](../../../PORTING.md) / [HARDWARE.md](../../../HARDWARE.md) / [COVERAGE.md](../../../COVERAGE.md)；
> 本目录只留当轮过程记录。

## 本目录文档（整份保留，文件名不改）

| 文档 | 内容 |
|---|---|
| [PROJECT到ITEST整合-2026-11-18.md](PROJECT到ITEST整合-2026-11-18.md) | 合并范围、平台改造、关键修复、验证、回退 |
| [PROT移植与交付-2026-11-18.md](PROT移植与交付-2026-11-18.md) | prot 反馈 Q1~Q7 采纳、Q3/Q4 阻塞（O-60）、交付打包、已知差异 |
| [PROT合并固件参考-2026-11-18.md](PROT合并固件参考-2026-11-18.md) | prot 侧 cpu1/cpu2 合并固件清单、裁剪映射、t10、长期同步约定、附录命令 |
| [ITEST使用与框架-2026-11-18.md](ITEST使用与框架-2026-11-18.md) | 当轮的使用与框架速览（框架现状以顶层 FRAMEWORK.md 为准） |
| [资源与测试清单-2026-11-18.md](资源与测试清单-2026-11-18.md) | 每核测了什么、DMA/IRQ/时钟/分区归属、迁移改动、冲突排查清单 |
| [HANDOFF-CHANGES-2026-11-16.md](HANDOFF-CHANGES-2026-11-16.md) | 相对 11-13 交付包（framework + driver_test + crypto_test）的变更与「不要整文件覆盖」分类 |
| [810-MIGRATION.md](810-MIGRATION.md) | 810 侧迁入 itest 框架的迁移史（2026-11-12/13）与端口填充值 |
| `handoff-2026-11-16-manifest.json` / `handoff-2026-11-16-sha256.txt` | 2026-11-16 交付包的清单与 sha256（原件计划删除，此处留存） |

## 当轮结论（摘要）

- **规模**：cpu1 26 套件/250 用例，cpu2 73 套件/265 用例。
- **干净 boot `itest run all`**：`pass=19 fail=1 incomplete=0 not run=3`；唯一 FAIL =
  `crypto_api/sm4_ext/sm4_gcm_tagfail_output_cleared`（O-59 已知驱动缺陷，非合并回归）；
  3 个 NOT RUN = 破坏性/手动组。
- **预算实测**：cpu1 RAM 480/512 KiB、ROM 556/960 KB；cpu2 RAM 296/348 KiB、ROM 400/412 KB。
- **交付包**：`apps/itest_handoff-2026-11-18-merged.zip` + `.sha256`（约 1.7 MB）。

## 合并前基线（2026-11-16，两套固件）

- **框架**：对核用例清单改为运行期协商；两核构建产物互不依赖；`framework/tests/host/group/run.sh`
  **0 failure**。
- `driver_test`：cpu1 **16 套件/165 用例**、cpu2 **70 套件/195 用例**；
  `itest run all` **pass=16 fail=0 incomplete=0 not run=3**（IOPMP 策略在 cpu2 启动后锁定，
  `iopmp` 组已移除；`iopmp_probe` 仍为手动组）；`i3c` 33/33（连跑 3 次 `big_256` 稳定）、
  `spi_spif` 36/36、`i2c` 47/47；手动组 `iopmp_probe` PASS 1/1、`app_iwdg_reset` PASS 1/1。
- `crypto_test`（历史，已删）：cpu1 20 套件/141 用例、cpu2 8 套件/67 用例；`otbn`/`otbn_selftest`/
  `mbedtls`/`otbn_deleg`/`perf` 均 PASS。
- 逐项记录见 `reports/2026-11-16-1/itest_driver_test/README.md`（不在交付包里）。
