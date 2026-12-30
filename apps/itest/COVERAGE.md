# itest 项目覆盖总表（Integrated / Trimmed / Optimized）

> **用途**：一张表看清 `810_driver_test/projects/**` 里的测试，哪些进了 itest、哪些没进、
> 哪些做了压缩/改写。人读入门 + 评审对账用。
> **版本**：`apps/itest/VERSION`（本表随每次发布更新；数字以构建期 `registration.json` 为准）。
> **最近更新**：（v1.1.0 迭代）；v1.1.1**无覆盖/计数变化**
> （平台耦合修复 + 元数据，见 [docs/releases/2026-11-30/](docs/releases/2026-11-30/)）。

---

## 0. 读法

| 状态 | 含义 |
|---|---|
| **全量并入** | 工程的测试意图与主要用例都进了 itest，差异仅在框架适配（去 `main.c`、入口/结果模块） |
| **部分并入** | 只并入一部分用例，被裁的项在 §3/§4 写明原因 |
| **改写并入** | 源工程不是 ztest 或协议不同，进 itest 时重写为框架套件（不是逐字搬） |
| **不并入** | 有明确理由不进整合固件（性能、破坏性、资源、prot 口径等） |

> 注：itest 是**资源受限的整合固件**，不是 `projects/` 的镜像。选择与压缩规则见
> [`CLAUDE.md`](CLAUDE.md) §2 与 [`ITERATION.md`](ITERATION.md)；本轮逐项取舍见
> [`docs/releases/2026-11-27/ITEST覆盖与裁剪-2026-11-27.md`](docs/releases/2026-11-27/ITEST覆盖与裁剪-2026-11-27.md)。

---

## 1. 总览

| 项 | 数值（v1.1.0，构建定稿） |
|---|---|
| `projects/` 工程数 | 28（`otbn_keygen_test`/`otbn_scheme_test` 已合并入 `otbn_test`，新增 `crypto_concurrency_test`；净 27） |
| itest 包（cpu1 / cpu2） | 以 `driver_test/packs.cmake` 为准（本轮 `crypto_api` 停用；新增 `sm4_hw`、`mbedtls_hw`(套件名 `hash_hw`) 等） |
| 套件 / 用例（cpu1） | **32 套件 / 342 用例**（`registration.json`，2026-12-22 含 `otbn_slot` s19..s22）；ROM 704,256 B；RAM **220 / 512 KiB（42.97%）**（LOG 8K、`MBEDTLS_HEAP` 14K） |
| 套件 / 用例（cpu2） | **71 套件 / 255 用例**（`registration.json`，2026-12-18 含 `crypto_conc_hw`）；ROM **352 / 396 KiB（88.89%）**；RAM **300 / 364 KiB（82.42%）**；`_image_ram_end=0x100AF000` |
| 对 prot 包络余量 | cpu1 248 → 余 **28 KiB**；cpu2 `ram_ro` 376 → 余 **24 KiB**（实占 352）；`ram` 384 → 余 **84 KiB**（实占 300） |
| 明确不并入的工程 | 6 个工程 + 若干部分用例/暂缓项（见 §5） |
| 本轮压缩/优化 | cpu1：trng 共享、栈/heap/arena 下调、cipher 大缓冲改 malloc；cpu2：大 rodata→RAM 段 53,732 B。详见 §4 |
| 上板 `itest run all`（1.1.3，2026-12-09） | **pass=20 fail=2 incomplete=0 not run=3**。crypto 全 PASS（`mbedtls` 61/61、`sm4_hw` 9/9、`mbedtls_hw` 7/7、`otbn_deleg` 48/48）；fail=2 = `i2c`/`i3c`（本机未接跨核外部跳线，见下方与 README §4）；not run=3 = `app_iwdg_reset`/`iopmp_probe`/`sec_iwdg_reset`（manual/destructive） |
| 上板 `itest run crypto_conc`（2026-12-18） | **PASS 3/3**（cpu1 `otbn_session_concurrent` + `same_engine_conflict_concurrent` 2/2，cpu2 `same_engine_conflict_concurrent` 端点计 1；`itest summary: crypto_conc PASS 3/3`） |

---

## 2. 逐工程总表

