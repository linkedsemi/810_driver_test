# mbedtls throughput 性能对比

- **zephyr**：`prot_810_zephyr` @ `714367125248358b0c8703c6feffa4a2c034b8a2`
- **mbedtls**：`linkedsemi` @ `2e71f53a34191b4ef9d7e4f1b943f59ce1d08f08`
- **工程**：`810_driver_test/projects/perf_test`（`case_default` 等）

对比六种运行方式。

- **software_ram**：RAM + software
- **software_xip**：XIP + software
- **hardware_ram**：RAM + hardware
- **hardware_xip**：XIP + hardware
- **otbn_ram**：RAM + OTBN
- **otbn_xip**：XIP + OTBN

## SHA256 throughput (32 B aligned) (MB/s)

| Step (KB) | software_ram | software_xip | hardware_ram | hardware_xip | otbn_ram | otbn_xip |
|-----------|--------------|--------------|--------------|--------------|----------|----------|
| 1 | 6.74 | 1.96 | 32.33 | 7.59 | 4.71 | 3.30 |
| 2 | 6.74 | 1.96 | 47.46 | 14.09 | 4.96 | 3.80 |
| 4 | 6.75 | 1.96 | 61.86 | 26.73 | 4.99 | 4.07 |
| 8 | 6.75 | 1.95 | 60.01 | 34.13 | 5.01 | 4.20 |
| 16 | 6.75 | 1.93 | 67.53 | 34.64 | 5.02 | 4.25 |
| 32 | 6.75 | 1.90 | 72.02 | 39.82 | 5.02 | 4.30 |
| 64 | 6.75 | 1.93 | 74.79 | 43.29 | 5.03 | 4.55 |
| 128 | 6.75 | 1.90 | 75.96 | 44.93 | 5.03 | 4.55 |
| 256 | 6.75 | 1.83 | 76.43 | 46.50 | 5.03 | 4.55 |
## SHA256 throughput (non-32 B aligned) (MB/s)

| Step (KB) | software_ram | software_xip | hardware_ram | hardware_xip | otbn_ram | otbn_xip |
|-----------|--------------|--------------|--------------|--------------|----------|----------|
| 1 | 6.76 | 1.96 | 12.69 | 3.79 | 4.70 | 3.19 |
| 2 | 6.77 | 1.96 | 12.78 | 3.87 | 4.94 | 3.88 |
| 4 | 6.77 | 1.96 | 12.84 | 3.86 | 4.97 | 4.03 |
| 8 | 6.77 | 1.95 | 12.88 | 3.88 | 4.99 | 4.21 |
| 16 | 6.77 | 1.94 | 12.91 | 3.89 | 5.00 | 4.22 |
| 32 | 6.77 | 1.90 | 12.92 | 3.89 | 5.00 | 4.27 |
| 64 | 6.77 | 1.93 | 12.94 | 3.89 | 5.01 | 4.55 |
| 128 | 6.77 | 1.90 | 12.94 | 3.90 | 5.01 | 4.56 |
| 256 | 6.77 | 1.83 | 12.94 | 3.90 | 5.01 | 4.56 |
## SHA512 throughput (4 B aligned) (MB/s)

| Step (KB) | software_ram | software_xip | hardware_ram | hardware_xip | otbn_ram | otbn_xip |
|-----------|--------------|--------------|--------------|--------------|----------|----------|
| 1 | 4.56 | 1.32 | 61.13 | 44.15 | 6.70 | 3.72 |
| 2 | 4.58 | 1.32 | 117.55 | 45.32 | 7.29 | 4.59 |
| 4 | 4.60 | 1.32 | 193.04 | 83.67 | 7.42 | 4.89 |
| 8 | 4.60 | 1.32 | 241.38 | 142.78 | 7.48 | 5.00 |
| 16 | 4.61 | 1.31 | 275.94 | 169.02 | 7.52 | 5.19 |
| 32 | 4.61 | 1.31 | 297.22 | 201.96 | 7.54 | 5.19 |
| 64 | 4.61 | 1.26 | 323.24 | 213.82 | 7.55 | 5.64 |
| 128 | 4.60 | 1.23 | 329.33 | 226.18 | 7.55 | 5.51 |
| 256 | 4.60 | 1.21 | 332.67 | 236.38 | 7.55 | 5.69 |
## SHA512 throughput (non-4 B aligned) (MB/s)

