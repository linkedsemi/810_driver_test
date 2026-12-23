# HARDWARE — 板级 / 内存 / 分区 / DTS / 外设归属（itest 权威）

> **权威范围**：两核可见的内存与 flash 布局、SHMEM/MBOX/IOPMP 窗口、DMA 通道、
> IRQ/时钟归属、DTS/overlay 文件清单、以及「从哪个构建产物核实际生效布局」。
> 外设「哪个核拥有」的完整归属表在 [PORTING.md](PORTING.md) §4；本文给物理地址/
> 通道级细节。改写平台层（overlay/prj.conf）前先读本文与 PORTING。
>
> **布局口径**：本板 cpu1 XIP + cpu2 RAM 执行；内存对齐的**目标**是 prot `ls1028_evb`
> 的切分（cpu1 RAM **248 KiB**；cpu2 896 KiB 窗口 rodata 376 / rw 384）。
> ⚠️ **SHMEM/MBOX 地址本板与 prot 不同**（本板 `0x100BE000`/`0x100BF000`，prot
> `0x100FC000`/`0x100FD000`），移植须改。详见 §2、§4、§8。

---

## 1. 一句话

- **cpu1 = 安全核**：代码 XIP 在 flash1，数据在 `0x100C0000` 起的 SRAM；控制台 uart3，
  熵源 trng1；唯一能驱动对核、持有权威表。
- **cpu2 = 业务核**：代码与数据同在 `0x10000000` 起的 SRAM（从 flash 槽
  `0x08100000` 载入）；控制台 uart5；硬件 calc 引擎（SHA/SM4/SHA512）与 DMAC 归它。
- 两核共享窗口（**本板地址**，prot 不同见 §8）：SHMEM `0x100BE000`（4 KB，配对/心跳/身份）、
  MBOX `0x100BF000`（4 KB，控制面/结果面）。

---

## 2. prot 资源包络 vs 本板

> **prot 布局以 `zephyr/boards/linkedsemi/ls1028_evb/` 的 overlay 为准**（用户明确）：
> - **prot cpu1**（`ls1028_evb_lsqsh_cpu1_prot.overlay`）：`/delete-node/ sram_ro, sram` 后
>   重建 `sram: memory@10102000 reg=<0x10102000 0x3E000>`（注释 "customer 248 KB region"）
>   ⇒ **RAM = 0x3E000 = 248 KiB**（口语常被说成 256K；**以板级文件 248 KiB 为准**）。
>   **XIP 执行**（`zephyr,flash = &flash_xip_partition`@0x08010100/0x9E000）。
> - **prot cpu2**（`ls1028_evb_lsqsh_cpu2_prot.overlay`）：`sram: memory@10000000
>   reg=<0x10000000 DT_SIZE_K(896)>` ⇒ **896 KiB sram 窗口，RAM 执行**（`zephyr,flash =
>   zephyr,sram = &sram`）。实测段占 **约 rodata 376 KB / rw 384 KB**（是切分，不是独立节点）。
>   `PFR_TPM` 52K@0x100E7000；SHMEM 0x100FC000、MBOX 0x100FD000 各 4K。
> - **本板（810 lsqsh_evb 本地验证）**：cpu1 XIP，`sram` 放宽到 **512 KB**；cpu2 同
>   `0x10000000` 起窗口（760 KiB）切 `sram_ro` **396** + `sram` **364** KiB（2026-12-18 为 `crypto_conc` 包由 412/348 调整）。
> - **同一类切分、不同分配**：prot `376/384`（在 896 KiB 窗口内）与本板 `396/364` 是**同类
>   切分**，目标是**对齐 prot 376K 代码 / 384K 数据**，不是本板切分。
> - **cpu1 是压缩主战场**：本板 512 KB 不代表 prot 能装下；新测试与压缩目标按 prot cpu1
>   **248 KiB** 设计。

### 2.1 两核 RAM 容量对照

| 核 | prot | 本板（810 本地验证） | 差 |
|---|---|---|---|
| cpu1 | XIP；RAM **248 KiB**（板级 `0x3E000`，口语常称 256K） | XIP；`sram` **512 KB**（0x100C0000 +512K） | 本板 +264 KiB（本地放宽） |
| cpu2 | RAM 执行；sram 窗口 **896 KiB**，实测约 rodata **376** / rw **384** | RAM 执行；`sram_ro` **396** + `sram` **364**（760 KiB；2026-12-18 由 412/348 调整，给 crypto_conc 包腾 RAM） | 同类切分、不同分配：目标对齐 prot 376/384 |

