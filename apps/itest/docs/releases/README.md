# releases — 历史记录索引

> 本目录按日期存放**每轮的过程记录**：合并范围、当次验证、prot Q&A、覆盖/裁剪明细、
> 交付清单与 sha。这些是**历史记录，不是权威事实**——当前权威事实在顶层
> [README.md](../../README.md) 的文档地图里（HARDWARE/PORTING/FRAMEWORK/ITERATION/COVERAGE）。
>
> 新增一轮时：建 `<YYYY-MM-DD>/` 子目录，把当轮文档整份移入（**保留原文、文件名不改**，
> 必要时仅改链接与加「已归档」头部），并在此表**追加一行**（按日期升序，新行在表尾）。

| 日期 | 版本 | 内容 | 关键结论 |
|---|---|---|---|
| 2026-11-18 | 合并固件 | driver_test + crypto_test 合并为唯一主固件；prot 移植/交付与反馈 Q1~Q7；资源与测试清单；810 迁移史；2026-11-16 交付变更 | cpu1 26 套件/250 用例、cpu2 73/265；干净 boot `pass=19 fail=1 incomplete=0 not run=3`（唯一 FAIL = O-59）；cpu2 此后删除 `crypto_test`，源码归档 |
| 2026-11-27 | 1.1.0 | 并入 `otbn_scheme`(36)/`ecdsa_alt`(8)/`otbn_slot`(cpu1 17+cpu2 17)/`otbn_race`(1,manual)/`rtc_ls`(9)/`mbox`(18)/`sm4_hw`(9)/`mbedtls_hw`(`hash_hw`,7)；大量 RAM/ROM 压缩；修复 B1/cpu2 时钟/链接/RTC 归属/otbn 结构/结果面传输等 | **构建定稿（A 最终拆包 + cpu1 第二轮压缩）**：cpu1 31/335（RAM **208/512**）、cpu2 71/265（ROM 364/412、RAM 288/348）；对 prot 余量 40/12/96 KiB；cpu2 cipher 29 暂缓；**上板 final_acceptance_5 两遍一致 `pass=20 fail=1 incomplete=1 not run=4`**（与 acceptance_4 逐项相同；fail=trng0 B2，incomplete=otbn_deleg 34/47 角色 SKIP，not run=4）；交付包 `itest_handoff-v1.1.0-2026-11-27.zip`+`.sha256`（sha256 见 `.sha256`，B2 RISK） |
| 2026-11-30 | 1.1.1 | prot 反馈 P1/P2/P3 平台耦合修复（`flash` 分区标签/基址覆盖点、`sec_iwdg` disable 只查功能位、`pwm` 焊盘 pinctrl 移平台层）；交付元数据 M1~M4（`status: blocked→ready`、`itest_manifest`、统一 LF + `.gitattributes`、包内清单）；装配元数据 C2 部分（`suite.yaml` 的 `interface_rev`/`exclusive_engine`）；s12 并回 `otbn_slot`（`otbn_race` 包删除）、O-59 标注已知缺陷；`iopmp_probe` 保留说明 | **cpu1 30/335、cpu2 71/265**；相对 1.1.0 删除 1 个包（`otbn_race`，s12 并入 `otbn_slot`），用例数守恒（契约 diff = breaking: package-）；上板仅记录 `itest run trng`（trng0 8/9 FAIL=B2、trng1 15/15 PASS），**未随版重跑全量 `run all`**；交付包 `itest_handoff-v1.1.1-2026-11-30.zip`+`.sha256`、契约快照 `contract.json` |
| 2026-12-01 | 1.1.2 | 装配口径与测试侧恢复（角色专属用例不再注册、`i2cf` 恢复补强）；交付元数据/契约延续 1.1.1 | cpu1 **30/324**、cpu2 **71/263**；板级 `run all` **pass=21 fail=1 incomplete=0 not run=3**（唯一 FAIL = trng0 B2）；交付包 `itest_handoff-v1.1.2-2026-12-01.zip`+`.sha256` |

## 子目录

- [2026-11-18/](2026-11-18/) — 合并固件、prot 移植与交付、资源清单、810 迁移史、11-16 变更。
- [2026-11-27/](2026-11-27/) — v1.1.0 覆盖与裁剪矩阵（本轮候选并入/压缩/不并入明细）。
- [2026-11-30/](2026-11-30/) — v1.1.1 交付说明（平台耦合修复、元数据、契约快照 `contract.json`）。
- [2026-12-01/](2026-12-01/) — v1.1.2 交付包（zip + sha256）。

> 已删除 app 的源码归档不在此目录，见 [../archive/](../archive/)。
