# OTBN ECC scheme 测试覆盖矩阵

被测对象：OTBN 软件 ECDSA/SM2 scheme 层（片内，无外部连接路径，标注"片内"）

| 适配层 | 文件 |
|---|---|
| 方案层（密钥派生、签名、验签、曲线校验、模 n 标量运算调用） | `zephyr/soc/linkedsemi/lsqsh/otbn/otbn_ecc_scheme.c` |
| 256 位大数（加减/归约/蒙哥马利乘/费马求逆） | `zephyr/soc/linkedsemi/lsqsh/otbn/otbn_bn_mod.c` |
| OTBN 点运算（base_mult / scalar_mult / point_add） | `zephyr/soc/linkedsemi/lsqsh/otbn/otbn_pointops.c` |

## 1. 签名向量（4 组曲线 x 方案组合，每组 6 项）

| 测试项 | 驱动路径(函数+分支) | 维度 | 预期数据 | 预期来源 | 状态 |
|--------|--------------------|------|----------|----------|------|
| sig00_p256_ecdsa_keygen_rc | ecc_scheme_keygen → P-256 base_mult | 功能通路 | rc=0 | API 契约 | ⬜ |
| sig00_p256_ecdsa_keygen_q | ecc_scheme_keygen → P-256 base_mult | 功能通路 | Q=(qx,qy) 逐字节相等 | 独立 Python 参考模型 | ⬜ |
| sig00_p256_ecdsa_sign_rc | ecc_scheme_sign → ECDSA 分支 | 功能通路 | rc=0 | API 契约 | ⬜ |
| sig00_p256_ecdsa_sign_rs | ecc_scheme_sign → ECDSA 分支（mod_mul/mod_inv） | 功能通路 | r,s 逐字节相等 | 定 nonce 黄金向量 | ⬜ |
| sig00_p256_ecdsa_verify | ecc_scheme_verify → ECDSA 分支（u1*G+u2*Q） | 功能通路 | rc=0 且 valid=1 | API 契约 | ⬜ |
| sig00_p256_ecdsa_tamper | ecc_scheme_verify → ECDSA 分支 | 负路径 | rc=0 且 valid=0（摘要末字节翻转） | 签名验证契约 | ⬜ |
| sig01_p256_sm2_keygen_rc | ecc_scheme_keygen → P-256 base_mult | 功能通路 | rc=0 | API 契约 | ⬜ |
| sig01_p256_sm2_keygen_q | ecc_scheme_keygen → P-256 base_mult | 功能通路 | Q=(qx,qy) 逐字节相等 | 独立 Python 参考模型 | ⬜ |
| sig01_p256_sm2_sign_rc | ecc_scheme_sign → SM2 分支 | 功能通路 | rc=0 | API 契约 | ⬜ |
| sig01_p256_sm2_sign_rs | ecc_scheme_sign → SM2 分支（(1+d)^-1 求逆） | 功能通路 | r,s 逐字节相等 | 定 nonce 黄金向量 | ⬜ |
| sig01_p256_sm2_verify | ecc_scheme_verify → SM2 分支（s*G+(r+s)*Q） | 功能通路 | rc=0 且 valid=1 | API 契约 | ⬜ |
| sig01_p256_sm2_tamper | ecc_scheme_verify → SM2 分支 | 负路径 | rc=0 且 valid=0（摘要末字节翻转） | 签名验证契约 | ⬜ |
| sig02_sm2_ecdsa_keygen_rc | ecc_scheme_keygen → SM2 base_mult | 功能通路 | rc=0 | API 契约 | ⬜ |
| sig02_sm2_ecdsa_keygen_q | ecc_scheme_keygen → SM2 base_mult | 功能通路 | Q=(qx,qy) 逐字节相等 | 独立 Python 参考模型 | ⬜ |
| sig02_sm2_ecdsa_sign_rc | ecc_scheme_sign → ECDSA 分支 | 功能通路 | rc=0 | API 契约 | ⬜ |
| sig02_sm2_ecdsa_sign_rs | ecc_scheme_sign → ECDSA 分支 | 功能通路 | r,s 逐字节相等 | 定 nonce 黄金向量 | ⬜ |
| sig02_sm2_ecdsa_verify | ecc_scheme_verify → ECDSA 分支 | 功能通路 | rc=0 且 valid=1 | API 契约 | ⬜ |
| sig02_sm2_ecdsa_tamper | ecc_scheme_verify → ECDSA 分支 | 负路径 | rc=0 且 valid=0 | 签名验证契约 | ⬜ |
| sig03_sm2_sm2_keygen_rc | ecc_scheme_keygen → SM2 base_mult | 功能通路 | rc=0 | API 契约 | ⬜ |
| sig03_sm2_sm2_keygen_q | ecc_scheme_keygen → SM2 base_mult | 功能通路 | Q=(qx,qy) 逐字节相等 | 独立 Python 参考模型 | ⬜ |
| sig03_sm2_sm2_sign_rc | ecc_scheme_sign → SM2 分支 | 功能通路 | rc=0 | API 契约 | ⬜ |
| sig03_sm2_sm2_sign_rs | ecc_scheme_sign → SM2 分支 | 功能通路 | r,s 逐字节相等 | 定 nonce 黄金向量 | ⬜ |
| sig03_sm2_sm2_verify | ecc_scheme_verify → SM2 分支 | 功能通路 | rc=0 且 valid=1 | API 契约 | ⬜ |
| sig03_sm2_sm2_tamper | ecc_scheme_verify → SM2 分支 | 负路径 | rc=0 且 valid=0 | 签名验证契约 | ⬜ |