| # | `projects/` 工程 | itest 包（核） | 状态 | 说明 |
|---:|---|---|---|---|
| 1 | `adc_temper_test` | `test_adc_temper`（cpu2） | 全量并入 | 10/10 |
| 2 | `app_iwdg_cpu2_test` | `test_app_iwdg`（cpu2）+ `test_app_iwdg_reset`（cpu1） | 部分并入 | 常规 16 例 + 复位仲裁 1 例；`app_iwdg_quick*` 2 例未并入 |
| 3 | `crypto_api_test` | ~~`test_crypto_api`（cpu2）~~ | **本轮移除** | Zephyr crypto 驱动接口，不是 mbedtls；用户决定不再测试（包目录保留、不装配） |
| 4 | `dma_test` | `test_dma`（cpu2） | 部分并入 | 常规 7 例；`dma_destructive` 9 例未并入（破坏性，`run all` 不调度） |
| 5 | `emmc_test` | — | 不并入 | 无 itest 包（见 §5） |
| 6 | `eth_test` | — | 不并入 | 无 itest 包（见 §5） |
| 7 | `flash_test` | `test_flash`（cpu1） | 全量并入 | 10/10 |
| 8 | `i2c` | `test_i2c_pure_controller`（cpu1）+ `test_i2c_pure_target`（cpu2） | 改写并入 | 原工程非 ztest；改写为双核 pure controller/target，用例名带 `i2c_` 前缀，另加 `i2c_pins` / `speed_matrix` |
| 9 | `i2cf_test` | `test_i2cf`（cpu2） | 全量并入 | 21/21（含 target 自注册修复） |
| 10 | `i3c_dualcore_test` | `test_i3c_controller`（cpu1）+ `test_i3c_target`（cpu2） | 改写并入 | 框架化 + 协议头；35 个宏用例 + `i3c_pins` |
| 11 | `i3c_i2c_switch_test` | — | 不并入 | 无 itest 包（见 §5） |
| 12 | `iopmp_test` | `test_iopmp_probe`（cpu1，manual） | 部分并入 | 寄存器级用例**不并入**（cpu2 启动后 IOPMP 锁定，cpu1 不能再改配置）；保留 cpu2 主动触发越权错误的探针 `iopmp_probe`（manual，会复位 cpu2，不进 run all） |
| 13 | `mbedtls_test` | `test_mbedtls`（cpu1，OTBN ALT + 硬件 AES ALT）+ `test_mbedtls_hw`（cpu2，套件 `hash_hw`，7 例）+ `test_sm4_hw`（cpu1，9 例） | 部分并入 | cpu1：hash/cipher/ecc/rsa/pointops/robustness/thread_safety + `ecdsa_alt`（8）；**1.1.3 起 cipher 的 20 个 AES 用例走硬件 AES ALT**、`sm4_hw`(9, SM4 HW ALT) 也迁到 cpu1；cpu2：仅 `hash_hw`(7，HW SHA)。cpu2 的 cipher 源码/向量已于 1.1.3 删除（AES/SM4 覆盖迁到 cpu1）。ECC/RSA/robustness 不上 cpu2（无硬件 ALT / 需软件 RSA+熵源） |
| 14 | `mbox_test` | `test_mbox`（cpu1）+ `test_mbox_controller`（cpu2） | 改写并入 | 原工程非 ztest（case-id + 协议），重写为 ztest；本轮 **cpu1 8 + cpu2 10 = 18**（`rtc_sync` 改为经 mbox 向 cpu1 取时；**未删例**） |
| 15 | `otbn_delegation_test` | `test_otbn_deleg_server`（cpu1）+ `test_otbn_deleg_client`（cpu2）+ `otbn_slot`（cpu1 13 / cpu2 15，按 registration.json） | 部分并入 | `otbn_deleg` cpu1 **28** + cpu2 **30**、`otbn_slot` cpu1 **13** + cpu2 **15**（s12 已并回；2026-12-22 cpu1 新增 s19_thread_lock_nesting / s20_thread_lock_waits / s21_thread_lock_serializes / s22_slot_soft_dispatch（2026-12-29 起验证注册回调即接管、底层不跑 OTBN/不拿锁、未注册走硬件默认超时），server-only 编译、复用共享 arena，无 SKIP）。**起不再对称注册**：本核没有的角色用例整条不编译（cpu1 裁掉 r04/r90、s08/s10/s11/s13–s18、t16d/t90；cpu2 裁掉 s04/s09），`otbn_deleg` 组按 PASS 计入 run all，不再出现角色 SKIP。规则见 `ITERATION.md` §2.3。8 个压力/bench 仍未并入。**2026-12-18 工程侧精简**：case_explicit_api / case_rsa_delegation / case_slot 合并进 case_default（49 项），case 目录删除，覆盖不变 |
| 16 | `otbn_keygen_test`（原工程已合并） | — | 不并入 | 原独立工程已删除，源码/向量合并入 `projects/otbn_test`（keygen 套件 17 项，含 3 线程并发 modexp KAT）；itest 仍不并入（与 mbedtls/otbn_scheme 覆盖重叠） |
| 17 | `otbn_scheme_test`（原工程已合并） | `test_otbn_scheme`（cpu1） | 全量并入 | itest 包保留原 36 例单线程版本（ztest 栈 16384→8192）；2026-12-18 源工程合并入 `projects/otbn_test`，合并版 36 个检查收敛为 3 线程并发项 `scheme_vectors_concurrent`，判据不变 |
| 18 | `otbn_selftest` | `test_otbn_selftest`（cpu1） | 全量并入 | 13/13（原 31 例中平台未编译的算法模块被裁） |
| 19 | `otbn_test` | — | 不并入 | 11-18 按 prot 口径移出；`t16d`/`t90` 不启用（理由见当轮记录）；部分能力由 `test_mbedtls`/`test_otbn_selftest`/`otbn_slot` 覆盖。**2026-12-18**：原 `otbn_keygen_test`、`otbn_scheme_test` 合并入本工程（单核覆盖更全、并发化），仍不进 itest |
| 20 | `perf_test` | — | 不并入 | 性能矩阵（94 新增项）；非功能判定，cpu2 ROM 余量小，prot 口径排除 |
| 21 | `pwm_test` | `test_pwm`（cpu2） | 全量并入 | 12/12 |
| 22 | `qspi_flash_test` | `test_qspi_flash`（cpu2） | 改写并入 | 4 套件合并为 1 套件 + 用例前缀；34 例；校准状态单 boot 快照 |
| 23 | `rtc_ls_test` | `rtc_ls`（9，本轮并入 `rtc_timer` selection 内） | 部分并入 | 硬件 RTC 的 9 例以 `rtc_ls` 并入 `rtc_timer` selection；其余不并入 |
| 24 | `rtc_timer_ls_test` | `test_rtc_timer`（cpu1） | 全量并入 | 15/15 |
| 25 | `sec_iwdg_cpu1_test` | `test_sec_iwdg`（cpu1）+ `test_sec_iwdg_reset`（cpu1） | 部分并入 | 24 例 + 2 个复位用例；复位包 destructive，`run all` 不调度 |
| 26 | `spi_spif_test` | `test_spi_spif`（cpu2）+ `test_spid`（cpu1，SPI 部分） | 部分并入 | spif 36 例在 cpu2；原工程 18 个 `spi` 用例移到 `test_spid`（与 spid 同核共用 spi1） |
| 27 | `spid_test` | `test_spid`（cpu1） | 全量并入 | spid 10 例 + 并入的 spi 18 例 = 28 |
| 28 | `trng_test` | `test_trng`（cpu1） | 全量并入 + 优化 | 24 例；`throughput_64k` 改为 8 KB 滚动缓冲（§4） |
| 29 | `crypto_concurrency_test` | `test_crypto_conc`（cpu1，2 例）+ `test_crypto_conc_hw`（cpu2，1 例） | 新增（压缩并入） | 双核加密并发：cpu1 OTBN session 并发 + 同引擎冲突 + HW AES/SM4；cpu2 HW SHA/SM3 同引擎并发；cpu1 2 线程 ×5120B 栈（两项各 15s）；cpu2 3 线程 ×2048B 栈（单项 30s）；cpu1 RSA 只到 2048 位；cpu2 平台 sram 分区 412/348→396/364 KiB 以容纳本包（实占 rodata 352≤prot 376、rw 300≤prot 384，仍在包络内） |

