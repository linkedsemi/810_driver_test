# perf_test 测试覆盖矩阵

工程定位：`test_info/qsh_crypto_throughput_0915.md` 吞吐对比表的回归实现。
只测 **HW 与 OTBN** 两种实现，各有 **RAM / XIP** 两个版本；不测 software 实现。

## case 矩阵

| case | 板级 | 执行方式 | 内容 |
|---|---|---|---|
| `case_default` | cpu1 `lsqsh_evb@2os_cpu1_xip/lsqsh/cpu1` + cpu2 `lsqsh_evb@2os/lsqsh/cpu2` | 两核同时，cpu1 真 XIP、cpu2 RAM；两 bin 一次烧录后从 flash 启动 | cpu1 OTBN 全矩阵 + TRNG；cpu2 HW 全矩阵 + DMA + flash |
| `case_hw_ram` | `lsqsh_evb@1os/lsqsh/cpu1` | GDB load 到 RAM | HW hash + AES/SM4 |
| `case_hw_xip` | `lsqsh_evb@1os_xip/lsqsh/cpu1` | flash 固化 + 复位启动 | 同上，代码 XIP |
| `case_otbn_ram` | `lsqsh_evb@1os/lsqsh/cpu1` | GDB load 到 RAM | OTBN hash + ECDSA/SM2 + RSA |
| `case_otbn_xip` | `lsqsh_evb@1os_xip/lsqsh/cpu1` | flash 固化 + 复位启动 | 同上，代码 XIP |

- 实现选择是**编译期**：HW case 不编译 OTBN 测试源，OTBN case 不编译 AES/SM4 源，
  不存在运行期分支或软件回退。
- 所有密码操作走**标准 mbedtls API**（RSA 使用 `mbedtls_rsa_*`，不再直接调用
  `mbedtls_ls_otbn_rsa_modexp`）。
- 速率不设硬门限；各套件 `zassert` 守住功能通路。

## 测量口径

- **hash**：固定 256 KB 数据，按步长 1/2/4/8/16/32/64/128/256 KB 分块 `update`；
  每步一条 `PERF ... | step=<n> | bytes=262144 | MB/s=...`，报告键 `mb_s_step<N>k`。
- **cipher**：固定 256 KB，每模式 5 轮平均；一条 PERF 行。
- **ECDSA/SM2、RSA**：每项 5 轮，报告 ops/s。
- **RSA keygen**：只记录生成时间（平均 us / ops/s），使用 TRNG
  （`entropy_get_entropy_isr(trng1)`）作为**真随机源**；不做 RNG 耗时占比拆分。
- 非对齐 hash 用 `perf_matrix_buf + 1`，并与单次 update 的参考 digest 比对。

## cpu1 / OTBN（`PERF_MATRIX_OTBN`）

| 测试项 | 说明 |
|---|---|
| `sha256` / `sha256_unaligned` | OTBN SHA256，9 个步长 |
| `sha512` / `sha512_unaligned` | OTBN SHA512，9 个步长 |
| `sm3` / `sm3_unaligned` | OTBN SM3，9 个步长 |
| `p256_keygen` / `p256_sign` / `p256_verify` | ECDSA P-256，各 5 轮 |
| `p384_keygen` / `p384_sign` / `p384_verify` | ECDSA P-384，各 5 轮 |
| `sm2_keygen` / `sm2_sign` / `sm2_verify` | SM2，各 5 轮 |
| `rsa2048_encrypt` / `_decrypt` / `_sign` / `_verify` / `_keygen` | RSA-2048，各 5 轮 |
| `rsa3072_*` / `rsa4096_*` | 同上，3072 / 4096 位 |
| `trng0_throughput` / `trng1_throughput` | 仅 `case_default` 保留（矩阵 case 可裁剪） |

## cpu2 / 硬件（`PERF_MATRIX_HW`）

