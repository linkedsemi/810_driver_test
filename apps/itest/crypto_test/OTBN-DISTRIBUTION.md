# crypto_test 的 OTBN / 硬件加密引擎使用分布（2026-11-16 定稿版）

## 1. 硬件事实

- SoC 只有**一个** OTBN 硬件块：`otbn@40010000`（`linkedsemi,otbn-crypto`，IRQ 54）。
- OTBN 不走 Zephyr 设备模型：DT 节点在**两个核的镜像里都是 `status = "disabled"`**，
  LS_OTBN 低层驱动（`CONFIG_LINKEDSEMI_OTBN=y`）直接访问寄存器。
- 810 的镜像没有对 OTBN 加 IOPMP 限制；prot 的归属表里 otbn 无 IOPMP 白名单，
  cpu2 直连会被拒——delegation 就是为这种"业务核拿不到 OTBN"的场景准备的。
- 硬件加密引擎：SHA256/SHA512/SM3/SM4 各是一个 calc 引擎（IRQ 51/80/…/52），
  由 mbedtls 的 `*_HARDWARE_ALT` 直接操作 HAL 寄存器；
  **不要**把 `&sha256/&sha512/&sm4` 在 DT 里置 okay——那会额外实例化 Zephyr
  crypto 驱动并与 ALT 抢同一个 IRQ（实测 IRQ80 重复注册）。SHA256 的 ALT 需要
  `dmac2`（ch7）搬运长报文。

## 2. 归属约定（2026-11-16 起，用户裁定）

| 核 | 角色 |
|---|---|
| **cpu1（primary）** | **OTBN 唯一使用者** + delegation **server** |
| **cpu2（secondary）** | **硬件加密引擎** + delegation **client**（ECDSA/RSA 代理） |

## 3. 每核每包实际用法

| 核 | 包 / 套件 | 用法 | 配置证据 |
|---|---|---|---|
| cpu1 | `mbedtls`（hash/cipher/ecc/rsa/robustness/pointops） | **本地 OTBN**：SHA224/256、SM3、SHA384/512、RSA、ECDSA 全部 `*_OTBN_ALT=y`；硬件 SHA `*_HARDWARE_ALT=n` | `cpu1/prj.conf` |
| cpu1 | `otbn`（mix/api/perf/keygen） | **直连 OTBN 硬件**（ls_otbn API） | 包源码 |
| cpu1 | `otbn_selftest`（st/st_heap） | **直连 OTBN** 自检 | 包源码 |
| cpu1 | `otbn_deleg_server`（25 项） | **服务端**：处理 cpu2 经 `otbn_crypto` mbox 发来的 ECDSA/RSA 请求，在本核 OTBN 上执行 | `DELEGATION_SERVER=y`、`ECDSA_MBOX=y`、`RSA_MBOX=y` |
| cpu1 | `perf`（perf_crypto/dma/flash/mbox/trng） | 硬件 SHA 不使用；perf_trng 只测 trng0（trng1 已移除，见 #191） | `cpu1/src/test_perf` |
| cpu2 | `mbedtls`（hash/cipher/ecc/rsa/robustness） | **芯片硬件引擎**：SHA224/256、SM3、SHA384/512 `HARDWARE_ALT=y`；SM4 `HARDWARE_ALT=y`；**ECDSA 走 delegation 代理**（`VIA_DELEGATION=y`）；**RSA 走软件**（无 via-delegation 开关）；不再有本地 OTBN ALT | `cpu2/prj.conf` |
| cpu2 | `otbn_deleg_client`（25 项） | **代理**：ECDSA genkey/sign/verify 经 mbox 发给 cpu1 | 包源码 |
| cpu2 | `perf_peer`（10 项） | 硬件 SHA256/512、SM3 吞吐（`*_hw` 命名）；RSA-2048 模幂走 **代理**（`mbedtls_ls_otbn_rsa_modexp_decrypt`）；flash 代理吞吐 | `cpu2/src/test_perf_peer` |

## 4. 数据通路

