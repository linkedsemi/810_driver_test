# Changelog — apps/itest

本文件记录 `apps/itest` 的版本变更。版本事实源是 [`VERSION`](VERSION)；
发布检查单见 [`framework/docs/RELEASE.md`](framework/docs/RELEASE.md)。
两核套件/用例计数以构建期 `registration.json` 为准。

## [1.1.3] - 2026-12-09

> 两核计数（构建定稿，`registration.json`）：cpu1 **31 套件 / 335 用例**、
> cpu2 **70 / 254 用例**。本版把 AES/SM4 硬件路径从 cpu2 整体迁到 cpu1（安全核），
> 未改任何判据/阈值，未删除既有已验覆盖（SM4 9 例随包整体迁移）。

> 板级实测（冷启动一次 `run all`）：**pass=20 fail=2 incomplete=0 not run=3**。
> 全部 crypto 组 PASS：`mbedtls` 61/61（cipher 20/20 AES 走硬件 AES ALT、含 `aes_alt_null_params`；
> robustness `sm4_bad_params` 随 SM4 ALT 生效而编入并 PASS）、`sm4_hw` **9/9**、`mbedtls_hw`
> （`hash_hw`）**7/7**、`otbn_deleg` 48/48、`otbn_scheme` 36/36、`otbn_selftest` 13/13。
> fail=2 为 `i2c`（0/47）/`i3c`（0/67），原因是本机未接 README §4 要求的跨核外部跳线
> （I3C5_SCL(PJ10)↔I3C6_SCL(PJ08)、I3C5_SDA(PJ11)↔I3C6_SDA(PJ09)），现象为 `i2c_write @0x58`
> 首次即 -EIO(NACK)、i3c "target not discovered"(-ENODEV)，整组全失败、重跑复现；与本次改动无关
> （diff 不触及 i2c/i3c 引脚/驱动）。not run=3 = `app_iwdg_reset`/`iopmp_probe`/`sec_iwdg_reset`（manual/destructive）。

### 变更

- **AES/SM4 硬件路径迁到 cpu1（安全核）**：
  - `sm4_hw` 包整目录 `cpu2/src/` → `cpu1/src/`（9 个 SM4 HW 用例 + conf + `&sm4` overlay），
    `packs.cmake` 从 cpu2 栏移到 cpu1 栏。
  - cpu1 `test_mbedtls/conf/mbedtls.conf` 打开 `CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI=y`：
    `cipher` 套件 19→20 个 AES 用例（新增 `aes_alt_null_params`）改走硬件 AES ALT（LSCRYPT）。
  - cpu1 `sm4_hw.conf` 的 `CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT=y` 实际生效；
    `robustness/sm4_bad_params` 随之编入（335 = 324 + 9 + 1 + 1）。
  - cpu1 `cipher_test.c` 内 SM4 块整块 `#if 0`（避免与 `sm4_hw` 选择项重复注册），
    恢复方式见块首注释。
  - 时钟：复用 `cpu1/src/glue/soc_clock_hook.c`（已开 CALC_SHA/SHA512/CRYPT/SM4/TRNG）。
- **cpu2 撤销**：删除 `test_mbedtls_hw` 的 `cipher_test.c` 与 `cipher_vectors*.h`；
  `suite.yaml` sources 只留 hash；`mbedtls_hw.conf` 去掉 AES/SM4 ALT；`overlay` 去掉 `&sm4`；
  `mbedtls_test_protocol.h` 去掉 `cipher_vectors.h` include。cpu2 = `hash_hw` 7 例。
  `test_crypto_api` 目录保留（不装配，用户 2026-11-27 决定）。

## [1.1.2] - 

> 两核计数：cpu1 **30 套件 / 324 用例**、cpu2 **71 / 263 用例**（registration.json）。
> 本版只改装配口径与测试侧恢复，未改任何判据/阈值。

