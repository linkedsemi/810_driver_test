# itest —— 双核驱动/加密测试套件（810 → prot）

这套工程把 810 的全部驱动/加密测试组织成**可整目录复制的测试包**，由一份清单
（`packs.cmake`）装配成两核镜像，运行期用 shell 命令 `itest list/run/summary` 调度。
目标是把同一套测试搬到 prot（或其它板）时，**测试包不改，只改平台层**。

## 目录

```
apps/itest/
├── framework/          # 框架本体：core/common/port/cmake/tools；docs/ 放新增测试/移植/迁移/变更文档
├── driver_test/        # 唯一 app（cpu1 主核 + cpu2 业务核）
├── docs/               # 本轮记录文档（2026-11-18）
└── TEST-GUIDE.md       # 工程用法、构建/烧录/运行、当前测试组
```

> `crypto_test` app 已于 **2026-11-18 删除**（用户决定）。历史段落中出现的
> `crypto_test` 仅作留痕，不再有可构建副本；归档见
> `810_driver_test/apps/itest/docs/archive/crypto_test-2026-11-18.tar.gz`。

一个 app 的形态（其余都由它派生）：

```
<app>/
├── packs.cmake           # 唯一装配清单：_cpu1 / _cpu2 / _dual 三栏
├── platform.yaml         # 平台常量 + dtsguard 守卫（保护哪些 DT 节点/属性）
├── cpu1/{app.overlay,prj.conf,CMakeLists.txt,src/{itest,glue,test_<id>}}
└── cpu2/{...}
```

## 快速开始（810）

```bash
# 服务端/构建机：两核各自独立构建（顺序不限；对核清单在运行期协商）
west build -p auto -b lsqsh_evb@2os/lsqsh/cpu2            -d <build>/cpu2 apps/itest/driver_test/cpu2
west build -p auto -b lsqsh_evb@2os_cpu1_xip/lsqsh/cpu1   -d <build>/cpu1 apps/itest/driver_test/cpu1

# 两核同一次会话烧录（--erase 0 是整片擦除）
python scripts/flash_program.py \
  --bin <build>/cpu1/zephyr/zephyr_flash_bram_xip_*.bin@0x08000000 \
  --bin <build>/cpu2/zephyr/zephyr_flash_*.bin@0x08100000 \
  --erase 0 --verify --reset-and-run
```

串口：cpu1 控制台 COM16，cpu2 原生日志 COM18。然后：

```
itest list             # 列组；manual/destructive 组带 [..] 标注
itest run <selection_id>
itest run all          # 逐组串行；manual/destructive 成员不启动，只打提示
itest summary          # 本轮/最近一轮的分组与逐 case 结论
```

## 当前验收状态（2026-11-18，合并固件）

- **合并形态**：`apps/itest/driver_test` 是唯一主固件（cpu1 + cpu2 一次烧录）：
  - cpu1 **26 套件 / 250 用例**：driver 原有组 + `mbedtls`（OTBN ALT）+ `otbn_selftest`
    + `otbn_deleg` server；
  - cpu2 **73 套件 / 265 用例**：driver 原有组 + `crypto_api`（zephyr crypto HW）
    + `otbn_deleg` client。
  两核构建期 `--verify` 逐名一致；a_sec 扩到 960 KB，cpu2 `sram_ro/sram` 412/348 KiB。
- **上板 `itest run all`（干净 boot）**：**19 PASS / 1 FAIL / 3 NOT RUN**。
  唯一 FAIL = `crypto_api/sm4_ext/sm4_gcm_tagfail_output_cleared`（O-59 已知驱动缺陷：
  认证失败不清输出；**不是合并回归**）。NOT RUN = `app_iwdg_reset` / `sec_iwdg_reset`
  （破坏性）、`iopmp_probe`（手动）。
  证据归档：`reports/2026-11-18-1/itest_driver_test/final/`。