```
cpu1: mbedtls/otbn/otbn_selftest ─────────────► OTBN @0x40010000
cpu1: delegation server  ◄── otbn_crypto mbox ── cpu2: ECDSA / RSA 代理请求
                              └─ 在 cpu1 的 OTBN 上执行

cpu2: mbedtls hash / SM4 ─────────────────────► 硬件 calc 引擎（SHA256 经 dmac2）
cpu2: mbedtls RSA ────────────────────────────► 软件（mbedtls bignum）
```

## 5. 已知限制 / 遗留

1. **cpu2 的 RSA 没有代理开关**：`MBEDTLS_LINKEDSEMI_OTBN_RSA_MBOX` 只编译代理
   家族与显式入口（`mbedtls_ls_otbn_rsa_modexp_encrypt/decrypt`），mbedtls 的普通
   `mbedtls_rsa_*` 入口没有 `VIA_DELEGATION` 选项。因此 cpu2 的 mbedtls RSA 用例
   走软件；perf_peer 的 RSA 吞吐用显式代理入口。若要让 cpu2 的 mbedtls RSA 也走
   代理，需要在 `rsa_alt.c` 增加一个 via-delegation 模式（驱动侧改动）。
2. **`thread` 并发套件已移出**：它要求 OTBN RSA + 硬件 AES + 硬件 SM4 在同一核，
   新归属下不存在该组合（源文件保留，`#if 0` 关闭）。
3. **perf_trng 的 trng1 用例已移除**：本镜像 `entropy_get_entropy(trng1, ...)`
   永久阻塞在 `k_pipe_get(K_FOREVER)`（KNOWN_ISSUES #191），trng0 保留。
4. 这些包换核后 cpu1 的 XIP/RAM 与 cpu2 的 RAM 都变了；改归属必须两核同批重编、
   同批烧录（两核镜像要成对）。build 树里若保留对核登记，cpu1 还会校验
   `core_digest`；否则由运行期的对核清单确认实际编入了哪些用例。
5. **硬件 AES/SM4 calc 引擎只归 cpu2**：cpu1 的 `MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT`
   与 `MBEDTLS_CIPHER_AES_LINKEDSEMI` 必须为 n（cpu1/prj.conf、test_perf/conf、
   test_otbn/conf 三处）。双核 `mbedtls` 组同跑时若 cpu1 也开 SM4 硬件 ALT，
   两边会抢同一个引擎：2026-11-16 实测 `HAL_SM4_KeyExpansion` 轮询
   `INTR_RAW.KEY_END` 永不置位，整组 600 s 卡死。cpu1 的 AES 走软件；
   **SM4 没有软件实现**，所以 cpu1 的 mbedtls/perf 里 SM4 用例整体不编译
   （零覆盖），SM4 功能与速率由 cpu2 的硬件路径覆盖。机制/双向判据/排查见
   `KNOWN_ISSUES` #194；静态守卫 = `qsh-test-validate` §1.3「硬件 AES/SM4 calc 引擎单核归属」。
6. cpu2 的软件 RSA-4096 需要 `CONFIG_MBEDTLS_HEAP_SIZE >= 24576`：16 KB 时
   `rsa4096_modexp` 会返回 `-17168`（RSA_PRIVATE_FAILED | MPI_ALLOC_FAILED，
   2026-11-16 实测）。cpu1 的 OTBN 路不受影响。

## 6. 速查

- 判断某核是否"直连 OTBN"：`.config` 里有 `MBEDTLS_*_LINKEDSEMI_OTBN_ALT=y`
  或包内直接调 `ls_otbn_*` / `otbn_*` API。
- 判断是否"走代理"：`MBEDTLS_ECDSA_LINKEDSEMI_OTBN_ALT_VIA_DELEGATION=y` /
  `MBEDTLS_LINKEDSEMI_OTBN_{ECDSA,RSA}_MBOX=y` / 包里用 `mbedtls_ls_otbn_*` 显式入口。
- 代理通道 = `&mbox` 的 `otbn_crypto` 节点（32 B 帧）。