> 板级实测（冷启动一次 `run all`）：**pass=21 fail=1 incomplete=0 not run=3**；
> 唯一 FAIL 仍是 `trng0/apb_monobit_8k`（B2）；`otbn_deleg` 组为 PASS（不再 INCOMPLETE）；`i2cf` 19/19。
### 变更

- **交付包**：`docs/releases/2026-12-01/itest_handoff-v1.1.2-2026-12-01.zip` + `.sha256`
  （sha256 以同名 `.sha256` 为准；包内文档不内嵌包哈希）。
- **角色专属用例不再注册**（按 prot FEEDBACK-FINAL §3）：本核没有的角色/后端用例改为 `#if` 整条不编译，
  不再以 `ztest_test_skip()` 进入验收汇总。cpu1 裁掉 13 条（`otbn_slot` s08/s10/s11/s13–s18、`otbn_deleg` r04/r90、
  后端类 t16d/t90）、cpu2 裁掉 2 条（`otbn_slot` s04/s09）。⇒ `otbn_deleg` 组按 PASS 计入 `run all`，不再 INCOMPLETE。
- **i2cf 测试侧恢复补强**：`i2cf_reset_all()` 增 `INTR_CLR`；`em_prescan()` 增热身笔 + 每地址 3 次重试；
  `isr_addr_beyond_whitelist` / `filter_passthrough_whitelist` 判定笔前加热身；套件挂 `after` 钩子消化残留。
## [1.1.1] - 

> 两核计数：cpu1 **30 套件 / 335 用例**、cpu2 **71 / 265**（registration.json）。交付包 sha256 以同名 `.sha256` 为准。
>
> 板级实测：`itest run trng` → **trng0 8/9 FAIL**（`apb_monobit_8k` ones=64.27%，B2 驱动缺陷）、trng1 15/15 PASS。该 FAIL **按设计保留在 `run all` 里**，不放宽判据、不拆出自动批跑 —— 测试的目的是暴露驱动缺陷。
>
> 全量实测（-11，最终镜像冷启动）：`run all` = **pass=20 fail=1 incomplete=1 not run=3**，
> 唯一 FAIL 为 `trng0/apb_monobit_8k`（B2）；`otbn_slot/s12_server_race` PASS 0.101 s；`iopmp_probe` 单跑 PASS。
### 说明

- **`iopmp_probe` 保留（cpu1，manual）**：这是 **cpu2 主动触发越权错误**的探针（cpu2 读 cpu1 SRAM → IOPMP 拒绝 → app_iwdg 复位 cpu2 → cpu1 握手核对）。它会让对核复位，因此不进 `run all`，只能 `itest run iopmp_probe` 单跑。
  - 被移除的是**寄存器级 `iopmp` 组**（早于本版）：cpu2 启动后 IOPMP 策略锁定，cpu1 不能再改配置做寄存器验证。

### 变更

- **s12 并回 `otbn_slot`**：`otbn_lock` 等待超过看门狗的问题已由 `CONFIG_ZTEST_THREAD_PRIORITY=5`（测试线程可抢占）与 `CONFIG_LS_OTBN_SESSION_REQUEST_TIMEOUT_MS=120000`（有界等待）消除；含修复固件单跑两次 PASS（0.101 s / 0.098 s），独立 manual 包 `otbn_race` 删除，s12 作为 `otbn_slot` 的 safe 用例回到 `run all`。
- 文档同步：`TEST-GUIDE` / `ITERATION` / `HARDWARE` / `COVERAGE` / `framework/docs` 中关于 IOPMP 的表述统一为「寄存器级组不并入（cpu2 启动后策略锁定）；`iopmp_probe` 保留为 manual」——**不是移除 `iopmp_probe`**。

## [1.1.0] - 

> 构建已定稿（31/335、71/265，A 最终拆包 + cpu1 第二轮压缩）；**板级上板（final_acceptance_5，两遍干净 boot 与 acceptance_4 逐项一致）：pass=20 fail=1 incomplete=1 not run=4**；交付包 `itest_handoff-v1.1.0-2026-11-27.zip` + `.sha256`（sha256 以同名 `.sha256` 为准；包内文档不内嵌包哈希；B2 登记 RISK）。

