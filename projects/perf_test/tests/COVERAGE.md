# perf_test 测试覆盖矩阵

工程定位：**性能吞吐单工程**，按引擎把测量分到两颗核上：

| 核 | 引擎 / 外设 | 内容 |
|---|---|---|
| cpu1 | **OTBN** + **TRNG** | mbedtls OTBN ALT（SHA256/SHA512/SM3，含对齐/非对齐；ECDSA/SM2 genkey/sign/verify）+ 本地 RSA 模幂；TRNG0/TRNG1（OTBN 依赖 TRNG） |
| cpu2 | **硬件加密引擎** + **DMA** + **Flash** | AES/SM4、硬件 SHA256/SHA512/SM3（含对齐/非对齐）、dmac1 mem2mem、qspi1/qspi2/spif3 NOR |

**输出**：两核各自打印自己的 ztest 原生流（cpu1 UART1 = TGT，cpu2 UART5 = CTRL）；
MBOX 中继/代理组已删除，测试数据不再经 `perf_ch9` 中继。

**判定**：两核各自 `ZT_BOOT` + 至少 1 项 + 全部项 PASS + `PROJECT EXECUTION
SUCCESSFUL`。**速率不设硬门限**；各套件的 `zassert` 守住功能通路（返回值 / 数据比对）。

- 板级：`lsqsh_evb@2os`（cpu1 / cpu2）
- 外部接线：**无**（TRNG/crypto/DMA 片内；SPI NOR 走板载 spif3→spi4→flash4_0 通路）

## cpu1（11 项）

OTBN 加密（mbedtls OTBN ALT，1/4/16/32 KB，含对齐/非对齐 digest 比对）：

| 测试项 | 说明 |
|---|---|
| `sha256_otbn` / `sha256_otbn_unaligned` | mbedtls SHA256（OTBN），对齐 / `+1` 非对齐 |
| `sha512_otbn` / `sha512_otbn_unaligned` | mbedtls SHA512（OTBN），对齐 / `+1` 非对齐 |
| `sm3_otbn` / `sm3_otbn_unaligned` | mbedtls SM3（OTBN），对齐 / `+1` 非对齐 |
| `rsa2048_modexp` | `mbedtls_ls_otbn_rsa_modexp`（本地 OTBN 后端，**不走 delegation**），ops/s |

OTBN ECDSA/SM2 硬件路径（mbedtls ECDSA OTBN ALT；固定 d/e/k/Q/r/s，先断言 Q、r‖s、
verify 一致再计时；genkey/sign/verify 各一行 PERF）：

| 测试项 | 说明 |
|---|---|
| `otbn_ecdsa_p256` | `mbedtls_ecdsa_genkey/sign/verify`，P-256 |
| `otbn_sm2` | `mbedtls_ecdsa_genkey/sign/verify`，SM2 |

TRNG（OTBN 的随机器依赖这两个熵源）：

| 测试项 | 说明 |
|---|---|
| `trng0_throughput` | `entropy_get_entropy(trng0)`，4 KB |
| `trng1_throughput` | `entropy_get_entropy(trng1)`，32 KB 分 8 KB 片 |

## cpu2（31 项）

### 硬件加密（11 项）

AES/SM4 走硬件 cipher ALT，SHA/SM3 走硬件 hash ALT；hashes 每算法 1/4/16/32 KB，
非对齐项用 `perf_buf + 1` 并与对齐 digest 比对（既测速率也防"快但结果错"）。

| 测试项 | 说明 |
|---|---|
| `aes128_ecb` / `aes128_cbc` / `aes128_ctr` | AES-128，1/4/16/32 KB |
| `aes128_ctr_wrap` | AES-128-CTR，计数器从低 32 位字 `0xFFFFFFF0` 起（每种长度都跨回绕，压 2026-11-19 重写的两段分片）；速率应与 `aes128_ctr` 持平 |
| `sm4_ecb` / `sm4_ctr` | SM4，1/4/16/32 KB |
| `sha256` / `sha256_unaligned` | 硬件 SHA256，对齐 / `+1` |
| `sha512` / `sha512_unaligned` | 硬件 SHA512，对齐 / `+1` |
| `sm3` / `sm3_unaligned` | 硬件 SM3，对齐 / `+1` |

### DMA（1 项）

| 测试项 | 说明 |
|---|---|
| `mem2mem` | dmac1 mem→mem，**1 KB 块**；总量 1/4/16 KB，报告总字节速率 |

`dmac1` 单块上限 `ctlh-block-ts-mask = 0x7ff`（≤2047 B），故按块累计。

### Flash（19 项）