> cpu2 本板 `sram_ro/sram` = **396/364 KiB**（止于 SHMEM `0x100BE000`；2026-12-18 为
> `crypto_conc` 包由 412/348 调整，实测 rodata 352≤prot 376、rw 304≤prot 384）。历史上
> 曾尝试 424/336 给 ROM 腾空间，但加入 `mbedtls_hw` 的 cipher 后 ROM 溢出 8 KiB、noinit
> 顶进 `PFR_TPM` 约 21 KiB，曾回退 412/348。详见 §2.4、§3.2。

### 2.2 本板实测占用（以构建 `zephyr.map` / `registration.json` 为准）

| 核 | RAM 已用 / 容量 | ROM 已用 / 分区 | 备注 |
|---|---|---|---|
| cpu1 | **220 / 512 KiB（42.97%）**（LOG 8K、`MBEDTLS_HEAP` 14K） | **704,256 B** / 960 KB | 2026-12-18 新增 `crypto_conc`（2 线程×5 KiB，栈 6144→5120 下调）；2026-12-22 `otbn_slot` 新增 s19..s22（复用共享 arena，无新静态栈） |
| cpu2 | **300 / 364 KiB（82.42%）** | **352 / 396 KiB（88.89%）** | 2026-12-18 新增 `crypto_conc_hw`（3 线程×2 KiB，栈 3072→2048 下调）；`_image_ram_end=0x100AF000` |

**对 prot 包络的余量（构建实测，2026-12-18）**：cpu1 248 → 余 **28 KiB**；cpu2 `ram_ro` 376 → 余
**24 KiB**（实占 352）；`ram` 384 → 余 **84 KiB**（实占 300）。

> 以上为 构建定稿；**每次构建以 `zephyr.map` 的 `_image_ram_end`/`__rom_region_end`
> 与本轮 `registration.json` 为准**。板级上板（final_acceptance_5，两遍干净 boot **与 acceptance_4
> 逐项一致、无压缩回归**）：**`pass=20 fail=1 incomplete=1 not run=4`**；fail=1 = `trng0`（B2），
> incomplete=1 = `otbn_deleg 34/47`（13 角色 SKIP、0 FAIL），not run=4 = 破坏性/手动（`app_iwdg_reset`/`iopmp_probe`/`sec_iwdg_reset`）。

### 2.3 按包 / 按对象的 RAM 占用（top 对象，属平台 vs 属测试）

> 静态占用为主（`.bss`/`.noinit`/静态栈）；动态堆另计。数值为已知锚点，
> **逐轮以 `zephyr.map` 复核**；清单不全处补「以本轮构建为准」。

