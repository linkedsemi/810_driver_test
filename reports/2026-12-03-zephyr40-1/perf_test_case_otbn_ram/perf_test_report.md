# perf_test 测试报告

- 工程: perf_test
- case: case_otbn_ram
- 日期: 2026-12-04 12:24:43
- 板级: lsqsh_evb@2os（cpu1 / cpu2）
- 环境: 无外部接线（TRNG/crypto/DMA/flash 片内或板载）
- 内存兜底: 不适用（本工程无内存兜底）
- 结果: PASS (32/32)
- 核执行标记: TGT_EXECUTION=SUCCESSFUL

## 测试项结果

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| cpu1::p256_keygen | ✅ PASS | token | - | ops_s=437.83 |  |
| cpu1::p256_sign | ✅ PASS | token | - | ops_s=389.71 |  |
| cpu1::p256_verify | ✅ PASS | token | - | ops_s=561.80 |  |
| cpu1::p384_keygen | ✅ PASS | token | - | ops_s=187.48 |  |
| cpu1::p384_sign | ✅ PASS | token | - | ops_s=172.83 |  |
| cpu1::p384_verify | ✅ PASS | token | - | ops_s=238.55 |  |
| cpu1::rsa2048_decrypt | ✅ PASS | token | - | ops_s=14.99 |  |
| cpu1::rsa2048_encrypt | ✅ PASS | token | - | ops_s=948.77 |  |
| cpu1::rsa2048_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa2048_sign | ✅ PASS | token | - | ops_s=14.90 |  |
| cpu1::rsa2048_verify | ✅ PASS | token | - | ops_s=1862.20 |  |
| cpu1::rsa3072_decrypt | ✅ PASS | token | - | ops_s=4.74 |  |
| cpu1::rsa3072_encrypt | ✅ PASS | token | - | ops_s=533.05 |  |
| cpu1::rsa3072_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa3072_sign | ✅ PASS | token | - | ops_s=4.72 |  |
| cpu1::rsa3072_verify | ✅ PASS | token | - | ops_s=941.62 |  |
| cpu1::rsa4096_decrypt | ✅ PASS | token | - | ops_s=2.05 |  |
| cpu1::rsa4096_encrypt | ✅ PASS | token | - | ops_s=346.38 |  |
| cpu1::rsa4096_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa4096_sign | ✅ PASS | token | - | ops_s=2.05 |  |
| cpu1::rsa4096_verify | ✅ PASS | token | - | ops_s=564.02 |  |
| cpu1::sha256 | ✅ PASS | token | - | mb_s_step1k=4.7007, mb_s_step2k=4.9558, mb_s_step4k=4.9995, mb_s_step8k=5.0248, mb_s_step16k=5.0344, mb_s_step32k=5.0426, mb_s_step64k=5.0434, mb_s_step128k=5.0473, mb_s_step256k=5.0462 |  |
| cpu1::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=4.6853, mb_s_step2k=4.9349, mb_s_step4k=4.9791, mb_s_step8k=5.0033, mb_s_step16k=5.0144, mb_s_step32k=5.0211, mb_s_step64k=5.0235, mb_s_step128k=5.0259, mb_s_step256k=5.0262 |  |
| cpu1::sha512 | ✅ PASS | token | - | mb_s_step1k=6.6870, mb_s_step2k=7.2818, mb_s_step4k=7.4321, mb_s_step8k=7.5031, mb_s_step16k=7.5439, mb_s_step32k=7.5600, mb_s_step64k=7.5729, mb_s_step128k=7.5751, mb_s_step256k=7.5817 |  |
| cpu1::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=6.6863, mb_s_step2k=7.2842, mb_s_step4k=7.4295, mb_s_step8k=7.5059, mb_s_step16k=7.5407, mb_s_step32k=7.5626, mb_s_step64k=7.5694, mb_s_step128k=7.5779, mb_s_step256k=7.5786 |  |
| cpu1::sm2_keygen | ✅ PASS | token | - | ops_s=346.38 |  |
| cpu1::sm2_sign | ✅ PASS | token | - | ops_s=315.36 |  |
| cpu1::sm2_verify | ✅ PASS | token | - | ops_s=542.59 |  |
| cpu1::sm3 | ✅ PASS | token | - | mb_s_step1k=2.0091, mb_s_step2k=2.0568, mb_s_step4k=2.0644, mb_s_step8k=2.0689, mb_s_step16k=2.0706, mb_s_step32k=2.0718, mb_s_step64k=2.0722, mb_s_step128k=2.0731, mb_s_step256k=2.0736 |  |
| cpu1::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=2.0059, mb_s_step2k=2.0533, mb_s_step4k=2.0607, mb_s_step8k=2.0653, mb_s_step16k=2.0670, mb_s_step32k=2.0682, mb_s_step64k=2.0686, mb_s_step128k=2.0695, mb_s_step256k=2.0700 |  |
| cpu1::trng0_throughput | ✅ PASS | token | - | mb_s_4k=0.1285 |  |
| cpu1::trng1_throughput | ✅ PASS | token | - | mb_s_32k=4.4673 |  |

## 汇总

OVERALL: PASS