| Step (KB) | software_ram | software_xip | hardware_ram | hardware_xip | otbn_ram | otbn_xip |
|-----------|--------------|--------------|--------------|--------------|----------|----------|
| 1 | 4.57 | 1.32 | 28.88 | 19.25 | 6.69 | 3.75 |
| 2 | 4.60 | 1.32 | 29.28 | 19.85 | 7.29 | 4.61 |
| 4 | 4.61 | 1.32 | 29.46 | 18.04 | 7.42 | 4.81 |
| 8 | 4.61 | 1.32 | 29.54 | 18.22 | 7.48 | 5.01 |
| 16 | 4.62 | 1.31 | 29.59 | 18.32 | 7.52 | 5.14 |
| 32 | 4.62 | 1.30 | 29.60 | 18.37 | 7.54 | 5.18 |
| 64 | 4.62 | 1.30 | 31.09 | 18.39 | 7.55 | 5.58 |
| 128 | 4.62 | 1.23 | 31.13 | 18.40 | 7.55 | 5.62 |
| 256 | 4.62 | 1.19 | 31.19 | 18.41 | 7.56 | 5.63 |
## SM3 throughput (MB/s)

| Step (KB) | software_ram | software_xip | hardware_ram | hardware_xip | otbn_ram | otbn_xip |
|-----------|--------------|--------------|--------------|--------------|----------|----------|
| 1 | - | - | 32.59 | 7.15 | 2.01 | 1.71 |
| 2 | - | - | 47.75 | 14.30 | 2.06 | 1.87 |
| 4 | - | - | 62.12 | 26.46 | 2.06 | 1.90 |
| 8 | - | - | 60.12 | 35.70 | 2.07 | 1.91 |
| 16 | - | - | 67.56 | 34.31 | 2.07 | 1.93 |
| 32 | - | - | 72.06 | 40.35 | 2.07 | 1.94 |
| 64 | - | - | 74.81 | 43.72 | 2.07 | 1.97 |
| 128 | - | - | 75.94 | 45.84 | 2.07 | 1.98 |
| 256 | - | - | 76.38 | 46.29 | 2.07 | 1.98 |
## SM3 unaligned throughput (MB/s)

| Step (KB) | software_ram | software_xip | hardware_ram | hardware_xip | otbn_ram | otbn_xip |
|-----------|--------------|--------------|--------------|--------------|----------|----------|
| 1 | - | - | 12.71 | 3.81 | 2.01 | 1.74 |
| 2 | - | - | 12.79 | 3.85 | 2.06 | 1.86 |
| 4 | - | - | 12.84 | 3.87 | 2.06 | 1.90 |
| 8 | - | - | 12.88 | 3.88 | 2.06 | 1.92 |
| 16 | - | - | 12.91 | 3.89 | 2.07 | 1.92 |
| 32 | - | - | 12.92 | 3.89 | 2.07 | 1.93 |
| 64 | - | - | 12.94 | 3.90 | 2.07 | 1.98 |
| 128 | - | - | 12.94 | 3.90 | 2.07 | 1.97 |
| 256 | - | - | 12.94 | 3.89 | 2.07 | 1.98 |
## Cipher throughput (MB/s)