## 2. NTZ 验签向量（3 组参考运行 x 4 条）

每组参考运行含：本曲线本方案的正例、以及同曲线另一方案签出的反例（必须拒绝）。

| 测试项 | 驱动路径(函数+分支) | 维度 | 预期数据 | 预期来源 | 状态 |
|--------|--------------------|------|----------|----------|------|
| ntz00_p256_sm2_valid | ecc_scheme_verify → SM2/P-256（point_on_curve + 两点乘加） | 功能通路 | rc=0 且 valid=1 | NTZ 参考向量 run1/group1 | ⬜ |
| ntz01_p256_ecdsa_cross | ecc_scheme_verify → ECDSA/P-256 | 负路径 | rc=0 且 valid=0 | NTZ 参考向量 run1/group1 跨方案 | ⬜ |
| ntz02_sm2_ecdsa_valid | ecc_scheme_verify → ECDSA/SM2 | 功能通路 | rc=0 且 valid=1 | NTZ 参考向量 run1/group2 | ⬜ |
| ntz03_sm2_sm2_cross | ecc_scheme_verify → SM2/SM2 | 负路径 | rc=0 且 valid=0 | NTZ 参考向量 run1/group2 跨方案 | ⬜ |
| ntz04_p256_sm2_valid | ecc_scheme_verify → SM2/P-256 | 功能通路 | rc=0 且 valid=1 | NTZ 参考向量 run2/group1 | ⬜ |
| ntz05_p256_ecdsa_cross | ecc_scheme_verify → ECDSA/P-256 | 负路径 | rc=0 且 valid=0 | NTZ 参考向量 run2/group1 跨方案 | ⬜ |
| ntz06_sm2_ecdsa_valid | ecc_scheme_verify → ECDSA/SM2 | 功能通路 | rc=0 且 valid=1 | NTZ 参考向量 run2/group2 | ⬜ |
| ntz07_sm2_sm2_cross | ecc_scheme_verify → SM2/SM2 | 负路径 | rc=0 且 valid=0 | NTZ 参考向量 run2/group2 跨方案 | ⬜ |
| ntz08_p256_sm2_valid | ecc_scheme_verify → SM2/P-256 | 功能通路 | rc=0 且 valid=1 | NTZ 参考向量 run3/group1 | ⬜ |
| ntz09_p256_ecdsa_cross | ecc_scheme_verify → ECDSA/P-256 | 负路径 | rc=0 且 valid=0 | NTZ 参考向量 run3/group1 跨方案 | ⬜ |
| ntz10_sm2_ecdsa_valid | ecc_scheme_verify → ECDSA/SM2 | 功能通路 | rc=0 且 valid=1 | NTZ 参考向量 run3/group2 | ⬜ |
| ntz11_sm2_sm2_cross | ecc_scheme_verify → SM2/SM2 | 负路径 | rc=0 且 valid=0 | NTZ 参考向量 run3/group2 跨方案 | ⬜ |

## 3. 性能

本工程只保留 36 项功能断言。OTBN ECDSA/SM2 的**硬件耗时**已移到
`projects/perf_test` 的 cpu1 用例（mbedtls OTBN ALT，P-256/SM2 的
genkey/sign/verify），不在本工程测性能。

## 说明

- 全部向量内嵌固件（`src/otbn_scheme_test.c` / `src/otbn_scheme_perf.c`）；
  `expected/` 只留来源说明。
- `point_add` 对 `(0,0)` 不做单位元特判属接口契约内行为，本工程不构造该输入；
  方案层的 `point_add_safe()` 已在软件侧拦截无穷远/相等点。
- `case_default` 只覆盖 scheme 层与点运算、大数层，不含 mbedtls ECDSA ALT；
  mbedtls 接口层性能在 `projects/perf_test` cpu1 中测量（硬件路径）。