| 对象 | 大小（本轮定稿） | 核 | 归属 | 说明 |
|---|---:|---|---|---|
| `test_otbn_deleg` 静态栈 | 共享 arena：server −41.6 KiB / client −23.6 KiB + s12 专属 8 KiB 栈 | 两核 | **测试** | 本轮压缩（原 server ≈96K / client ≈37K）；见 [COVERAGE.md](COVERAGE.md) §4 |
| `test_mbedtls` cipher 大缓冲 | 3×8 KiB → **malloc** | cpu1 | **测试** | 本轮 **−24 KiB**（从 `.bss` 移到堆） |
| `test_crypto_conc` 静态栈 | 2 × 5120 B（`cc_stacks` 11,520 B） | cpu1 | **测试** | 2026-12-18 新增并发包（6144→5120 下调）；实测 stack_free_min 0.9~1.0 KiB |
| `test_crypto_conc_hw` 静态栈 | 3 × 2048 B（`cc_stacks` 8,064 B） | cpu2 | **测试** | 2026-12-18 新增并发包（3072→2048 下调）；实测 stack_free_min 880 B |
| `test_otbn_selftest` `st_heap_buf` | **16 KiB** | cpu1 | **测试** | 本轮 32→16 KiB（判据为最小堆语义，已实测） |
| `test_trng` `buf8k` | 8 KiB 共享 | cpu1 | **测试** | 复用 `buf8k`，**−16 KiB** |
| i2c 缓冲 | 256 | 两核 | **测试** | 512→256 |
| `test_qspi_flash` rbuf / wbuf | 8 + 8 KiB | cpu2 | **测试** | 大传输覆盖依赖；cpu2 包本轮不动 |
| main 栈 | 2048 | 两核 | **平台** | 10240→2048 |
| LOG 缓冲 | **8 KiB** | 两核 | **平台** | 16384→8192（acceptance #5）；上板 dropped 58/60（与 16K 的 59 持平） |
| `_mbedtls_heap` | **14 KiB**（14336 B） | cpu1 | **平台** | 16384→14336；RSA 峰值 12,920，`rsa4096`/`heap_stress` 上板无 ALLOC |
| `malloc_arena` | **25 KiB**（25600 B） | cpu1 | **平台** | 26624→25600；cipher 24,576 请求，上板 `interleaved=1` |
| 系统堆 | **0** | cpu1 | **平台** | 4096→0；objdump 5 个 `k_malloc` 类 API 零调用者，上板无失败 |
| s12 专用栈（`otbn_slot` 包内） | 4 KiB | cpu1 | **测试** | 8192→4096；实测 used 364–412 |
| `mbedtls_thread_safety` 栈 ×2 | 4 KiB | cpu1 | **测试** | 6144→4096；峰值 3532 |
| shell 栈 | 2 KiB | cpu1 | **平台** | 4096→2048（仅转发） |
| cipher/trng 并发栈 ×4 | 1 KiB | 两核 | **测试** | 2048→1024；实测 <1K |
| cpu2 rodata → RAM 段 | **53,732 B**（ecp_curves 5.7K + catalog 21.6K + spif 12.6K + i2cf 10.7K） | cpu2 | **平台** | `cpu2_ram_rodata.ld`，见 §3.2 |
| ztest 工作线程栈 | 6144 + 1536 + 640(PMP) ≈ 8.3 KiB | 两核 | **平台** | 8192→6144；峰值 3532 + 静态帧 ~1.4K |
| `PFR_TPM` 预留 | **约 48 KiB（4×12,296 B = 49,184 B）**；区域 `0x100B1000..0x100BE000`（含对齐跨度约 52 KiB） | cpu2 | **平台** | `_image_ram_end=0x100AF000` 在其下方 4 KiB；**以 `zephyr.map` 为准** |
| SHMEM + MBOX | 4 + 4 KiB | 两核 | **平台契约** | 本板地址；prot 不同见 §8 |

### 2.4 结论

- **已达标（2026-12-18 含 crypto_conc）**：cpu1 **220 / 512 KiB（42.97%）**，对 prot **248 KiB**
  余 **28 KiB**；cpu2 **300 / 364 KiB**、ROM 352/396（88.89%），对 prot `ram_ro` 376 余 **24 KiB**、
  `ram` 384 余 **84 KiB**。
- **本轮已完成压缩**（详见 [COVERAGE.md](COVERAGE.md) §4）：
  cpu1 —— 第一轮：trng 8K 共享（−16K）、selftest heap 32→16K、i2c 512→256、otbn_deleg 共享
  arena（server −41.6K / client −23.6K + s12 8K）、cipher 3×8K→malloc（−24K）、main 栈
  10240→2048、malloc arena 32→26K、并发栈下调；第二轮（acceptance #5）：s12 栈
  8192→4096、thread_safety 栈 ×2 6144→4096、LOG 16384→8192（dropped 58/60）、shell 栈
  4096→2048、cipher/trng 并发栈 ×4 2048→1024、ztest 栈 8192→6144、mbedtls heap 16384→14336、
  malloc arena 26624→25600、系统堆 4096→0。cpu2 —— 大 rodata→RAM 段 53,732 B（ROM 392→352，
  加 sm4 后 364；1.1.3 移出 sm4_hw/cipher 后 348）、main 栈 10240→2048、`mbedtls_hw` `CONFIG_CRYPTO=n`。