### 新增

- **`otbn_scheme`（cpu1，36 例）**：OTBN 软件 ECDSA/SM2 **scheme 层**直接 API；源文件与 projects 逐字节一致。
- **`mbedtls/ecdsa_alt`（cpu1，8 例）**：ECDSA ALT 契约；9 例中不并入 `concurrent_sign_verify`（D1，与 thread_safety 重叠且独占静态栈）。
- **`otbn_slot`（cpu1 17 + cpu2 17）+ `otbn_race`（cpu1 1，独立 manual 包）**：OTBN 槽位用例本轮并入；**对称注册**（`#else ztest_test_skip()`），每核 SKIP 角色专属用例（`otbn_deleg` cpu1 r04/r90、`otbn_slot` cpu1 s08/s10/s11/s13–s18；cpu2 s04/s09）；`otbn_race` 不进 run all，可 `itest run otbn_race` 单跑 s12。
- **`rtc_ls`（cpu1，`rtc_timer` selection 内，9 例）**：硬件 RTC 用例本轮并入。
- **`mbox`（cpu1 8 + cpu2 10 = 18）**：双核 mbox 用例扩展（`rtc_sync` 改为经 mbox 向 cpu1 取时；未删例）。
- **`sm4_hw`（cpu2，独立 selection，9 例）**：SM4 硬件 ALT 覆盖。
- **`mbedtls_hw`（cpu2，套件名 `hash_hw`，7 例）**：mbedtls 硬件 ALT（HW SHA）。

### 变更（资源压缩）

- **cpu1（两轮压缩）**：① trng 8K 共享（−16K）、`otbn_selftest` heap 32→16K、i2c 512→256、otbn_deleg 共享 arena（server −41.6K / client −23.6K + s12 8K）、cipher 3×8K→malloc（−24K）、main 栈 10240→2048、malloc arena 32→26K、并发栈下调、otbn 结构（对称注册 + s12 拆 manual `otbn_race`）；②（acceptance #5）`otbn_race` 栈 8192→4096、thread_safety 栈 ×2 6144→4096、LOG 16384→8192（上板 dropped 58/60，与 16K 的 59 持平）、shell 栈 4096→2048、cipher/trng 并发栈 ×4 2048→1024、ztest 栈 8192→6144、mbedtls heap 16384→14336（RSA 峰值 12,920，`rsa4096`/`heap_stress` 无 ALLOC）、malloc arena 26624→25600、系统堆 4096→0（5 个 k_malloc 类 API 零调用者）。结果 **RAM 208 / 512 KiB**、ROM **642,816 B**。详见 [COVERAGE.md](COVERAGE.md) §4。
- **cpu2**：**大 rodata → RAM 段**（`cpu2/src/cpu2_ram_rodata.ld`，`zephyr_linker_sources(ROM_SECTIONS ...)` + `GROUP_LINK_IN(RAM)`：ecp_curves 5.7K + `itest_logic` catalog 21.6K + spif 12.6K + i2cf 10.7K = **53,732 B**）；main 栈 10240→2048；`mbedtls_hw` `CONFIG_CRYPTO=n`。结果 **ROM 364 / 412 KiB（88.35%）**、RAM **288 / 348 KiB**、`_image_ram_end=0x100AF000`。
- **常驻规则**：新增 [`CLAUDE.md`](CLAUDE.md)；**发布检查单** [`framework/docs/RELEASE.md`](framework/docs/RELEASE.md)；**覆盖矩阵** [`docs/releases/2026-11-27/`](docs/releases/2026-11-27/)。
- **交付打包**：`make_handoff.py` 增加 `version` / `git_commit` / `git_dirty` / `suite_counts`；包名 `itest_handoff-v<VERSION>-<date>.zip`。
- **文档结构**：按主题收敛为顶层权威文档（HARDWARE/PORTING/FRAMEWORK/ITERATION/COVERAGE），历史下沉 `docs/releases/`。

### 移除

