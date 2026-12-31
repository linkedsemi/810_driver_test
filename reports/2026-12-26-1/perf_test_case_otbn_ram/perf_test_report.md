# perf_test 测试报告

- 工程: perf_test
- case: case_otbn_ram
- 日期: 2026-12-27 00:59:24
- 板级: ls1028_evb@ram（cpu1 / cpu2）
- 环境: 无外部接线（TRNG/crypto/DMA/flash 片内或板载）
- 内存兜底: 不适用（本工程无内存兜底）
- 结果: PASS (32/32)
- 核执行标记: TGT_EXECUTION=SUCCESSFUL

## 测试项结果

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| cpu1::p256_keygen | ✅ PASS | token | - | ops_s=437.83 |  |
| cpu1::p256_sign | ✅ PASS | token | - | ops_s=389.86 |  |
| cpu1::p256_verify | ✅ PASS | token | - | ops_s=561.80 |  |
| cpu1::p384_keygen | ✅ PASS | token | - | ops_s=187.51 |  |
| cpu1::p384_sign | ✅ PASS | token | - | ops_s=172.83 |  |
| cpu1::p384_verify | ✅ PASS | token | - | ops_s=238.55 |  |
| cpu1::rsa2048_decrypt | ✅ PASS | token | - | ops_s=15.02 |  |
| cpu1::rsa2048_encrypt | ✅ PASS | token | - | ops_s=1102.54 |  |
| cpu1::rsa2048_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa2048_sign | ✅ PASS | token | - | ops_s=14.93 |  |
| cpu1::rsa2048_verify | ✅ PASS | token | - | ops_s=1851.85 |  |
| cpu1::rsa3072_decrypt | ✅ PASS | token | - | ops_s=4.75 |  |
| cpu1::rsa3072_encrypt | ✅ PASS | token | - | ops_s=606.80 |  |
| cpu1::rsa3072_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa3072_sign | ✅ PASS | token | - | ops_s=4.73 |  |
| cpu1::rsa3072_verify | ✅ PASS | token | - | ops_s=940.73 |  |
| cpu1::rsa4096_decrypt | ✅ PASS | token | - | ops_s=2.05 |  |
| cpu1::rsa4096_encrypt | ✅ PASS | token | - | ops_s=389.71 |  |
| cpu1::rsa4096_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa4096_sign | ✅ PASS | token | - | ops_s=2.05 |  |
| cpu1::rsa4096_verify | ✅ PASS | token | - | ops_s=563.06 |  |
| cpu1::sha256 | ✅ PASS | token | - | mb_s_step1k=4.6897, mb_s_step2k=4.9426, mb_s_step4k=4.9813, mb_s_step8k=5.0024, mb_s_step16k=5.0128, mb_s_step32k=5.0183, mb_s_step64k=5.0208, mb_s_step128k=5.0222, mb_s_step256k=5.0225 |  |
| cpu1::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=4.6726, mb_s_step2k=4.9233, mb_s_step4k=4.9618, mb_s_step8k=4.9842, mb_s_step16k=4.9955, mb_s_step32k=5.0006, mb_s_step64k=5.0037, mb_s_step128k=5.0045, mb_s_step256k=5.0061 |  |
| cpu1::sha512 | ✅ PASS | token | - | mb_s_step1k=6.6443, mb_s_step2k=7.2610, mb_s_step4k=7.4014, mb_s_step8k=7.4715, mb_s_step16k=7.5106, mb_s_step32k=7.5260, mb_s_step64k=7.5387, mb_s_step128k=7.5381, mb_s_step256k=7.5461 |  |
| cpu1::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=6.6394, mb_s_step2k=7.2614, mb_s_step4k=7.3987, mb_s_step8k=7.4742, mb_s_step16k=7.5081, mb_s_step32k=7.5303, mb_s_step64k=7.5359, mb_s_step128k=7.5444, mb_s_step256k=7.5431 |  |
| cpu1::sm2_keygen | ✅ PASS | token | - | ops_s=346.50 |  |
| cpu1::sm2_sign | ✅ PASS | token | - | ops_s=315.36 |  |
| cpu1::sm2_verify | ✅ PASS | token | - | ops_s=542.30 |  |
| cpu1::sm3 | ✅ PASS | token | - | mb_s_step1k=2.0087, mb_s_step2k=2.0565, mb_s_step4k=2.0638, mb_s_step8k=2.0674, mb_s_step16k=2.0694, mb_s_step32k=2.0704, mb_s_step64k=2.0709, mb_s_step128k=2.0717, mb_s_step256k=2.0722 |  |
| cpu1::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=2.0064, mb_s_step2k=2.0531, mb_s_step4k=2.0604, mb_s_step8k=2.0639, mb_s_step16k=2.0658, mb_s_step32k=2.0668, mb_s_step64k=2.0673, mb_s_step128k=2.0680, mb_s_step256k=2.0685 |  |
| cpu1::trng0_throughput | ✅ PASS | token | - | mb_s_4k=0.0203 |  |
| cpu1::trng1_throughput | ✅ PASS | token | - | mb_s_32k=3.7690 |  |

## 汇总

OVERALL: PASS