- **acceptance #2 修复**：RTC 归属（PMU RTC 归 cpu1，cpu2 `mbox_controller` 不开 `&rtc`，
  避免 cpu2 RTC ISR 抢清 IRQ16）、otbn 结构（**对称注册** `#else ztest_test_skip`，SKIP 计入
  组结论；`otbn_deleg` peer/safe 进 run all、SKIP 使组判 INCOMPLETE 0 FAIL；s12 于 并回 `otbn_slot`）、结果面传输（`mbox_set_enabled` 只调一次 + 重试 200×2ms）。
  详见 [COVERAGE.md](COVERAGE.md) §3。
- **仍存缺口**：cpu2 mbedtls `cipher` **29 例暂缓**——ROM 下限约 76K，prot `ram_ro` 376K
  放不下；恢复条件见 [COVERAGE.md](COVERAGE.md) §5.2（功能核心，需用户确认）。
- **压缩纪律**：判据不变或更严；只动本轮并入项自身，既有已验覆盖不删（详见
  [CLAUDE.md](CLAUDE.md) §2、[ITERATION.md](ITERATION.md) §3、[COVERAGE.md](COVERAGE.md) §4）。

---

## 3. 内存 / flash 布局（本板实测）

### 3.1 cpu1

| 资源 | 值 | 依据 |
|---|---|---|
| 执行区（XIP） | flash `0x08010000`..`0x08100000`（`a_sec_image_partition` 0x10000+0xF0000 = 960 KB）；XIP 入口 `0x08010100` | `cpu1/app.overlay`、`itest_port` |
| RAM | `0x100C0000`..`0x10140000`（`&sram` 512 KB；`&sram_ro` disabled） | `cpu1/app.overlay` |
| test_scratch | flash1 `0x00200000`+`0x00080000`（512 KB） | `cpu1/app.overlay` |
| 烧录地址 | `0x08000000`（`zephyr_flash_bram_xip_*.bin`，合并 header/pad/payload）；本轮 sha256 `afbeff97…`（大小以构建产物为准） | TEST-GUIDE §3 |
| 本轮实测 | ROM **704,256 B** / a_sec 960 KB；RAM **220 / 512 KiB** | 构建 `zephyr.map`（2026-12-22） |

### 3.2 cpu2

| 资源 | 值 | 依据 |
|---|---|---|
| 代码/只读区 `sram_ro` | `0x10000000`+`sram_ro` = **396 KiB**（2026-12-18 由 412 调整） | `cpu2/app.overlay` |
| 数据区 `sram` | `0x10000000+sram_ro`+`sram` = **364 KiB** | `cpu2/app.overlay` |
| 窗口终点 | 止于 SHMEM `0x100BE000`（`768 − sram_ro − 4 − 4`） | `cpu2/app.overlay` |
| 镜像来源 | 从 flash 槽 `0x08100000` 载入 SRAM（不用 flash 分区） | `boot_cpu2()` |
| 烧录地址 | `0x08100000`（**plain bin**，本轮 **476,596 B**，sha256 `110a90f1…`；cpu2 源未变，bin 仅构建 ID 不同） | TEST-GUIDE §3 |
| 本轮实测 | ROM **352 / 396 KiB（88.89%）**；RAM **300 / 364 KiB**；`_image_ram_end=0x100AF000` | 构建 `zephyr.map`（2026-12-18） |

**大 rodata → RAM 段（本轮 ROM 收敛的关键）**：`cpu2/src/cpu2_ram_rodata.ld` 用
`zephyr_linker_sources(ROM_SECTIONS ...)` + `GROUP_LINK_IN(RAM)` 把只读大块放进 RAM 段：
ecp_curves 5.7K + `itest_logic` catalog 21.6K + spif 12.6K + i2cf 10.7K = **53,732 B**；
ROM 由 392→352 KiB；加入 `sm4_hw` 时一度 364/412，1.1.3 把 `sm4_hw`/`cipher` 移出后
回落 **348/412（84.47%）**。`_image_ram_end=0x100AF000`（`PFR_TPM`
`0x100B1000` 下方 4 KiB）。链接加 `-Wl,--no-relax-gp`（`zephyr_link_libraries`，规避 gp 松弛）。