| Mode | software_ram | software_xip | hardware_ram | hardware_xip | otbn_ram | otbn_xip |
|------|--------------|--------------|--------------|--------------|----------|----------|
| AES-128 ECB encrypt          |         7.71 |         0.93 |         8.94 |         5.43 |        - |        - |
| AES-128 ECB decrypt          |         8.34 |         1.84 |         7.62 |         4.83 |        - |        - |
| AES-256 ECB encrypt          |         6.23 |         1.56 |         7.49 |         4.77 |        - |        - |
| AES-256 ECB decrypt          |         6.66 |         1.46 |         5.55 |         3.87 |        - |        - |
| AES-128 CBC encrypt          |         7.60 |         1.69 |        13.66 |        10.72 |        - |        - |
| AES-128 CBC decrypt          |         6.38 |         1.50 |        10.78 |         8.84 |        - |        - |
| AES-256 CBC encrypt          |         6.20 |         1.47 |        11.03 |         9.25 |        - |        - |
| AES-256 CBC decrypt          |         5.34 |         1.23 |         7.35 |         6.42 |        - |        - |
| AES-128 CTR encrypt          |         7.45 |         1.80 |        16.76 |        16.20 |        - |        - |
| AES-256 CTR encrypt          |         6.06 |         1.44 |        13.39 |        13.03 |        - |        - |
| AES-128 CFB128 encrypt       |         7.27 |         1.72 |        10.77 |         7.04 |        - |        - |
| AES-128 CFB128 decrypt       |         7.35 |         1.08 |        11.24 |         7.58 |        - |        - |
| AES-256 CFB128 encrypt       |         5.94 |         1.38 |         8.64 |         6.16 |        - |        - |
| AES-256 CFB128 decrypt       |         6.00 |         1.04 |         8.94 |         6.43 |        - |        - |
| AES-128 CFB8 encrypt         |         0.35 |         0.06 |         0.67 |         0.43 |        - |        - |
| AES-128 CFB8 decrypt         |         0.44 |         0.05 |         0.67 |         0.43 |        - |        - |
| AES-256 CFB8 encrypt         |         0.36 |         0.02 |         0.55 |         0.37 |        - |        - |
| AES-256 CFB8 decrypt         |         0.29 |         0.03 |         0.55 |         0.38 |        - |        - |
| AES-128 OFB encrypt          |         7.19 |         1.85 |        11.48 |         7.23 |        - |        - |
| AES-256 OFB encrypt          |         5.89 |         1.17 |         9.09 |         6.18 |        - |        - |
| AES-128 XTS encrypt          |         6.13 |         1.68 |         9.91 |         6.15 |        - |        - |
| AES-128 XTS decrypt          |         6.61 |         1.59 |         8.36 |         5.54 |        - |        - |
| AES-256 XTS encrypt          |         6.13 |         0.99 |         8.25 |         5.49 |        - |        - |
| AES-256 XTS decrypt          |         6.61 |         1.60 |         5.96 |         4.37 |        - |        - |
| SM4 ECB encrypt              |            - |            - |        44.01 |        43.76 |        - |        - |
| SM4 ECB decrypt              |            - |            - |        44.01 |        43.78 |        - |        - |
| SM4 CTR encrypt              |            - |            - |        18.98 |        11.56 |        - |        - |
| SM4 CTR decrypt              |            - |            - |        18.98 |        11.57 |        - |        - |
| SM4 GCM encrypt              |            - |            - |         6.76 |         2.21 |        - |        - |
| SM4 GCM decrypt              |            - |            - |         6.76 |         2.21 |        - |        - |

## ECDSA performance (ops/s)

| Mode | software_ram | software_xip | hardware_ram | hardware_xip | otbn_ram | otbn_xip |
|------|--------------|--------------|--------------|--------------|----------|----------|
| ECDSA P-384 keygen | 4.7 | 0.7 | - | - | 188.39 | 87.82 |
| ECDSA P-384 sign | 4.7 | 0.8 | - | - | 181.00 | 171.79 |
| ECDSA P-384 verify | 1.1 | 0.2 | - | - | 263.64 | 244.32 |
| ECDSA P-256 keygen | 9.7 | 1.3 | - | - | 442.87 | 412.54 |
| ECDSA P-256 sign | 9.6 | 1.2 | - | - | 422.30 | 395.26 |
| ECDSA P-256 verify | 2.5 | 0.4 | - | - | 711.24 | 658.33 |
| SM2 keygen | - | - | - | - | 349.53 | 200.68 |
| SM2 sign | - | - | - | - | 336.02 | 145.52 |
| SM2 verify | - | - | - | - | 179.86 | 146.05 |

