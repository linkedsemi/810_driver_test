# 2026-12-09 — AES/SM4 硬件路径迁到 cpu1（1.1.3）

> 本轮把 AES/SM4 硬件 ALT 测试从 cpu2 整体迁到 cpu1（安全核），并撤销 cpu2 侧。
> 过程性记录，非权威；长期结论见 [COVERAGE.md](../../../COVERAGE.md) / [CHANGELOG.md](../../../CHANGELOG.md)。

## 改动

### 移动
- `driver_test/cpu2/src/test_sm4_hw` → `driver_test/cpu1/src/test_sm4_hw`（整包：9 个 SM4
  HW 用例、conf、`&sm4` overlay、CMakeLists、vectors）。`suite.yaml` 的 `core` 由
  `secondary` 改 `primary`。
- `packs.cmake`：`sm4_hw` 从 `_cpu2` 栏移到 `_cpu1` 栏。

### cpu1 启用硬件 ALT
- `cpu1/src/test_mbedtls/conf/mbedtls.conf`：`CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI=y`
  （平台 `prj.conf` 基线仍 n，包 conf 在 EXTRA_CONF_FILE 后合并覆盖为 y）。
- `cpu1/src/test_sm4_hw/conf/sm4_hw.conf`：`CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT=y`
  （实际生效，已核对最终 `.config`）。
- `cpu1/src/test_mbedtls/cipher_test.c`：原 SM4 块整块 `#if 0`（SM4 用例已由 `sm4_hw`
  提供，避免重复注册）；恢复方式见块首注释。
- 时钟沿用 `cpu1/src/glue/soc_clock_hook.c`（已开 CALC_SHA/SHA512/CRYPT/SM4/TRNG）。

### cpu2 撤销
- 删除 `cpu2/src/test_mbedtls_hw/cipher_test.c` 与 `cipher_vectors*.h`。
- `suite.yaml` sources 只留 `mbedtls_test_common.c` + `hash_test.c`；`conf` 去 AES/SM4 ALT；
  `overlay` 去 `&sm4`；`mbedtls_test_protocol.h` 去 `cipher_vectors.h` include。
- `test_crypto_api` 目录保留（不装配）。

## 构建（`-p auto`，build 树在 `.claude/tmp_work/2026-12-09-itest-aes-sm4-move/build/`）

| 核 | 套件/用例 | ROM | RAM | 链接校验 |
|---|---|---|---|---|
| cpu1 (`2os_cpu1_xip`) | 31 / 335 | 655,104 B | 208/512 KiB | PASS |
| cpu2 (`2os`) | 70 / 254 | 348/412 KiB (84.47%) | 292/348 KiB | PASS |

- cpu1 `.config`：`CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI=y`、`CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT=y`、
  `CONFIG_CRYPTO` 未置（sm4_hw.conf 设 n）。
- cpu2 `.config`：AES/SM4 ALT 均未置；SHA/SM3 HW ALT = y；`CONFIG_CRYPTO` 未置。
- cpu1 335 = 原 324 + `sm4_hw` 9 + `aes_alt_null_params` 1 + `robustness/sm4_bad_params` 1。

## 上板（冷启动一次 `run all`）

**`pass=20 fail=2 incomplete=0 not run=3`**（`itest summary`）。

全部 crypto 组 PASS：
- `mbedtls` 61/61 —— cipher 20/20 AES 走硬件 AES ALT（含 `aes_alt_null_params`、`aes_concurrent_ctx`）；robustness `sm4_bad_params` PASS。
- `sm4_hw` **9/9** —— sm4_ecb/cbc/ctr + 两个 contract + nc_off_guard + gcm kat/inplace/contract。
- `mbedtls_hw`（`hash_hw`）**7/7**。
- `otbn_deleg` 48/48、`otbn_scheme` 36/36、`otbn_selftest` 13/13；其余单核组全 PASS。

fail=2 = `i2c` 0/47、`i3c` 0/67 —— **环境/接线**，非本次改动：
- 现象：`i2c_write @0x58` 首次即 `-EIO`(NACK)；i3c `target not discovered`(-ENODEV)；整组全失败，重跑 `itest run i2c/i3c` 复现。
- 依据：[README §4](../../../../README.md) 登记 `i2c`/`i3c_dualcore` **需要外部跳线**
  `I3C5_SCL(PJ10)↔I3C6_SCL(PJ08)`、`I3C5_SDA(PJ11)↔I3C6_SDA(PJ09)`（共地、两侧上拉）。
  本会话未接该跨核跳线。
- 本改动 diff 不触及 i2c/i3c 引脚/驱动/DT。

not run=3 = `app_iwdg_reset` / `iopmp_probe` / `sec_iwdg_reset`（manual/destructive）。

## 超时

- 本会话 cpu2 **无 OTBN 代理超时**：`otbn_deleg` 48/48 PASS，`t80_proxy_responds_within_timeout` PASS。
  故未调整 `CONFIG_LS_OTBN_DELEG_SESSION_TIMEOUT_MS`，也未重跑单独 case。
- `r90_rsa_mailbox_bound` 按设计等待 120 s 总线边界（`CONFIG_LS_OTBN_DELEG_REPLY_TIMEOUT_MS=120000`），属预期长用例。

## 证据

原始日志/构建日志/串口采集在 `D:/zephyr4_0/.claude/tmp_work/2026-12-09-itest-aes-sm4-move/`
（`build_cpu1.log` / `build_cpu2.log` / `raw_cpu1.log` / `raw_cpu2.log` / `summary_cpu1.log` /
`rerun_*`）。不进本仓库。