**cpu2 cipher 29 例已于 1.1.3 删除并迁到 cpu1**：历史上加入 `cipher_test.c`（≈77 KiB code +
≈18 KiB 向量 rodata + ≈35 KiB 静态 bss）会 `rodata will not fit in region ROM`，故曾编译期关闭。
1.1.3 按用户决策删除源码/向量，AES 20 例改由 cpu1 `test_mbedtls/cipher` 走硬件 AES ALT、
SM4 9 例由 cpu1 `sm4_hw` 覆盖；cpu2 最终形态 = `mbedtls_hw` 套件 `hash_hw`(7)。以下历史记录保留备查：
并入（恢复条件见 [COVERAGE.md](COVERAGE.md) §5.2）。

> **prot 包络下的关键推论**：prot cpu2 是 **896 KiB sram 窗口**（`memory@10000000`
> `DT_SIZE_K(896)`；`PFR_TPM` 52K@0x100E7000，SHMEM 0x100FC000、MBOX 0x100FD000），实测段
> 切分约 **rodata 376 / rw 384**。cpu2 `cipher` 需约 **420K** 代码/rodata，**超 prot 代码区
> 约 44K**——能否纳入**不是 RAM 缓冲压缩能解决的**，取决于是否**裁 cipher 代码/向量**
> （**功能核心，需用户确认**）。本板 PFR_TPM/SHMEM/MBOX 地址见 §2.3/§4（与 prot 不同）。

> `test_scratch` 必须在 `0x200000`：`0x80000` 一带已被 cpu1 XIP 镜像尾部占用；
> 512 KB 同时满足 `flash_test` 的 `fa_size >= 512 KB` 断言。

---

## 4. SHMEM / MBOX / IOPMP 窗口（两核契约）

| 窗口 | 地址 | 大小 | 归属/用途 |
|---|---|---|---|
| SHMEM | `0x100BE000` | 4 KB | 两核 `struct itest_peer_shm`（READY/心跳/配对身份）；**两核逐字相同** |
| MBOX | `0x100BF000` | 4 KB | 控制面/结果面 MBOX 通道；`ITEST_CTRL_CHANNEL_INDEX` 两核成对 |

> 本轮 cpu2 `_image_ram_end=0x100AF000`（`PFR_TPM` `0x100B1000` 下方 4 KiB）；SHMEM/MBOX
> 地址不变（本板）。两者与 prot 不同（prot `0x100FC000`/`0x100FD000`），见 §8。

**MBOX 消费者枚举**（两核一致；板级占 0..4）：`5`=rlog / `6`=perf_ch5 / `7`=perf_ch6 /
`8`=perf_ch9 / `9`=mode_ch（框架控制通道 `ITEST_CTRL_CHANNEL_INDEX=9`，深度 1 停等协议）。
新增/重排即静默串道（见 [FRAMEWORK.md](FRAMEWORK.md) §2.1、[PORTING.md](PORTING.md) §6）。

> ⚠️ **上表是本板地址**；**prot 的 SHMEM/MBOX 在 `0x100FC000` / `0x100FD000`**（见 §8）。
> 移植到 prot 时 `peer_shm_addr`、平台 mbox 子节点与 `ctrl_channel_index` 必须按 prot
> overlay 同步改，否则静默串道/失联。

> **控制通道 B1（已修）**：`itest_peer_ctrl_init()` 必须显式
> `mbox_set_enabled(ch9)`；否则本板 boot 后控制通道 `-ENOSPC`、peer 组全 `hello=-116`，
> 只能断电（清 SRAM 残留）恢复。修复后 cpu1 取到 `peer inventory`（当时 265；构建定稿 **265** case(s)）。

**IOPMP**（`CONFIG_IOPMP_LINKEDSEMI=y`，由 SoC 驱动启动时按 DT 编程）：
- `iopmp1/3/4/5`（peer 口：CPU/DMAC/ETH/USB）：拒绝 cpu1 SRAM `0x100C0000`+512K，
  其余放行。
- `iopmp2`（APP_CPUS，8 槽硬上限）：放行 `calc_sha_trng 0x40002800`+22K（覆盖 SHA256/
  TRNG/SHA512）、`sec_cpu_intr`、`calc_aes 0x40029000`+2K、`i2c1 0x400A0000`+4K、
  `qspi1 0x40000000`+4K；拒绝 `per1 0x40000000`+256K、`per2 0x400A0000`+32K；
  其余放行。规则从前往后优先。