- **资源隔离**：`dma` 组 setup 回收 dmac1/dmac2 ch0/ch1（spif cyclic DMA 泄漏，
  `KNOWN_ISSUES #201`）；`qspi_flash` 校准状态取首次快照，同一 boot 可重复跑。
  已实测 `spi_spif → dma → qspi_flash` 与同 boot 二次 qspi 均 PASS。
- **`crypto_test` 已于 2026-11-18 删除**：合并时未迁的 `test_otbn`（注册 51 条）、
  `perf` 13 条 + `perf_peer` 6 条、cpu2 mbedtls 41 条不再有可构建副本，**用户已知并接受**。
  删除前源码归档在 `810_driver_test/apps/itest/docs/archive/crypto_test-2026-11-18.tar.gz`
  （147 个条目，不含 `build/`）。当前唯一 app = `driver_test`。

### 历史（2026-11-16，合并前两套固件）

- **框架**：对核用例清单改为运行期协商；两核**构建产物互不依赖**（cpu1 可在没有
  cpu2 的 `registration.json` 时独立构建，对核行按静态候选 + 启动后清单裁剪）。
  `framework/tests/host/group/run.sh` **0 failure**。
- `driver_test`：cpu1 **16 套件/165 用例**、cpu2 **70 套件/195 用例**；
  `itest run all` **pass=16 fail=0 incomplete=0 not run=3**（IOPMP 策略在 cpu2 启动后锁定，
  `iopmp` 组已移除；`iopmp_probe` 仍为手动组）；`i3c` 33/33（连跑 3 次，
  `big_256` 稳定）、`spi_spif` 36/36、`i2c` 47/47；手动组 `iopmp_probe` PASS 1/1、
  `app_iwdg_reset` PASS 1/1。解耦镜像与正常镜像的 `list`/`run all`/`summary` 一致。
- `crypto_test`（**历史；该 app 已于 2026-11-18 删除，仅留痕**）：cpu1 **20 套件/141 用例**（去掉 uart 骨架包、perf 合并为单 ztest；SM4
  用例按归属裁掉）、cpu2 **8 套件/67 用例**（perf_peer 合并为单 ztest）。
  `perf` 输出统一为 `[cpu1] PERF otbn | ...` / `[cpu2] PERF hw | ...`，只含 OTBN 与
  硬件加速（RSA 模幂 1024/2048/4096）。
  `otbn`（含 `mix_ecdsa_sha256_stream`）、`otbn_selftest`、`mbedtls`、`otbn_deleg`、
  `perf` 均 PASS。`crypto_api` 仍暂不启用（与 mbedtls SHA `HARDWARE_ALT`
  重复注册 IRQ80）。**（历史：这是 2026-11-16 合并前的状态；2026-11-18 合并后
  `crypto_api` 已在主固件启用，冲突由 cpu2 关闭 mbedtls SHA `HARDWARE_ALT`
  路由键解决。）**
- 逐项记录见 `reports/2026-11-16-1/itest_driver_test/README.md`（不在交付包里）。

## 交付给 prot 时

1. 解压交付包，把 `framework/` 与目标 app 目录放进 prot 仓库（推荐 `apps/itest/`）。
2. 按 [PORTING-GUIDE.md](framework/docs/PORTING-GUIDE.md) 重写 `packs.cmake` 的选择面、
   `cpuN/app.overlay`、`cpuN/prj.conf`、`cpuN/src/itest/port/`、`cpuN/src/glue/`。
3. 测试包（`cpuN/src/test_<id>/`）**不改**；需要板级差异时只改平台层。
4. 按 [PORTING-GUIDE.md](framework/docs/PORTING-GUIDE.md) §8 的验收清单逐项过。

**外设归属是第一约束**：prot 的 cpu1/cpu2 模块归属以
`记录文档/prot_cpu1_cpu2模块归属与IOPMP配置-2026-10-28.md` 为准（一个外设只在一个核
使能；DMAC/SPI/IOPMP 尤其）。新增测试前请先读 [ADDING-TESTS.md](framework/docs/ADDING-TESTS.md) §7。

## 记录文档（2026-11-18 整理）

本轮整理的五份记录文档在 [`docs/`](docs/)：