| 测试项 | 说明 |
|---|---|
| `sha256` / `sha256_unaligned` | 硬件 SHA256，9 个步长 |
| `sha512` / `sha512_unaligned` | 硬件 SHA512，9 个步长 |
| `sm3` / `sm3_unaligned` | 硬件 SM3，9 个步长 |
| `aes128_ecb` / `aes128_ecb_dec` / `aes128_cbc` / `aes128_cbc_dec` / `aes128_ctr` | AES-128 |
| `aes128_cfb128` / `_dec` / `aes128_cfb8` / `_dec` / `aes128_ofb` | AES-128 |
| `aes128_xts` / `aes128_xts_dec` | AES-128-XTS（32B key） |
| `aes256_*`（同上全套） | AES-256；XTS 用 64B key |
| `sm4_ecb` / `_dec` / `sm4_ctr` / `_dec` | SM4（256KB 一次） |
| `sm4_gcm_enc` / `sm4_gcm_dec` | SM4-GCM（12B IV / 20B AAD / 16B tag） |

`case_default` 的 cpu2 额外运行 DMA 与 flash 套件；矩阵 case 按需求裁剪。

### DMA（1 项）

| 测试项 | 说明 |
|---|---|
| `mem2mem` | dmac1 mem→mem，**1 KB 块**；总量 1/4/16 KB，报告总字节速率 |

`dmac1` 单块上限 `ctlh-block-ts-mask = 0x7ff`（≤2047 B），故按块累计。

### Flash（20 项）

- `flash1`：qspi1 内置 boot flash 的 `rwfs` 分区（case_default: 0xf00000/0x210000，
  破坏性）。同一分区两条通路分表报告：
  - **代理**：cpu2 通过 cpu1 flash delegation 访问，rwfs 偏移 0..100 KB；
  - **本地**：cpu1 直连 qspi1，rwfs 偏移 1 MB 起（`perf_qspi1_local` 套件），
    用于把 mbox 委派/调度开销与控制器本身区分开。
- `flash2`：qspi2 板载 NOR，偏移 `0x20000` 起（cpu2 本地访问）
- `flash4_0`：spif3(master) → spi4(DW-SPI) → 板载 NOR，偏移 `0x200000` 起；DMA 用 dmac2 ch6（与参考工程 spi_spif_test 一致）；支持非对齐读写，但吞吐下降

多挡位 / 对齐扫描（20 项）：

| 测试项 | 路径 | 维度 | 功能断言 |
|---|---|---|---|
| `flash1_read_sweep` | qspi1 rwfs（代理） | 1B/256B/1KB/4KB 每次 | 每次读 ret==0，回读逐字节比对 |
| `flash1_read_unaligned_sweep` | qspi1 rwfs（代理） | 1B/256B/1KB/4KB 每次 | 缓冲 `perf_buf + 1`（非对齐，经委派） |
| `flash1_write_page` | qspi1 rwfs（代理） | 256 B 页 ×16（4 KB） | 写入后读回逐字节比对 |
| `flash1_write_unaligned_page` | qspi1 rwfs（代理） | 256 B 页 ×16 | 源缓冲 `perf_buf + 1`，并校验读回 |
| `flash1_erase_sector` | qspi1 rwfs（代理） | 4 KB 扇区 | ret==0 |
| `flash1_local_read_sweep` | qspi1 rwfs（cpu1 本地，RAM 变体） | 1B/256B/1KB/4KB 每次 | 每次读 ret==0，回读逐字节比对 |
| `flash1_local_read_unaligned_sweep` | qspi1 rwfs（cpu1 本地，RAM 变体） | 1B/256B/1KB/4KB 每次 | 缓冲 `perf_buf + 1` |
| `flash1_local_write_page` | qspi1 rwfs（cpu1 本地，RAM 变体） | 256 B 页 ×16（4 KB） | 写入后读回逐字节比对 |
| `flash1_local_write_unaligned_page` | qspi1 rwfs（cpu1 本地，RAM 变体） | 256 B 页 ×16 | 源缓冲 `perf_buf + 1`，并校验读回 |
| `flash1_local_erase_sector` | qspi1 rwfs（cpu1 本地，RAM 变体） | 4 KB 扇区 | ret==0 |
| `flash2_read_aligned_sweep` | qspi2/flash2 | 1B/256B/1KB/4KB | 缓冲 `perf_buf`（32 B 对齐） |
| `flash2_read_unaligned_sweep` | qspi2/flash2 | 1B/256B/1KB/4KB | 缓冲 `perf_buf + 1`，走 qspi_ls `dat_offset` 首字路径 |
| `flash2_write_aligned_page` | qspi2/flash2 | 256 B 页 ×16 | 写入后读回逐字节比对 |
| `flash2_write_unaligned_page` | qspi2/flash2 | 256 B 页 ×16 | 源缓冲 `perf_buf + 1`，并校验读回 |
| `flash2_erase_sector` | qspi2/flash2 | 4 KB 扇区 | ret==0 |
| `spif_read_aligned_sweep` | spif3→spi4→flash4_0 | 1B/256B/1KB/4KB | 缓冲 `perf_buf` |
| `spif_read_unaligned_sweep` | 同上 | 1B/256B/1KB/4KB | 缓冲 `perf_buf + 8`（非对齐，吞吐下降） |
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
- 吞吐数值与执行位置、实现方式强相关；**不可跨 case（RAM/XIP、HW/OTBN）直接比较**。
- 不编入 GPIO toggle：`gpio_toggle.c` 的启动 `LOG_INF` 会行内切开 `PERF` 行。
- **dmac2 争用**：cpu2 的 spif3→spi4（dmac2 **ch6**）与硬件 SHA ALT（ch7）共用 dmac2；spif 用例
  每项开头 `spif_dma_reclaim()` 调 `dma_stop(dmac2, 6)` 回收上一笔遗留的 ACTIVE 通道，
  避免超时后下一项 `-EBUSY`。