---

## 3. 本轮变更（构建定稿）

### 新增

| 项 | 位置 / 用例 |
|---|---|
| `otbn_scheme` | cpu1，36 例（itest 包保留原单线程版本；源工程已合并入 `projects/otbn_test`，合并版为 3 线程并发项） |
| `crypto_conc` / `crypto_conc_hw` | **cpu1 2 例 + cpu2 1 例**（2026-12-18 新增双核并发：OTBN session 并发 + 同引擎冲突 + HW AES/SM4 + HW SHA/SM3）；cpu1 2×6144B 栈/RSA≤2048，cpu2 3×3072B 栈 |
| `mbedtls/ecdsa_alt` | cpu1，8 例（9 例剔除 `concurrent_sign_verify`） |
| `otbn_slot` | cpu1 **13**（含 `s12_server_race` + `s19..s22` thread lock/soft dispatch） + cpu2 **15** |
| `rtc_ls` | cpu1，`rtc_timer` selection 内，9 例 |
| `mbox` | **cpu1 8 + cpu2 10 = 18**（`rtc_sync` 改为经 mbox 向 cpu1 取时；未删例） |
| `sm4_hw` | **cpu1**（1.1.3 从 cpu2 迁入），独立 selection，9 例（SM4 硬件 ALT） |
| `mbedtls_hw` | cpu2，套件名 **`hash_hw`**，7 例（HW SHA，1.1.3 起 hash-only） |