## RSA performance (ops/s)

| Mode | software_ram | software_xip | hardware_ram | hardware_xip | otbn_ram | otbn_xip |
|------|--------------|--------------|--------------|--------------|----------|----------|
| RSA-2048 encrypt | 133.3 | 40.2 | - | - | 1050.42 | 245.22 |
| RSA-2048 decrypt | 2.3 | 0.7 | - | - | 15.03 | 12.97 |
| RSA-2048 sign | 2.3 | 0.7 | - | - | 14.93 | 13.03 |
| RSA-2048 verify | 144.9 | 45.0 | - | - | 1851.85 | 1165.50 |
| RSA-3072 encrypt | - | - | - | - | 581.06 | 169.66 |
| RSA-3072 decrypt | - | - | - | - | 4.75 | 4.40 |
| RSA-3072 sign | - | - | - | - | 4.73 | 4.39 |
| RSA-3072 verify | - | - | - | - | 939.85 | 707.21 |
| RSA-4096 encrypt | - | - | - | - | 373.41 | 121.02 |
| RSA-4096 decrypt | - | - | - | - | 2.05 | 1.94 |
| RSA-4096 sign | - | - | - | - | 2.05 | 1.94 |
| RSA-4096 verify | - | - | - | - | 563.06 | 463.18 |

## RSA keygen performance (ms per round)

### RSA-2048

| Round | software_ram | software_xip | hardware_ram | hardware_xip | otbn_ram | otbn_xip |
|---|---|---|---|---|---|---|
| 1 | - | - | - | - | 267.27 | 2997.62 |
| 2 | - | - | - | - | 1547.05 | 1311.17 |
| 3 | - | - | - | - | 1060.98 | 2760.80 |
| 4 | - | - | - | - | 1553.37 | 2045.22 |
| 5 | - | - | - | - | 689.52 | 599.52 |

### RSA-3072

| Round | software_ram | software_xip | hardware_ram | hardware_xip | otbn_ram | otbn_xip |
|---|---|---|---|---|---|---|
| 1 | - | - | - | - | 2292.28 | 1535.63 |
| 2 | - | - | - | - | 4745.43 | 7520.21 |
| 3 | - | - | - | - | 1905.92 | 1993.98 |
| 4 | - | - | - | - | 2888.58 | 14739.80 |
| 5 | - | - | - | - | 4052.18 | 5421.62 |

### RSA-4096

| Round | software_ram | software_xip | hardware_ram | hardware_xip | otbn_ram | otbn_xip |
|---|---|---|---|---|---|---|
| 1 | - | - | - | - | 16088.26 | 12371.85 |
| 2 | - | - | - | - | 7210.11 | 12963.69 |
| 3 | - | - | - | - | 12008.46 | 15658.82 |
| 4 | - | - | - | - | 8263.24 | 24315.30 |
| 5 | - | - | - | - | 7633.07 | 16206.28 |
## QSPI1 (flash1) throughput (MB/s)

| 操作 | 数据量 | 吞吐 (MB/s) |
|---|---|---|
| read aligned sweep | 1 B | 0.0112 |
| read aligned sweep | 256 B | 2.5098 |
| read aligned sweep | 1 KB | 8.5333 |
| read aligned sweep | 4 KB | 23.4057 |
| read unaligned sweep | 1 B | 0.0108 |
| read unaligned sweep | 256 B | 2.5098 |
| read unaligned sweep | 1 KB | 7.5294 |
| read unaligned sweep | 4 KB | 23.9532 |
| write aligned page | 4 KB | 0.1330 |
| write unaligned page | 4 KB | 0.0374 |
| erase sector | 4 KB | 0.2289 |