| 文档 | 一行摘要 | 何时读 |
|---|---|---|
| [ITEST使用与框架-2026-11-18.md](docs/ITEST使用与框架-2026-11-18.md) | itest 是什么、包模型、常用命令、结果口径、增删测试 | 第一次接触 / 日常查命令口径 |
| [PROJECT到ITEST整合-2026-11-18.md](docs/PROJECT到ITEST整合-2026-11-18.md) | driver+crypto 合并成主固件、随后删除 crypto_test 的范围/预算/回退 | 查本轮合并范围 / 预算 / 回退 |
| [PROT移植与交付-2026-11-18.md](docs/PROT移植与交付-2026-11-18.md) | prot 反馈 Q1~Q7 采纳情况、Q3/Q4 阻塞、交付打包、已知差异 | 对 prot 交付 / 同步前 |
| [PROT合并固件参考-2026-11-18.md](docs/PROT合并固件参考-2026-11-18.md) | prot 侧 cpu1/cpu2 合并固件清单、裁剪映射、t10、长期同步约定、附录命令 | 需要复现 prot 布局 / 做长期同步 |
| [资源与测试清单-2026-11-18.md](docs/资源与测试清单-2026-11-18.md) | 每核测了什么、DMA/IRQ/时钟/分区归属、迁移改动、冲突排查清单 | 加测试/搬包/复现资源冲突前 |

**既有文档入口**

- [TEST-GUIDE.md](TEST-GUIDE.md)：构建/烧录/运行、当前测试组（实操）。
- [framework/docs/PORTING-GUIDE.md](framework/docs/PORTING-GUIDE.md)：移植步骤与验收清单。
- [framework/docs/ADDING-TESTS.md](framework/docs/ADDING-TESTS.md)：新增/停用/删除测试规则。
- [framework/docs/810-MIGRATION.md](framework/docs/810-MIGRATION.md)：迁入包清单与历史计数。
- [framework/docs/HANDOFF-CHANGES-2026-11-16.md](framework/docs/HANDOFF-CHANGES-2026-11-16.md)：上一版交付包变更。

**迭代资料**

- 构建期 manifest 工具：`framework/tools/itest_pkg/emit_manifest.py`（用 `registration.json` 导出 `itest-manifest/1`）。
- 资源快照：`docs/resource-snapshot-2026-11-18/`（dts/config/map/注册表 + summary/inventory）；
  重生成用 `scripts/itest/snapshot_resources.py --app-root apps/itest/driver_test --out <dir>`。
- prot 反馈原文：`../feedback_to_itest_2026-11-18.md`（在 `apps/` 下；**用户计划删除**，
  移植需要的摘要已整理进 `docs/PROT合并固件参考-2026-11-18.md`）。
- 本轮验证证据：`reports/2026-11-18-1/itest_driver_test/final/`（仓库根下）。
- 已知坑：`KNOWN_ISSUES.md` #199（包 overlay 被平台冲回）/ #200（构建窗口并发改源）/ #201（spif cyclic DMA 占通道）。
- 未决项：`OPEN_ITEMS.md` O-59（SM4-GCM 失败不清输出）/ O-60（Q3/Q4 受 case 级 runner 阻塞）。
- **当前交付包（2026-11-18）**：`apps/itest_handoff-2026-11-18-merged.zip` + `.sha256`
  （约 1.7 MB，framework + driver_test + docs，不含 build；文件数见包内
  `HANDOFF-MANIFEST.json`，sha 以同名 `.sha256` 为准）。
- 历史交付包：`apps/itest_handoff-2026-11-16-final.zip`（**用户计划删除**；
  包清单与 sha256 已留存为 `docs/handoff-2026-11-16-manifest.json` / `docs/handoff-2026-11-16-sha256.txt`）。
- 重新生成：`python scripts/itest/make_handoff.py --tag <tag> --out apps`（`docs/` 会随包）。
- 已删除 app 的源码快照：`docs/archive/`（`crypto_test-2026-11-18.tar.gz`）。