- `flash1`：qspi1 内置 boot flash 的 `rwfs` 分区（128 KB，破坏性；2os 从 RAM 运行）
- `flash2`：qspi2 板载 NOR，偏移 `0x20000` 起
- `flash4_0`：spif3(master) → spi4(DW-SPI) → 板载 NOR，偏移 `0x200000` 起

基础三挡位（6 项）：

| 测试项 | 路径 | 维度 | 功能断言 |
|---|---|---|---|
| `flash1_read` / `flash1_write` / `flash1_erase` | qspi1 rwfs | 32 KB | flash_area_read/write/erase == 0 |
| `flash2_read` / `flash2_write` / `flash2_erase` | qspi2 NOR | 32 KB | flash_read/write/erase == 0 |

多挡位 / 对齐扫描（13 项）：

| 测试项 | 路径 | 维度 | 功能断言 |
|---|---|---|---|
| `flash1_read_sweep` | qspi1 rwfs | 1/4/16/32 KB 每次 | 每次读 ret==0，回读逐字节比对 |
| `flash1_write_page` | qspi1 rwfs | 256 B 页 ×16（4 KB） | 写入后读回逐字节比对 |
| `flash1_erase_sector` | qspi1 rwfs | 4 KB 扇区 | ret==0 |
| `flash2_read_aligned_sweep` | qspi2/flash2 | 1/4/16/32 KB | 缓冲 `perf_buf`（32 B 对齐） |
| `flash2_read_unaligned_sweep` | qspi2/flash2 | 1/4/16/32 KB | 缓冲 `perf_buf + 1`，走 qspi_ls `dat_offset` 首字路径 |
| `flash2_write_aligned_page` | qspi2/flash2 | 256 B 页 ×16 | 写入后读回逐字节比对 |
| `flash2_write_unaligned_page` | qspi2/flash2 | 256 B 页 ×16 | 源缓冲 `perf_buf + 1`，并校验读回 |
| `flash2_erase_sector` | qspi2/flash2 | 4 KB 扇区 | ret==0 |
| `spif_read_aligned_sweep` | spif3→spi4→flash4_0 | 1/4/16/32 KB | 缓冲 `perf_buf` |
| `spif_read_unaligned_sweep` | 同上 | 1/4/16/32 KB | 缓冲 `perf_buf + 8`（DW-SPI 要求 ≥4 B 对齐） |
| `spif_write_aligned_page` | 同上 | 256 B 页 ×16 | 写入后读回逐字节比对 |
| `spif_write_unaligned_page` | 同上 | 256 B 页 ×16 | 源缓冲 `perf_buf + 8`，并校验读回 |
| `spif_erase_sector` | 同上 | 4 KB 扇区 | ret==0 |

**读写口径**：读测量每次循环到约 256 KB 总量，再除以调用次数，因此 `PERF` 行的
`bytes=` 是**单次操作大小**，`us=` 是**单次平均耗时**。写测量先擦 4 KB，再计
16 次 256 B page program 的总时间，`bytes=4096`；擦除按 4 KB 扇区计一次。

**对齐语义**：均指**数据缓冲区地址**，flash 地址本身保持页/扇区对齐。qspi_ls 的
非对齐路径是 `stg_cfg_set_dat()` 的 `dat_offset = buf & 0x3`，故 qspi 用 `+1`；
DW-SPI 写路径用 `+1` 会写坏 cache line 边界，故 SPI 用 `+8`。

## 判定与限制

- 两核测试项**结构上不同名**（被测引擎不同），判定按"各核自身全部 PASS"。
- 吞吐数值与执行位置有关；本工程用标准 2os（cpu1 代码在 RAM）。
- 不编入 GPIO toggle：`gpio_toggle.c` 的启动 `LOG_INF` 会行内切开 `PERF` 行。
- **dmac2 争用**：cpu2 的 spif3 走 dmac2，硬件 SHA ALT 也使用 dmac2；两类测量
  位于不同 ztest 项，串行执行，不会重叠。
- **OTBN 依赖 TRNG**：cpu1 的 OTBN 路径需要 EDN/TRNG，故 TRNG 两项与 OTBN 同核。
- **MBOX 组已删除**：`roundtrip`、`peer_alive`、`proxy_erase/read/write` 随
  `perf_ch5..ch9` 通道一并移除；flash 迁到 cpu2 后 proxy 通路不再成立。
- **`trng1_throughput` 有过静默永久阻塞（2026-11-13 实测）**：无断言、无 FATAL，
  240 s 后 `TIMEOUT suite 'perf_trng'`；形态与判据见 `KNOWN_ISSUES` **#191**。