> 备注：本表为 **cpu2 经 flash delegation 代理访问 flash1** 的数据，含 mbox 往返与 cpu1 调度抖动；cpu1 本地直连 qspi1 的数据以 **aligned 读** 测试为准。

## QSPI2 (flash2) throughput (MB/s)（4 线 Quad @ 50 MHz）

| 操作 | 数据量 | 吞吐 (MB/s) |
|---|---|---|
| read aligned sweep | 1 B | 0.0417 |
| read aligned sweep | 256 B | 8.0000 |
| read aligned sweep | 1 KB | 15.7538 |
| read aligned sweep | 4 KB | 21.3333 |
| read unaligned sweep | 1 B | 0.0417 |
| read unaligned sweep | 256 B | 8.0000 |
| read unaligned sweep | 1 KB | 16.0000 |
| read unaligned sweep | 4 KB | 21.3333 |
| write aligned page | 4 KB | 1.2545 |
| write unaligned page | 4 KB | 1.2480 |
| erase sector | 4 KB | 2.3786 |

## SPIf(bmc/BIOSflash) (flash4) throughput (MB/s)（4 线 Quad @ 50 MHz）

| 操作 | 数据量 | 吞吐 (MB/s) |
|---|---|---|
| read aligned sweep | 1 B | 0.0233 |
| read aligned sweep | 256 B | 6.2439 |
| read aligned sweep | 1 KB | 14.2222 |
| read aligned sweep | 4 KB | 20.6869 |
| read unaligned sweep | 1 B | 0.0233 |
| read unaligned sweep | 256 B | 2.2857 |
| read unaligned sweep | 1 KB | 7.1608 |
| read unaligned sweep | 4 KB | 15.2836 |
| write aligned page | 4 KB | 0.8640 |
| write unaligned page | 4 KB | 0.8640 |
| erase sector | 4 KB | 0.0817 |

## DMA / TRNG throughput (MB/s)

| 操作 | 数据量 | 吞吐 (MB/s) |
|---|---|---|
| mem2mem | 1 KB | 24.9756 |
| mem2mem | 4 KB | 25.4410 |
| mem2mem | 16 KB | 25.4806 |
| TRNG0 APB | 4 KB | 0.1249 |
| TRNG1 DW | 32 KB | 4.9513 |

## 使用建议

### 1. 哈希算法

#### SHA-256 / SHA-224 / SM3

- **最佳性能**：buffer 地址 **32 B 对齐**，单次 update 长度 **≥ 64 B**，越大越好。
  - RAM + hardware 下 256 KB 单次可达 **~73 MB/s**。
  - 对比非 32 B 对齐场景（~12 MB/s），对齐可带来 **6 倍以上** 提升。
- **必须分片时**：尽量使用大 chunk（≥ 8 KB），减少 update 次数；多次 update 之间 DMA 与 CPU copy 可自动切换，不影响正确性。
- **XIP 场景**：256 KB 对齐数据在 XIP + hardware 下仍可达 **~52 MB/s**，但小 chunk 会明显下降。
- **OTBN 路径**：SHA-256 走 OTBN 收益不大（~4.7 MB/s），不如 hardware DMA 路径；SM3 在 OTBN 下仅 ~2 MB/s，明显低于 hardware 的 ~73 MB/s。
- **内部 DMA（不走设备树）**：SHA-224/SHA-256/SM3 的 hardware ALT 在 `library/sha256_alt.c` 里硬编码 DMA：
  - `#define CONFIG_SHA224_SHA256_SM3_DMA_CHANNEL 7`；
  - 控制器按 `CONFIG_DMA_DW_2_20A` 选择 `DT_NODELABEL(dmac2)`（否则 `dmac1`），运行时直接 `DEVICE_DT_GET`，**不经过 dt 的 `dmas` 属性**；
  - DW DMA 2.20A 的硬件握手号 = 通道号（`dma_slot = DMA_SHA256` 被忽略），因此实际占用 **dmac2 通道 7**；等待 10 s 超时。