- cpu2 启动后 IOPMP 策略锁定，不允许再改寄存器（寄存器级 `iopmp` 组已移除）；cpu2 主动触发越权的只读探针 `iopmp_probe` 保留为 manual（会复位 cpu2，不进 `run all`）。

---

## 5. DMA 通道归属（最容易复现冲突的一栏）

| 控制器 | 通道 | 消费者 | DT 证据 |
|---|---|---|---|
| dmac1（`0x40041000`，IRQ 34） | ch0 | `spif1` `spif@40070000` | `dmas=<&dmac1 0 0xae>` |
| dmac1 | ch1 | `spif2` `spif@40072000` | `dmas=<&dmac1 1 0xaf>` |
| dmac2（`0x40042000`，IRQ 35） | ch0 | `spif3` `spif@40074000` | `dmas=<&dmac2 0 0xb0>` |
| dmac2 | ch1 | `spif4` `spif@40076000` | `dmas=<&dmac2 1 0xb1>` |
| dmac2 | ch6 | `spi4` / `spi3` | `dmas=<&dmac2 6 0xa5>,<&dmac2 6 0xa6>` 等 |
| dmac2 | ch7 | SHA256 硬件 ALT 长报文（驱动内部约定，非 DT） | 驱动 Kconfig |

- **归属**：`dmac1`/`dmac2` 归 **cpu2**（`dma`/`spi_spif`/`pwm` 在 cpu2）；cpu1 侧
  `test_mbedtls`/`test_otbn_selftest` 的 overlay 把 `&dmac2` 置 `disabled`，两核不得
  同时使能同一 DMAC 中断。
- `test_dma` 固定用 dmac1 ch0、多通道 ch0/ch1、dmac2 ch0；setup 无条件回收
  dmac1/dmac2 ch0/ch1（修 spif cyclic DMA 泄漏，`KNOWN_ISSUES #201`）；**不能换
  ch2/ch3**（会让 LLI 链用例失败）。
- 规则：**同一控制器同一通道只能有一个使用方**；复用必须在 setup 回收或 teardown 释放。
  新增/搬移用 DMA 的测试前先查本表。

---

## 6. IRQ / 时钟归属

| 资源 | 归属/状态 | 证据 |
|---|---|---|
| SHA256 `0x40002800` | cpu2 okay，IRQ `0x33`(51) | 快照 `cpu2/summary.txt` |
| SM4 `0x40029400` | cpu2 okay，IRQ `0x34`(52) | 同上 |
| SHA512 `0x40005000` | cpu2 okay，IRQ `0x50`(80) | 同上 |
| AES256 | 两核均 disabled（无测试使用） | 同上 |
| OTBN | cpu1 唯一使用者；cpu2 DT disabled | OTBN 分配记录 |
| trng1 | cpu1 okay；cpu2 disabled（同一 DWTRNG 由 cpu1 独占） | 快照/overlay |
| crypto 时钟/复位 | `SEC_SYSC_CPU` 归 cpu1；cpu1 `soc.c` 调 `ls_crypto_clock_prepare()` | 实现说明 |
| **PMU RTC（IRQ16）** | **cpu1 独占**（cpu1 的 `rtc_ls` 与 `mbox` target 同核共用）；cpu2 `test_mbox_controller` **不开 `&rtc`** | cpu2 的 RTC ISR（`alarm_cb=NULL`）会抢清 IRQ16（acceptance #2 修复） |
| cpu2 crypto 驱动 | 必须 `*_LINKEDSEMI_NO_CLOCK_RESET=y`，不得写 CCTL/RCTL | `mbedtls_hw`/`crypto_api` conf |

**IRQ 重复注册**：mbedtls `*_HARDWARE_ALT` 与 `*_LINKEDSEMI_*` 驱动操作同一引擎，同核
同时开会重复注册同一 IRQ（实测 SHA512 IRQ 80）。合并镜像取舍：cpu1 mbedtls 走 OTBN ALT、
calc 节点 disabled；cpu2 走 mbedtls 硬件 ALT（`mbedtls_hw`），不开 OTBN。

---

## 7. DTS / overlay 文件清单与「实际生效布局从哪核」