- **2os 下 dmac2 只归 cpu2**：cpu1 仅仅因为 DT 节点 `okay` 就会在驱动 init 里挂上 DMAC 控制器中断，
  而 DW DMA 的 ISR 一次读清**控制器全局**的完成位（read-to-clear）⇒ 抢走 cpu2 spi4 RX（ch6）与
  SHA ALT（ch7）的完成，cpu2 报 `-116` / `DMA RX timeout`。故 `case_default/cpu1.overlay` 显式
  `&dmac2 { status = "disabled"; };`；1os 单核 case 仍需 dmac2 okay（SHA ALT 走 ch7，通道号硬编码、
  不经设备树）。机制/判据见 `KNOWN_ISSUES` **#205**。
- **长 case 必须关 bootrom 遗留看门狗**：`case_otbn_xip` / `case_default` 单轮 >32 s ⇒ 需
  `CONFIG_WDT_DISABLE_AT_BOOT=y`（否则每 ~32 s 复位、测试列表从头）。喂狗守卫写 `CONFIG_WATCHDOG`
  （本分叉无 `CONFIG_WDT`）。机制 `KNOWN_ISSUES` **#206**。
- **`flash1` 显式声明 4 MB**：板级 dts（ed217 树）写 32 MB，>16 MB 会使驱动走 `addr4b`，
  `boot_cpu2()` 读 cpu2 镜像头出错（cpu2 串口 0 B / `test_word fail`）。`cpu1/app.overlay`
  末尾覆盖 `&flash1 { reg = <0x08000000 DT_SIZE_M(4)>; };`；机制 `KNOWN_ISSUES` **#207**。
- **spi4 的 DMA 通道必须用 dmac2 ch6，不能按 `dmas` 第三格调**：本树 `CONFIG_DMA_DW_2_20A=y`
  时驱动用**通道号**当握手接口（`DW_CFGH_SRC/DST(channel)`），第三格（`DMA_SPI4_RX/TX`=165/166）
  被忽略。实测改到 ch5 后写/擦 PASS、读 1 KB+ 恒 `DMA RX timeout`。机制/判据见 `KNOWN_ISSUES` **#209**。
- **OTBN 依赖 TRNG**：cpu1 的 OTBN 路径需要 EDN/TRNG，故 TRNG 两项与 OTBN 同核。
- **flash1 代理 vs 本地**：case_default 的 cpu2 `flash_area_*` 经 flash delegation 发给 cpu1。
  cpu1 侧 `perf_qspi1_local` 直连 qspi1 的同构套件在 **`case_hw_ram`（RAM 变体，rwfs 起始窗口）**
  运行：XIP 上 read/write 会触发 `timer_isr` 取指异常；`+1 MB`（约 16 MB 边界）窗口写后回读
  `-EIO`；rwfs 起始窗口 5 项全 PASS。套件名排在 `perf_matrix_*` 之后、`perf_trng` 之前；
  报告按「代理/本地」分两表。
- **`trng1_throughput` 有过静默永久阻塞（实测）**：无断言、无 FATAL，
  240 s 后 `TIMEOUT suite 'perf_trng'`；形态与判据见 `KNOWN_ISSUES` **#191**。