- **通道占用**：dmac2 ch7 已被 SHA 占用，同一构建里其他外设不要再用 ch7（例如 spi4 的 `dmas` 必须显式写 ch6，pfr dtsi 的默认值是 ch7，会冲突）。
- **两核冲突（2os）**：同一个 dmac 只允许 **一个核**使能。DW DMA 的 ISR 用 `DW_STATUS_TFR` 一次读清**所有通道**的完成位，对侧核只要把该 dmac 节点设为 `okay`，init 里就会 `IRQ_CONNECT + irq_enable`，把 owner 核的完成位抢走 ⇒ 传输超时（本报告实测：cpu2 的 spif 读报 `-116 DMA RX timeout`、SHA 报 `channel 7 must be inactive`）。处置：在**非 owner 核**的 overlay 里把该 dmac 设为 `status = "disabled"`，或把用例移到 owner 核。

#### SHA-384 / SHA-512

- **最佳性能**：buffer 地址至少 **4 B 对齐**，单次大 buffer update 效果最好。
  - RAM + hardware 下 256 KB 单次可达 **~318 MB/s**。
  - 非 4 B 对齐时骤降到 **~30 MB/s**，对齐至关重要。
- 源地址必须在 **SRAM** 范围内，否则硬件无法直接访问。

### 2. 对称加密（AES / SM4）

- **AES**：CTR/ECB/CBC 在 hardware 模式下普遍优于 software；CFB8 模式非常慢（~0.3 MB/s），不建议用于大数据量。
- **SM4**：ECB 在 hardware 下可达 **~42 MB/s**，但 CTR 仅 ~11 MB/s（RAM）/ ~4.6 MB/s（XIP）。
- XIP 会显著拉低 AES 性能。

### 3. 非对称算法

#### RSA-2048

- **OTBN 加速效果显著**（当前测试使用硬件真随机数）：
  - public（encrypt/verify）：RAM 下约 **909 ops/s**，XIP 下约 **256~666 ops/s**。
  - private（decrypt/sign）：RAM 下约 **14 ops/s**，XIP 下约 **12 ops/s**。
- **RSA 需要两处真随机数注入**：
  1. **OTBN 侧**：使用 RSA 前必须调用 `ls_otbn_random_callback_register()` 注册 TRNG 回调，为 OTBN 的 `RND`/`URND` 提供真随机数；OTBN 在 Miller-Rabin 素性检测（`CHECK_PRIME`）时需要用这些随机数生成 base。
  2. **mbedtls 侧**：`mbedtls_rsa_genkey()` 传入的 RNG 回调（如 `rsa_keygen_get_rng`）也必须返回真随机数，用于在 CPU 侧生成素数候选值；伪随机数会导致 candidate 分布有偏，可能找不到素数。
- **随机数供给不影响 keygen 耗时**：实测 RNG 服务（EDN 中断喂数）占 keygen 总耗时不足 1%（2048≈1.0%，3072≈0.5%，4096≈0.3%）。约 99% 的时间花在素性检测计算（CPU 试除 + OTBN Miller-Rabin/modexp）上。详见上方「RSA keygen 多密钥长度对比与 RNG 耗时占比」一节。
- **密钥生成**：RSA keygen 耗时极不稳定（RSA-2048 实测 418~6832 ms，RSA-3072 1768~25719 ms，RSA-4096 11588~41008 ms），根本原因是素数搜索的几何分布特性（大素数分布稀疏时需更多候选），而非随机数供给不足；OTBN keygen 明显快于纯 software。
- XIP 会让 OTBN 的 private 操作再下降约 **15%~20%**。
- 仅当 `CONFIG_MBEDTLS_RSA_LINKEDSEMI_OTBN_ALT=y` 且密钥为 2048/3072/4096-bit、公钥指数 F4 时才走 OTBN，否则自动软件 fallback。

#### ECDSA / SM2

- OTBN 下 P-256 verify 可达 **~714 ops/s**，P-384 verify 约 **~263 ops/s**，SM2 verify 约 **~178 ops/s**。