### 移除

| 项 | 原因 |
|---|---|
| `crypto_api`（cpu2） | Zephyr crypto 驱动接口，用户 决定停测；包目录保留、不装配 |

### 暂缓

| 项 | 原因 / 恢复条件 |
|---|---|
| cpu2 mbedtls `cipher` **29 例** | **1.1.3 已删除**（用户决策）；AES 20 例由 cpu1 `test_mbedtls/cipher` 以硬件 AES ALT 覆盖，SM4 9 例由 cpu1 `sm4_hw` 覆盖 |

### 修复

| 项 | 内容 |
|---|---|
| **B1 控制通道** | `itest_peer.c` 显式 `mbox_set_enabled(ch9)`；peer 组恢复（见 [FRAMEWORK.md](FRAMEWORK.md) §2.1） |
| `otbn_slot` | s12/s08 槽位问题修复 |
| cpu2 SHA 时钟 | `cpu1/src/glue/soc_clock_hook.c` 强定义 `soc_peripheral_clock_init_hook` |
| `rtc_ls` alarm | alarm IRQ 重使能 |
| cpu2 `--no-relax-gp` | `zephyr_link_libraries(-Wl,--no-relax-gp)`（见 [HARDWARE.md](HARDWARE.md) §3.2） |
| `mbedtls_hw` 套件改名 `hash_hw` | 解与 cpu1 `hash` 的同名 arm 冲突（见 [FRAMEWORK.md](FRAMEWORK.md) 缺陷登记） |
| **RTC 归属** | cpu2 `test_mbox_controller` 不再打开 `&rtc`；PMU RTC 由 **cpu1 独占**（cpu1 的 `rtc_ls` 与 `mbox` target 同核共用）。原因：cpu2 的 RTC ISR（`alarm_cb=NULL`）会抢清 IRQ16 |
| **otbn 结构** | **只编本核角色用例**（起整条不编译，规则见 `ITERATION.md` §2.3）；`otbn_deleg` 组按 PASS 进 run all，无 SKIP；s12 曾因 `otbn_lock` 等待超过看门狗拆为 manual；起随“有界超时 + 可抢占测试线程”的修复**并回 `otbn_slot`（safe，进 run all）** |
| **mbedtls heap 16K** | `MBEDTLS_HEAP_SIZE` 12→16K：RSA4096 `rsa_complete` 峰值 12,920 B，12K 必失败（`-0x4090` = `RSA_BAD_INPUT\|MPI_ALLOC`） |
| **结果面传输** | `itest_peer.c` 的 `mbox_set_enabled` 只调一次（去 warning 风暴）+ 发送重试 20×1ms→**200×2ms**（修 otbn_deleg 结果回传丢失/INCOMPLETE） |
| **LOG 缓冲保持 16K** | 8K 未降低丢行（16K 仍约 100 行/轮，根因是重复 warning 风暴，已由结果面修复处理），故回 16K |

