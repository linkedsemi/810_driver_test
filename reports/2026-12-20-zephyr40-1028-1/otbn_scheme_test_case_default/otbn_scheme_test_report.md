# OTBN ECC scheme 测试报告

- 工程: otbn_scheme_test
- case: case_default
- 日期: 2026-12-21 17:12:48
- 板级: ls1028_evb@ram/lsqsh/cpu1
- 环境: tgt_uart=COM31, timeout=120s
- 执行标记: SUCCESSFUL
- 内存兜底: 不可用（内存兜底未执行） — 内存兜底未执行（gdb/dump 失败、超时或符号解析失败）。
- 结果: PASS (36/36)

## 测试项结果

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| ntz00_p256_sm2_valid | ✅ PASS | token | rc=0 且 valid=1 | - |  |
| ntz01_p256_ecdsa_cross | ✅ PASS | token | rc=0 且 valid=0 | - |  |
| ntz02_sm2_ecdsa_valid | ✅ PASS | token | rc=0 且 valid=1 | - |  |
| ntz03_sm2_sm2_cross | ✅ PASS | token | rc=0 且 valid=0 | - |  |
| ntz04_p256_sm2_valid | ✅ PASS | token | rc=0 且 valid=1 | - |  |
| ntz05_p256_ecdsa_cross | ✅ PASS | token | rc=0 且 valid=0 | - |  |
| ntz06_sm2_ecdsa_valid | ✅ PASS | token | rc=0 且 valid=1 | - |  |
| ntz07_sm2_sm2_cross | ✅ PASS | token | rc=0 且 valid=0 | - |  |
| ntz08_p256_sm2_valid | ✅ PASS | token | rc=0 且 valid=1 | - |  |
| ntz09_p256_ecdsa_cross | ✅ PASS | token | rc=0 且 valid=0 | - |  |
| ntz10_sm2_ecdsa_valid | ✅ PASS | token | rc=0 且 valid=1 | - |  |
| ntz11_sm2_sm2_cross | ✅ PASS | token | rc=0 且 valid=0 | - |  |
| sig00_p256_ecdsa_keygen_q | ✅ PASS | token | Q=(qx,qy) 逐字节相等 | - |  |
| sig00_p256_ecdsa_keygen_rc | ✅ PASS | token | rc=0 | - |  |
| sig00_p256_ecdsa_sign_rc | ✅ PASS | token | rc=0 | - |  |
| sig00_p256_ecdsa_sign_rs | ✅ PASS | token | r,s 逐字节相等 | - |  |
| sig00_p256_ecdsa_tamper | ✅ PASS | token | rc=0 且 valid=0（摘要末字节翻转） | - |  |
| sig00_p256_ecdsa_verify | ✅ PASS | token | rc=0 且 valid=1 | - |  |
| sig01_p256_sm2_keygen_q | ✅ PASS | token | Q=(qx,qy) 逐字节相等 | - |  |
| sig01_p256_sm2_keygen_rc | ✅ PASS | token | rc=0 | - |  |
| sig01_p256_sm2_sign_rc | ✅ PASS | token | rc=0 | - |  |
| sig01_p256_sm2_sign_rs | ✅ PASS | token | r,s 逐字节相等 | - |  |
| sig01_p256_sm2_tamper | ✅ PASS | token | rc=0 且 valid=0（摘要末字节翻转） | - |  |
| sig01_p256_sm2_verify | ✅ PASS | token | rc=0 且 valid=1 | - |  |
| sig02_sm2_ecdsa_keygen_q | ✅ PASS | token | Q=(qx,qy) 逐字节相等 | - |  |
| sig02_sm2_ecdsa_keygen_rc | ✅ PASS | token | rc=0 | - |  |
| sig02_sm2_ecdsa_sign_rc | ✅ PASS | token | rc=0 | - |  |
| sig02_sm2_ecdsa_sign_rs | ✅ PASS | token | r,s 逐字节相等 | - |  |
| sig02_sm2_ecdsa_tamper | ✅ PASS | token | rc=0 且 valid=0 | - |  |
| sig02_sm2_ecdsa_verify | ✅ PASS | token | rc=0 且 valid=1 | - |  |
| sig03_sm2_sm2_keygen_q | ✅ PASS | token | Q=(qx,qy) 逐字节相等 | - |  |
| sig03_sm2_sm2_keygen_rc | ✅ PASS | token | rc=0 | - |  |
| sig03_sm2_sm2_sign_rc | ✅ PASS | token | rc=0 | - |  |
| sig03_sm2_sm2_sign_rs | ✅ PASS | token | r,s 逐字节相等 | - |  |
| sig03_sm2_sm2_tamper | ✅ PASS | token | rc=0 且 valid=0 | - |  |
| sig03_sm2_sm2_verify | ✅ PASS | token | rc=0 且 valid=1 | - |  |

## 汇总

OVERALL: PASS