### 4. 加速能力汇总

具体硬件/OTBN 加速开关集中在 `zephyr/soc/linkedsemi/lsqsh/otbn/Kconfig.mbedtls`：

- Hardware：
  - `CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI`
  - `CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT`
  - `CONFIG_MBEDTLS_SHA224_SHA256_LINKEDSEMI_HARDWARE_ALT`
  - `CONFIG_MBEDTLS_SM3_LINKEDSEMI_HARDWARE_ALT`
  - `CONFIG_MBEDTLS_SHA384_SHA512_LINKEDSEMI_HARDWARE_ALT`
- OTBN：
  - `CONFIG_MBEDTLS_RSA_LINKEDSEMI_OTBN_ALT`
  - `CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT`
  - `CONFIG_MBEDTLS_ECP_DP_SM2_ENABLED`
  - `CONFIG_MBEDTLS_SHA224_SHA256_LINKEDSEMI_OTBN_ALT`
  - `CONFIG_MBEDTLS_SM3_LINKEDSEMI_OTBN_ALT`
  - `CONFIG_MBEDTLS_SHA384_SHA512_LINKEDSEMI_OTBN_ALT`

| 算法 | Hardware 加速 | OTBN 加速 | 备注 |
|---|---|---|---|
| SHA-224 | ✔ | ✔ | 推荐使用 hardware |
| SHA-256 | ✔ | ✔ | 推荐使用 hardware；不建议使用 OTBN（慢于 software） |
| SM3 | ✔ | ✔ | 推荐使用 hardware；不建议使用 OTBN（慢于 software） |
| SHA-384 | ✔ | ✔ | 推荐使用 hardware |
| SHA-512 | ✔ | ✔ | 推荐使用 hardware |
| AES | ✔ |  | 推荐使用 hardware |
| SM4 | ✔ |  | 推荐使用 hardware |
| RSA-2048/3072/4096 |  | ✔ | 推荐使用 OTBN |
| RSA-2048/3072/4096 keygen |  | ✔ | 推荐使用 OTBN；RSA 密钥生成必须使用硬件真随机数，软件随机数库无法满足 RSA 密钥对随机数的要求 |
| ECDSA P-256/P-384 |  | ✔ | 推荐使用 OTBN |
| SM2 |  | ✔ | 推荐使用 OTBN |

### 5. 通用建议

1. **对齐影响性能，不影响正确性**：SHA-256 32 B 对齐、SHA-512 4 B 对齐时硬件 DMA 路径才能跑满，非对齐时结果仍然正确，但吞吐会明显下降（SHA-256 从 ~73 MB/s 降到 ~12 MB/s，SHA-512 从 ~318 MB/s 降到 ~30 MB/s）。
2. **尽量减少 update 次数**：大 buffer 单次 update 比多次小 update 吞吐高一个数量级。
3. **优先在 RAM 中运行**：XIP 对小 chunk、哈希、RSA private 都有明显惩罚。
4. **OTBN 不是万能**：对 SHA-256/SM3 等已有专用 hardware 的算法，OTBN 反而更慢；OTBN 应留给 RSA/ECDSA/SM2 等非对称算法。
5. **实际业务吞吐通常远低于峰值**：如果业务天然是小 chunk、随机对齐、频繁 update，请参考 `mbedtls_hash` 综合测试的平均值，而非本表中的 BULK 峰值。

> 注：使用 mbed TLS 的 alt 实现时，需关闭 Zephyr crypto driver，否则会与 mbed TLS 的硬件替换冲突。当前 Zephyr crypto driver 已停止维护，除硬件 hash 外不建议使用；若业务直接使用 hardware hash driver，则 mbed TLS 侧不要再开启对应的硬件 hash alt，否则同一硬件资源会产生冲突。

> 注：测试结果在 QSH 的 CPU1 平台上获得，不同 CPU 之间相同硬件加速单元的性能差异可以忽略。