---

## 4. 优化 / 压缩清单

> 规则：每项判据不变或更严；登记在该包 `suite.yaml.adaptations` 与本节。

### 4.1 cpu1

**第一轮**

| 项 | 原 → 现 | 收益 |
|---|---|---|
| trng 缓冲 | 8 KB 共享（复用 `buf8k`） | −16 KiB |
| `otbn_selftest` heap | 32 → 16 KiB | −16 KiB |
| i2c 缓冲 | 512 → 256 | 每处 −256 B |
| otbn_deleg 静态栈 | 共享 arena（server −41.6 KiB / client −23.6 KiB）+ s12 专属 8 KiB 栈 | ≈ −57 KiB |
| mbedtls cipher 大缓冲 | 3×8 KiB → malloc | −24 KiB |
| main 栈 | 10240 → 2048 | −8 KiB |
| `otbn_scheme` ztest 栈 | 16384 → 8192 | −8 KiB |
| `ecdsa_alt` | 9 → 8 例（去并发） | −12 KiB 静态栈 |
| otbn 结构 | 只编本核角色用例（整条不编译）+ s12 并回 `otbn_slot` | 组判 PASS，无 SKIP |

**第二轮（acceptance #5，实测上板无回归）**

| 项 | 原 → 新 | 节省 | 依据 / 风险 |
|---|---|---:|---|
| s12 专用栈（`otbn_slot` 包内） | 8192 → 4096 | −4.0K | 实测 used 364–412 |
| `mbedtls_thread_safety` 栈 ×2 | 6144 → 4096 | −4.0K | 峰值 3532 |
| LOG 缓冲 | 16384 → 8192 | −8.0K | 上板 dropped 58/60（与 16K 的 59 持平） |
| shell 栈 | 4096 → 2048 | −2.0K | 仅转发 |
| cipher/trng 并发栈 ×4 | 2048 → 1024 | −4.0K | 实测 <1K |
| ztest 栈 | 8192 → 6144 | −2.0K | 峰值 3532 + 静态帧 ~1.4K |
| mbedtls heap | 16384 → 14336 | −2.0K | RSA 峰值 12,920；`rsa4096`/`heap_stress` 上板无 ALLOC |
| malloc arena | 26624 → 25600 | −1.0K | cipher 24,576 请求，上板 `interleaved=1` |
| 系统堆 | 4096 → 0 | −4.0K | objdump 5 个 `k_malloc` 类 API 零调用者；上板无失败 |

> 第二轮恢复方式：各项可在对应 `prj.conf` / `conf/*.conf` 写回原值重建，判据未改。

### 4.2 cpu2

| 项 | 原 → 现 | 收益 |
|---|---|---|
| 大 rodata → RAM 段 | `cpu2/src/cpu2_ram_rodata.ld`（`zephyr_linker_sources(ROM_SECTIONS ...)` + `GROUP_LINK_IN(RAM)`）：ecp_curves 5.7K + itest_logic catalog 21.6K + spif 12.6K + i2cf 10.7K | **53,732 B**；ROM 392→352，加 sm4 后 364 |
| main 栈 | 10240 → 2048 | +8 KiB（RAM） |
| `mbedtls_hw` | `CONFIG_CRYPTO=n` | 去掉 crypto 框架开销 |

> 量化结果（构建实测）：cpu1 **30 套件/324 用例**、RAM **208/512（40.63%）**、ROM 642,816 B；cpu2 **71 套件/265 用例**、ROM **364/412（88.35%）**、RAM **288/348**、`_image_ram_end=0x100AF000`。

---

## 5. 不并入 / 暂缓清单（含替代覆盖）

