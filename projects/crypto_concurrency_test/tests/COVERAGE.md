# crypto_concurrency_test 测试覆盖矩阵

工程定位：**mbedtls 硬件加密 API / OTBN 适配 API 的双核并发测试**（片内，无外部接线）。
双核布局参照 itest 模块归属：

- **cpu1 (target)**：OTBN（SHA/SM3/SHA512、ECDSA、RSA modexp、pointops、scheme、TRNG）
  + 硬件 AES + 硬件 SM4 + ECC keygen。
- **cpu2 (controller)**：硬件 SHA224/256/384/512 + SM3（mbedtls 硬件 ALT；不触碰 DMA）。

每 case 两个测试项（cpu1 各项 15 s 合计 30 s；cpu2 单项 30 s；3 个可抢占工作线程并发）：

| 测试项 | 驱动路径(函数+分支) | 维度 | 预期数据 | 预期来源 | 状态 |
|--------|--------------------|------|----------|----------|------|
| otbn_session_concurrent | cpu1: 3 线程各自随机挑选不同 OTBN 接口：OTBN SHA224/256/SM3/SHA384/512 KAT + 随机报文分片自检、ECDSA P-256/P-384/SM2 定 k 黄金 r/s + verify、TRNG genkey/sign/verify、pointops (P-256/P-384/P-521 base/scalar/add)、scheme (P-256/P-384/SM2 × ECDSA/SM2/ECSCHNORR)、RSA 2048/3072/4096 modexp KAT + 2048 回环；强制不同 OTBN 固件切换与会话竞争 | 并发资源竞争（OTBN session / 固件切换） + 功能 + 随机输入 | 全部结果与黄金向量/回环一致，无 session 错误/固件状态破坏；每线程每 OTBN 接口至少 1 次 | 既有 expected 向量 + API 契约 | ⬜ |
| same_engine_conflict_concurrent | cpu1: AES(CBC/CTR/GCM/ECB/XTS KAT + 随机回环)、SM4(ECB/CTR/GCM KAT + 随机回环)、OTBN hash/ECDSA/pointops/scheme/RSA；cpu2: 硬件 SHA224/256/384/512 + SM3 KAT + 随机报文分片自检。3 线程在每轮 barrier 下用**同一随机输入**并发执行**同一个**随机选中接口 | 并发资源竞争（同引擎/同算法不同线程冲突） + 功能 + 随机输入 | 每轮 3 线程输出均正确且互不污染；每线程每接口至少 1 次；cpu2 无跨线程 hash 状态错乱 | 既有 expected 向量 + API 契约 | ⬜ |

## 覆盖说明

- 向量文件从 `projects/mbedtls_test/tests/expected/` 与 `alt_vectors.h` 原样复制（`rsa_pq_vectors.h` 由既有 N/E/D 向量离线分解 P/Q 生成，用于 `mbedtls_rsa_complete` 走素数输入、避免慢速 deduce_primes 并发争用），全部 `static const` 落 flash。
- `otbn_session_concurrent` 只在 cpu1 执行；cpu2 在 810 双核判分模型下以结构性 SKIP 占位
  （itest 包中该测试项在 cpu2 半边不注册）。
- 随机选择使用每线程/共享种子的 xorshift32 洗牌袋：顺序随机但保证每个启用接口在每轮遍历中至少执行一次；
  `same_engine_conflict_concurrent` 三线程使用相同种子，选出相同接口、相同向量/密钥/明文/摘要。
- 不含 RSA 密钥生成（仅覆盖 modexp/回环；RSA keygen 覆盖在 `projects/otbn_test`）。
- itest 并入版本（`apps/itest/driver_test/cpu{1,2}/src/test_crypto_conc*/`）做资源压缩：cpu1 半边改 2 线程 × 6144 B、每项 15 s、RSA 只到 2048 位（`CC_SOAK_RSA_LEVEL=0`），cpu2 半边只编硬件 hash 路径（3 线程 × 3072 B，单项 30 s）；判据不变。
- 失败时 worker 记录 `op`（精确阶段名）、`detail`（首个不同字节下标或返回码）、`iter`，
  主测试线程以 `zassert` 报出；barrier 失败会广播中止，避免死等。

## 独立预期（机器可读）

```expect
# 测试项 | 断言 | 来源标签:说明
otbn_session_concurrent | phase == otbn_session; threads == 3; soak_ms == 15000; trng_init == ok | handcalc:cpu1 3 线程 OTBN session 并发 15s，TRNG 用于 ECC keygen
same_engine_conflict_concurrent | phase == same_engine; threads == 3; soak_ms in [15000,30000] | handcalc:cpu1 3 线程同输入同接口并发 15s；cpu2 单项 30s 与 cpu1 总时长对齐
```
