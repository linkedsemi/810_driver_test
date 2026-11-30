# PROJECT 到 ITEST 测试固件整合（2026-11-18）

> **已归档（2026-11-18 轮）**：过程记录，非权威；布局/占用权威见
> [HARDWARE.md](../../../HARDWARE.md)，覆盖权威见 [COVERAGE.md](../../../COVERAGE.md)。
>
> 本轮把 `driver_test` 与 `crypto_test` 合并成**一个主固件**（cpu1 + cpu2 一次烧录），
> 按 prot 口径裁剪。合并完成后，`crypto_test` 已于同日（2026-11-18）删除，见 §3。
> 本文记录合并范围、平台改造、关键修复、验证证据与回退方式。
> 使用命令与框架见《ITEST使用与框架-2026-11-18.md》；对 prot 的交付见
> 《PROT移植与交付-2026-11-18.md》。

## 1. 背景与目标

合并前是两套固件：`driver_test`（驱动）与 `crypto_test`（加密）。两套各自烧录、
各自跑回归，prot 侧希望一个主固件覆盖功能面。本轮目标：

1. 把 `crypto_test` 中**功能类**的加密包并入 `driver_test`，形成唯一主固件；
2. 按 prot 的裁剪口径（ROM/RAM、外设归属）决定迁入/不迁入；
3. 保持测试包可整目录复制、平台差异只落平台层；
4. 上板验证 `itest run all` 与关键组顺序。

## 2. 目标布局

合并后 `apps/itest/driver_test` 是唯一主固件：

| 核 | 组成 | 规模 |
|---|---|---|
| cpu1 | driver 原有组 + `mbedtls`（OTBN ALT）+ `otbn_selftest` + `otbn_deleg` server | **26 套件 / 250 用例** |
| cpu2 | driver 原有组 + `crypto_api`（Zephyr crypto HW）+ `otbn_deleg` client | **73 套件 / 265 用例** |

`packs.cmake` 的对应变化（摘要）：

```cmake
# _cpu1 栏新增
mbedtls         # 2026-11-18 从 crypto_test 并入（OTBN ALT）
otbn_selftest   # 2026-11-18 从 crypto_test 并入（mbedtls selftest）
# _cpu2 栏新增
crypto_api      # 2026-11-18 从 crypto_test 并入（zephyr crypto HW）
# _dual 栏新增
otbn_deleg      # cpu1 server <-> cpu2 client
```

（`driver_test/packs.cmake` 中这些行均带 `2026-11-18` 注释，便于回溯。注释里
“从 crypto_test 并入”是**来源记录**；`crypto_test` 本身已于 2026-11-18 删除，
见 §3。）

## 3. 未迁入主固件的部分（`crypto_test` 已删除）

合并时按 prot 口径未迁的项**没有并入主固件**；随后用户决定**整个删除
`apps/itest/crypto_test`（2026-11-18 已执行）**。因此这些覆盖不再有可构建副本，
**用户已知并接受**：

| 项 | 丢失的覆盖 | 说明 |
|---|---|---|
| `test_otbn` | **注册 51 条** | 按 prot 口径未迁；部分能力由主固件的 `mbedtls`(OTBN ALT) 与 `otbn_selftest` 覆盖，但原始套件不再存在 |
| `perf` | **13 条** | 性能判据是耗时阈值，与主固件“功能全绿”目标不同源 |
| `perf_peer` | **6 条** | 同上（cpu2 侧吞吐对端） |
| cpu2 `mbedtls` 全量 | **41 条** | 主固件 cpu2 只保留 `crypto_api` + `otbn_deleg` client |

> 删除前源码已归档：`810_driver_test/apps/itest/docs/archive/crypto_test-2026-11-18.tar.gz`
> （147 个条目，不含 `build/`）。需要恢复某条覆盖时从归档取，不在 `apps/itest/`
> 内重建 app。

**另：`test_iopmp`（寄存器级 IOPMP 用例）于 2026-11-18 删除。** 原因是 cpu2 启动后
IOPMP 寄存器已锁定、不能再修改，寄存器级操作没有意义；**功能探针 `iopmp_probe`
保留**（只读验证 cpu2 是否被拒，手动组，不进 `run all`）。该删除不影响已验证基线
（`iopmp` 本来就不在最终镜像里）。

## 4. 平台改造

合并后镜像变大，平台层做了以下调整（均在 `driver_test` 平台层，不在测试包内）：

| 项 | 改动 | 目的 |
|---|---|---|
| `a_sec` 分区 | 扩到 **960 KB**（`0x10000..0x100000`） | 容纳 cpu1 XIP 镜像；止于 cpu2 镜像起点 `0x08100000` |
| `test_scratch` | 从 `0x80000` 迁到 **`0x200000`** | 避免被增长的 cpu1 镜像覆盖（沿用原 `crypto_test` 平台的地址；该 app 已于 2026-11-18 删除） |
| cpu2 `sram_ro` / `sram` | **412 / 348 KiB**，止于 `0x100BE000` | rodata 溢出 16 KiB；`0x100BE000` 是 SHMEM/MBOX 起点，不动两核契约 |
| IOPMP `nist_trng` 窗口 | 下探到 **`0x40002800`** | 覆盖 SHA256(`0x40002800`)、TRNG(`0x40004000`)、SHA512(`0x40005000`)；硬件只有 8 槽，加 qspi1 后需减一条 |
| cpu1 DMAC | `mbedtls` / `otbn_selftest` 包 overlay 把 `&dmac2` 置 `disabled` | dmac2 归 cpu2（硬件 SHA 长报文）；两核同时使能同一 DMAC 中断会冲突 |
| `crypto_api` 配置 | 打开 `SM4/SHA256/SHA512_LINKEDSEMI_NO_CLOCK_RESET` | 避免跨核时钟归属/复位争夺（见 `加密模块时钟跨核归属` 系列记录） |
| 两核 `prj.conf` | cpu1：`MBEDTLS_LINKEDSEMI_OTBN` + OTBN ALT + `..._OTBN_DELEGATION_SERVER`；cpu2：`..._OTBN_DELEGATION_CLIENT` + `..._VIA_DELEGATION` + SHA HARDWARE_ALT 关闭 | 明确 mbedtls / OTBN / delegation 的路由键，避免两核重复注册 |