> **裁剪优先级（功能核心优先，用户明确）**：功能性质测试是核心，必须保障"驱动没问题"；
> **性能 / 吞吐 / 统计类的额外项优先减少**。排序 = 性能/吞吐/统计冗余 → 重复边界用例 →
> 功能核心（**功能核心不得在无用户确认下删除**）。任何删用例须写「替代覆盖是什么 +
> 恢复方式」，登记到该包 `suite.yaml.adaptations` 与本文 §4，目的始终是保证驱动功能正确性
> 而非刷性能指标（详见 [ITERATION.md](ITERATION.md) §3.0/§4）。

### 5.1 整工程不并入

| 工程/项 | 用例量 | 理由 / 替代覆盖 |
|---|---|---|
| `perf_test`（含 `perf_peer`） | 94 | 性能吞吐，非功能判定；prot 口径排除 |
| `otbn_test` | — | 按 prot 口径移出；`t16d`/`t90` 不启用；由 mbedtls OTBN ALT / otbn_selftest / otbn_slot 覆盖 |
| `emmc_test` | 12 | 无对应驱动/资源，不在 prot 测试面 |
| `eth_test` | 8 | 板级 PHY/网络环境不稳定 |
| `otbn_keygen_test` | 27 | 已合并入 `projects/otbn_test`（原工程删除）；itest 不并入：与 mbedtls/otbn_scheme 覆盖重叠，算力/时间不适合 |
| `i3c_i2c_switch_test` | — | 用户确认现有 `i3c`/`i2c` 的 IO 切换已覆盖（[ITERATION.md](ITERATION.md) §4.2） |

### 5.2 部分用例 / 暂缓（写清替代覆盖与恢复条件）

| 项 | 处理 / 替代覆盖 / 恢复条件 |
|---|---|
| cpu2 mbedtls `cipher` **29 例** | **1.1.3 迁移而非暂缓**：源码/向量删除；AES 20 例在 cpu1 `test_mbedtls/cipher` 走硬件 AES ALT（同源向量），SM4 9 例在 cpu1 `sm4_hw`。功能覆盖不丢，且不再占 cpu2 代码区 |
| `dma_test` `dma_destructive` 9 例 | 破坏性，`run all` 不调度；standalone 覆盖 |
| `app_iwdg` `quick*` 2 例 | 互斥启动期 DT 配置；保留 `projects/app_iwdg_cpu2_test` standalone（[ITERATION.md](ITERATION.md) §4.2） |
| `otbn_deleg` 压力/bench 8 例 | 时间/资源；保留 25 功能面 + `otbn_slot` 18 |
| `mbox` ch1 / ch4 / ch5 | ch1 被 OTBN delegation 端到端占用（真互斥）；ch4/ch5 与 `echo_peer` 冲突（有 start 无 stop）→ 替代覆盖为 delegation / 登记缺口（[ITERATION.md](ITERATION.md) §4.1） |

### 5.3 功能缺口登记（本轮更新）

- **SM4**：已覆盖（`sm4_hw` 9，1.1.3 起在 cpu1）。
- **AES**：已覆盖（cpu1 `test_mbedtls/cipher` 20，1.1.3 起走硬件 AES ALT）。
- **cpu2 mbedtls cipher**：1.1.3 已迁移到 cpu1（见 §5.2），不再占 cpu2。
- **t16d / t90**：不启用（理由见当轮记录）。

---

## 6. 维护规则

1. **每次发布**（`VERSION` 变更）同步更新本表：工程状态、计数、优化项、不并入理由。
2. 数字以构建期 `registration.json` 为准；文档中的计数必须能在本轮构建日志里对上。
3. "不并入"的理由必须写到"下一轮的人能看懂"的程度（为什么、替代覆盖是什么、如何恢复）。
4. 新增/删除包时同时更新：`packs.cmake`、本表、当轮记录
   `docs/releases/<日期>/`、`CHANGELOG.md`、`README.md` / `TEST-GUIDE.md` 的组清单。
   占用变化另更新 [`HARDWARE.md`](HARDWARE.md) §2.3。
5. 选择与压缩的判定规则见 [`CLAUDE.md`](CLAUDE.md) §2 与 [`ITERATION.md`](ITERATION.md)；
   扫描新增测试的流程见 CLAUDE.md §3。
6. **计数来源**：本表套件/用例数一律取构建期 `registration.json`
   （`suite_total`/`test_total`），不取 `suite.yaml` 申报值。