- **`crypto_api`（cpu2）**：Zephyr crypto 驱动接口，用户 决定停测；包目录保留、不装配。

### 暂缓

- **cpu2 mbedtls `cipher` 29 例**：源码/向量保留、编译期关闭；ROM 下限约 76K，prot `ram_ro` 376K 放不下。恢复条件见 [COVERAGE.md](COVERAGE.md) §5.2（功能核心，需用户确认）。

### 修复

- **B1 控制通道死锁**：`framework/core/itest_peer.c` 的 `itest_peer_ctrl_init()` 显式 `mbox_set_enabled(ch9)`（`-EALREADY` 视为成功）。
- **otbn_slot** s12/s08 槽位问题。
- **cpu2 SHA 时钟**：`cpu1/src/glue/soc_clock_hook.c` 强定义 `soc_peripheral_clock_init_hook`。
- **rtc_ls** alarm IRQ 重使能。
- **cpu2 `--no-relax-gp`**：`zephyr_link_libraries(-Wl,--no-relax-gp)`。
- **`mbedtls_hw` 套件改名 `hash_hw`**：解与 cpu1 `hash` 的同名 arm 冲突。
- **RTC 归属**：cpu2 `test_mbox_controller` 不再打开 `&rtc`；PMU RTC 由 **cpu1 独占**（cpu1 `rtc_ls` 与 `mbox` target 同核共用）。原因：cpu2 RTC ISR（`alarm_cb=NULL`）抢清 IRQ16。
- **otbn 结构**：**对称注册恢复**（`#else ztest_test_skip()`），每核 SKIP 角色专属用例；`otbn_deleg` 组恢复 peer/safe 进 run all（SKIP 使组判 INCOMPLETE、0 FAIL，框架记账）；s12 竞态拆独立 **manual 包 `otbn_race`**（不进 run all）。根因驱动层 `otbn_lock` 跨核引擎竞争，测试侧不可串行化。
- **mbedtls heap 16K**：12K 下 RSA4096 `rsa_complete` 失败（`-0x4090` = `RSA_BAD_INPUT|MPI_ALLOC`），16K 修复。
- **结果面传输**：`itest_peer.c` `mbox_set_enabled` 只调一次（去 warning 风暴）+ 发送重试 20×1ms→**200×2ms**（修 otbn_deleg 结果回传丢失/INCOMPLETE）。

### 不并入 / 暂缓（登记于覆盖矩阵）

- `perf_test`（含 `perf_peer`）：性能非功能判定 / prot 口径排除。
- `otbn_test`：按 prot 口径移出；`t16d`/`t90` 不启用。
- `emmc_test` / `eth_test` / `otbn_keygen_test` / `i3c_i2c_switch_test`：见 [COVERAGE.md](COVERAGE.md) §5。
- 部分用例：`dma_destructive`、`app_iwdg_quick*`、`otbn_deleg` 压力/bench、`mbox` ch1/ch4/ch5、cpu2 cipher 29（见 §5.2）。

### 套件与用例计数（构建期 `registration.json`）

| 核 | 套件 | 用例 | ROM | RAM |
|---|---:|---:|---|---|
| cpu1 | **31** | **335** | 642,816 B / 960 KB | **208 / 512 KiB** |
| cpu2 | **71** | **265** | **364 / 412 KiB（88.35%）** | **288 / 348 KiB** |

**对 prot 包络余量**：cpu1 248 → 余 **40 KiB**；cpu2 `ram_ro` 376 → 余 **12 KiB**；`ram` 384 → 余 **96 KiB**。

### 上板（final_acceptance_5，两遍干净 boot `itest run all`，与 acceptance_4 逐项一致）