## 5. 关键修复

| 修复 | 内容 |
|---|---|
| mbedtls `core` 收紧 | 合并后 `mbedtls` 包的 `suite.yaml` 用 `cores: [primary]`，避免多核模板在 cpu2 重复展开（cpu2 的加密走 `crypto_api` + delegation client） |
| qspi 校准状态 | `qspi_flash` 改为单套件（34 条），校准状态在 **suite setup 首次快照**并按同 boot 缓存（`calib_status_captured`）；`calib_*` 改频率后由 `after` 钩子恢复，保证同 boot 可重复跑 |
| DMA 通道隔离 | `dma` 组 setup **无条件** `dma_stop(ch0)` / `dma_stop(ch1)`（dmac1 与 dmac2 都回收）；回调只认 `id==0 || id==1`。根因是 spif cyclic DMA 只 start 不 stop，把通道永久留在 `DW_DMA_ACTIVE`（`KNOWN_ISSUES #201`） |

## 6. 验证（2026-11-18 上板）

最终镜像（`reports/2026-11-18-1/itest_driver_test/final/bin_md5_preflash.txt`）：

| 核 | md5 | 大小 |
|---|---|---|
| cpu2 | `d952fea4beba87e81959ca500f28a0bd` | 409856 B |
| cpu1 | `99846d6054ea0eab7f6f41c6276abbb0` | 638976 B |

干净 boot `itest run all`：

```
[itest] summary: pass=19 fail=1 incomplete=0 not run=3
```

- 唯一 FAIL = `crypto_api/sm4_ext/sm4_gcm_tagfail_output_cleared`（**仅 O-59**，
  SM4-GCM 认证失败不清输出缓冲区的已知驱动缺陷，不是合并回归）。
- 3 个 NOT RUN = `app_iwdg_reset` / `sec_iwdg_reset`（破坏性）、`iopmp_probe`（手动）。

补充验证：

- **同 boot 二次 qspi**：`qspi_flash` **34/34** PASS（校准快照 + 缓存生效）。
- **组顺序**：`spi_spif → dma → qspi_flash` 全 PASS（DMA 通道回收生效）。
- 证据目录：`reports/2026-11-18-1/itest_driver_test/final/`
  （`cpu1_console.log`、`cpu2_console.log`、`summary.txt`、`bin_md5_preflash.txt`）。

### 6.1 预算实测

| 核 | RAM | ROM |
|---|---|---|
| cpu1 | **480 / 512 KiB** | **556 / 960 KB** |
| cpu2 | **296 / 348 KiB** | **400 / 412 KB** |

（口径：`_image_ram_size` / `CONFIG_SRAM_SIZE`；ROM 取镜像占用 / 分区容量。
以链接结果为准，包内 `budget` 只是预估。）

## 7. 回退

- **`crypto_test` 已不存在**（2026-11-18 删除）；若回退需要它，先从
  `apps/itest/docs/archive/crypto_test-2026-11-18.tar.gz` 解出，**不要**在 `apps/itest/` 内重建
  app（会与“唯一 app = driver_test”的口径冲突）。
- 合并改动集中在 `driver_test`：回退按三类还原即可——
  1. `packs.cmake` 去掉 cpu1 `mbedtls` / `otbn_selftest`、cpu2 `crypto_api`、
     `_dual` 的 `otbn_deleg`；
  2. 平台层 `cpuN/app.overlay` / `prj.conf` 还原分区、IOPMP、DMAC、路由键；
  3. 包目录本身的 qspi/dma 修复可单独保留（它们修的是已知缺陷，不依赖合并）。
- 回退后重新 `-p always` 两核构建并跑 `itest run all`。

## 8. 迭代建议

`perf` / `perf_peer` / `test_otbn` / cpu2 mbedtls 全量已随 `crypto_test` 删除（仅归档）。
若后续要重新纳入，先从归档取回源码，再按当前余量评估：

- cpu1：ROM 余 **404 KB**（960 − 556），RAM 余 **32 KiB**（512 − 480）；
- cpu2：ROM 余 **12 KB**（412 − 400），RAM 余 **52 KiB**（348 − 296）。

cpu2 ROM 已接近上限（12 KB），`perf`/cpu2 mbedtls 全量若并入必须先按 prot 的裁剪顺序
（大缓冲组 → 双核 target 缓冲 → 其它）腾空间；cpu1 的 RAM 32 KiB 也需谨慎（栈/堆）。
建议**每次只并一个包**，两核重编确认预算后再继续。