**平台层（不是测试包）**
- `driver_test/cpu1/app.overlay`：cpu1 的 chosen/aliases/分区/引脚/mbox/IOPMP/RAM 放宽。
- `driver_test/cpu2/app.overlay`：cpu2 的 chosen/aliases/sram 切分/mbox/引脚/NOR 节点。
- `driver_test/platform.yaml`：平台常量 + `dtsguard` 受保护节点/属性/地址区间。
- 两核都 `#include "lsqsh_pinctrl_pfr_tpm.dtsi"`。

**包层**：每个 `cpuN/src/test_<id>/overlay/<id>.overlay` 与 `conf/<id>.conf`；包 overlay
只能追加非受保护节点，越界由 `dtsguard` 在构建期拒绝。

**核实际生效布局的命令口径**（不要看 overlay 源码猜，看构建产物）：

```bash
# 最终生效 DT（含所有 overlay 合并结果）：
<build>/<cpu>/zephyr/zephyr.dts
# 链接 map（RAM/ROM 段与符号地址）：
<build>/<cpu>/zephyr/zephyr.map
# 权威用例表（计数）：
<build>/<cpu>/itest_gen/driver_test/<cpu>/registration.json
```

**快照目录与重生成**：编译产物快照在
[`docs/snapshots/resource-snapshot-2026-11-18/`](docs/snapshots/resource-snapshot-2026-11-18/)
（每核 `zephyr.dts` / `config.txt` / `zephyr.map.gz` / `table.json` / `registration.json` /
`summary.txt` + `inventory.md`）。重生成：

```bash
python scripts/itest/snapshot_resources.py \
    --app-root apps/itest/driver_test \
    --out apps/itest/docs/snapshots/resource-snapshot-<日期>
```

> 判据以快照 `summary.txt` + `registration.json` 为准，不用 `suite.yaml` 申报值。

---

## 8. 与 prot 侧布局的对照

| 项 | prot 口径 | 本板（810 lsqsh_evb） | 一致性 |
|---|---|---|---|
| SHMEM | `0x100FC000` 4 KB | `0x100BE000` 4 KB | ❌ **地址不同**；移植须改 `peer_shm_addr`（见 §4） |
| MBOX | `0x100FD000` 4 KB | `0x100BF000` 4 KB | ❌ 地址不同；移植须重排 mbox 子节点与 `ctrl_channel_index` |
| cpu2 RAM | RAM 执行；sram 窗口 **896 KiB**（`memory@10000000` `DT_SIZE_K(896)`），实测约 rodata **376** / rw **384**；`PFR_TPM` 52K@0x100E7000 | RAM 执行；`sram_ro` 396 + `sram` 364（760 KiB）；`PFR_TPM` ~48K@0x100B1000 | ⚠️ 同类切分不同分配；目标对齐 prot 376/384；cipher ~420K 超 prot 代码区 ~44K（§3.2） |
| cpu1 执行 | XIP（`flash_xip_partition`@0x08010100/0x9E000），RAM **248 KiB**（`memory@10102000`+0x3E000） | XIP（a_sec 960K），`sram` 512 KB；本轮 RAM 220/512 | ⚠️ 本板放宽，移植按 248 KiB 收（220 对 248 余 28 KiB） |
| flash a_sec | 960 KB | 960 KB（`0x10000..0x100000`） | ✅ |
| test_scratch | `0x200000` | `0x200000` +512K | ✅ |
| cpu1 烧录 | `0x08000000`（bram_xip） | 同 | ✅ |
| cpu2 烧录 | `0x08100000` | 同 | ✅ |

> **移植到 prot 时的关键**（以 `ls1028_evb` overlay 为准）：cpu1 RAM 按 prot **248 KiB**
> （板级 `0x3E000`）重建，勿沿用本板 512 KB；cpu2 对齐 prot **rodata 376 / rw 384**
> （在 896 KiB 窗口内，非本板 396/364）；**SHMEM/MBOX 地址与通道也要改**（prot
> `0x100FC000`/`0x100FD000`，本板 `0x100BE000`/`0x100BF000`）；cpu2 `mbedtls_hw` cipher
> 需先解决代码区超限（§3.2）。详见 [PORTING.md](PORTING.md) §4 与
> [framework/docs/PORTING-GUIDE.md](framework/docs/PORTING-GUIDE.md) §7。