- 结果：**`pass=20 fail=1 incomplete=1 not run=4`**。
  - **fail=1**：`trng`（`trng0/apb_monobit_8k` ones≈64%，共享树 `3e7f982` / B2）。
  - **incomplete=1**：`otbn_deleg 34/47`（13 例角色 SKIP、0 FAIL；框架记账，无传输丢失，`recv/unknown/missing` 无打印）。
  - **not run=4**：`app_iwdg_reset`、`iopmp_probe`、`sec_iwdg_reset`、`otbn_race`(manual)。
    **NOT RUN 由基线 3 增至 4**——新增 manual 包 `otbn_race`（不进 `run all`，可
    `itest run otbn_race` 单跑 s12）。
  - **其余全 PASS**：flash 10、i2c 47、i3c 67、mbedtls 59、mbox 18、otbn_scheme 36、
    otbn_selftest 13、rtc_timer 24、sec_iwdg 24、spid 28、uart、adc_temper、app_iwdg、dma、
    i2cf、mbedtls_hw 7、pwm、qspi_flash 34、sm4_hw 9、spi_spif 36。
- **关键单组**：`mbedtls` 59/59 PASS（`rsa4096_modexp` 4.010 s，heap max 9660 / limit 16384）；
  `rtc_timer` 24/24（`alarm_fires triggered=1`）；`mbox` 18/18；`mbedtls_hw` 7/7；`sm4_hw` 9/9；
  `otbn_deleg` cpu1 36 PASS/11 SKIP、cpu2 45 PASS/2 SKIP、0 FAIL（组 INCOMPLETE = 13 角色 SKIP）。
  `otbn_race` 显式单跑 **CRASH**（s12 `otbn_lock` 跨核竞争，已知；`run all` 不调度；用例保留，
  恢复条件 = 驱动有界锁/跨核串行化）。
- **观察**：`messages dropped` 每轮 cpu1 59（较前 ~100 降）；`fifo full` 每轮 cpu2 16
  （含 ch6 **2** 条 + ch9 **14** 条）；`hello=-116` 无；otbn arena 栈峰值 4096/used 2336。
- **第二轮压缩无回归**：cpu1 RAM 240→**208/512 KiB**；两遍 `run all` 与 acceptance_4 逐项相同。
- 镜像 sha256：cpu1 `afbeff97…`（大小以构建产物为准）、cpu2 `110a90f1…`（476,596 B；cpu2 源未变，bin 仅构建 ID 不同）。
  证据：`final_acceptance_5` 任务目录、`round-2/test_result.json`。

### 已知问题

- **外部（共享树）**：`trng0/apb_monobit_8k`（zephyr APB TRNG 驱动 `3e7f982` 改 RO 配置，bias ~64%）= B2，非本版测试改动。
- **O-59**：`crypto_api/sm4_ext/sm4_gcm_tagfail_output_cleared`（SM4-GCM 解密认证失败未清输出缓冲）——`crypto_api` 已停用、该守卫用例本轮不运行；缺陷仍在驱动侧待拍板（见 [PORTING.md](PORTING.md) §7.2）。
- **框架缺陷**：同名套件跨组 arm（如 cpu1 `hash` 与 cpu2 `mbedtls_hw`）曾冲突，已用改名 `hash_hw` 规避；见 [FRAMEWORK.md](FRAMEWORK.md)。
- 文档口径：`itest summary` 的组结论与逐项行是两个口径（组行 INCOMPLETE 时以逐项 PASS/FAIL 为准并标注缺口归属，`KNOWN_ISSUES` #190）。

### 交付包

- **交付包**：`itest_handoff-v1.1.0-2026-11-27.zip` + `.sha256`，sha256 见同名 `.sha256`；
  **sha256 以同名 `.sha256` 为准**（zip 不能内含自身最终哈希；`docs/releases` 变更后重新打包，
  以其 `.sha256` 为最终）。B2（外部 `trng0`）判 **RISK**、不阻塞功能口径。
- manifest 含 `version=1.1.0` / `git_commit` / `git_dirty` / `suite_counts`
  （每核带 `registration_origin` / `registration_sha256`）。
- 交付包**不含** `docs/archive/**`、`build/`、`itest_gen/`、`__pycache__`、`*.map.gz`；
  文本文件本机路径/用户名打包时脱敏（见 `RELEASE.md §7`）。
