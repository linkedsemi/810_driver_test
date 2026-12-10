# perf_test 测试报告

- 工程: perf_test
- case: case_otbn_ram
- 日期: 2026-12-09 17:35:06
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
| cpu1::p256_verify | ✅ PASS | token | - | ops_s=562.11 |  |
| cpu1::p384_keygen | ✅ PASS | token | - | ops_s=187.48 |  |
| cpu1::p384_sign | ✅ PASS | token | - | ops_s=172.77 |  |
| cpu1::p384_verify | ✅ PASS | token | - | ops_s=238.49 |  |
| cpu1::rsa2048_decrypt | ✅ PASS | token | - | ops_s=15.00 |  |
| cpu1::rsa2048_encrypt | ✅ PASS | token | - | ops_s=1019.37 |  |
| cpu1::rsa2048_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa2048_sign | ✅ PASS | token | - | ops_s=14.90 |  |
| cpu1::rsa2048_verify | ✅ PASS | token | - | ops_s=1848.43 |  |
| cpu1::rsa3072_decrypt | ✅ PASS | token | - | ops_s=4.74 |  |
| cpu1::rsa3072_encrypt | ✅ PASS | token | - | ops_s=568.50 |  |
| cpu1::rsa3072_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa3072_sign | ✅ PASS | token | - | ops_s=4.72 |  |
| cpu1::rsa3072_verify | ✅ PASS | token | - | ops_s=940.73 |  |
| cpu1::rsa4096_decrypt | ✅ PASS | token | - | ops_s=2.05 |  |
| cpu1::rsa4096_encrypt | ✅ PASS | token | - | ops_s=366.70 |  |
| cpu1::rsa4096_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa4096_sign | ✅ PASS | token | - | ops_s=2.05 |  |
| cpu1::rsa4096_verify | ✅ PASS | token | - | ops_s=562.75 |  |
| cpu1::sha256 | ✅ PASS | token | - | mb_s_step1k=4.6972, mb_s_step2k=4.9441, mb_s_step4k=4.9922, mb_s_step8k=5.0153, mb_s_step16k=5.0296, mb_s_step32k=5.0341, mb_s_step64k=5.0391, mb_s_step128k=5.0387, mb_s_step256k=5.0414 |  |
| cpu1::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=4.6799, mb_s_step2k=4.9232, mb_s_step4k=4.9713, mb_s_step8k=4.9943, mb_s_step16k=5.0092, mb_s_step32k=5.0128, mb_s_step64k=5.0186, mb_s_step128k=5.0174, mb_s_step256k=5.0210 |  |
| cpu1::sha512 | ✅ PASS | token | - | mb_s_step1k=6.6641, mb_s_step2k=7.2699, mb_s_step4k=7.4163, mb_s_step8k=7.4907, mb_s_step16k=7.5318, mb_s_step32k=7.5494, mb_s_step64k=7.5616, mb_s_step128k=7.5644, mb_s_step256k=7.5685 |  |
| cpu1::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=6.6737, mb_s_step2k=7.2693, mb_s_step4k=7.4171, mb_s_step8k=7.4896, mb_s_step16k=7.5329, mb_s_step32k=7.5481, mb_s_step64k=7.5626, mb_s_step128k=7.5633, mb_s_step256k=7.5705 |  |
| cpu1::sm2_keygen | ✅ PASS | token | - | ops_s=346.50 |  |
| cpu1::sm2_sign | ✅ PASS | token | - | ops_s=315.26 |  |
| cpu1::sm2_verify | ✅ PASS | token | - | ops_s=542.30 |  |
| cpu1::sm3 | ✅ PASS | token | - | mb_s_step1k=2.0062, mb_s_step2k=2.0543, mb_s_step4k=2.0632, mb_s_step8k=2.0676, mb_s_step16k=2.0700, mb_s_step32k=2.0711, mb_s_step64k=2.0716, mb_s_step128k=2.0724, mb_s_step256k=2.0728 |  |
| cpu1::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=2.0030, mb_s_step2k=2.0509, mb_s_step4k=2.0597, mb_s_step8k=2.0640, mb_s_step16k=2.0665, mb_s_step32k=2.0675, mb_s_step64k=2.0680, mb_s_step128k=2.0689, mb_s_step256k=2.0693 |  |
| cpu1::trng0_throughput | ✅ PASS | token | - | mb_s_4k=0.0203 |  |
| cpu1::trng1_throughput | ✅ PASS | token | - | mb_s_32k=4.1285 |  |

## 汇总

OVERALL: PASS
