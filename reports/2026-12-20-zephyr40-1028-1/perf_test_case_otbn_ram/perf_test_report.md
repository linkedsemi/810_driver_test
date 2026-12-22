# perf_test 测试报告

- 工程: perf_test
- case: case_otbn_ram
- 日期: 2026-12-21 17:23:04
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
| cpu1::p256_verify | ✅ PASS | token | - | ops_s=562.11 |  |
| cpu1::p384_keygen | ✅ PASS | token | - | ops_s=187.51 |  |
| cpu1::p384_sign | ✅ PASS | token | - | ops_s=172.83 |  |
| cpu1::p384_verify | ✅ PASS | token | - | ops_s=238.55 |  |
| cpu1::rsa2048_decrypt | ✅ PASS | token | - | ops_s=15.01 |  |
| cpu1::rsa2048_encrypt | ✅ PASS | token | - | ops_s=1131.22 |  |
| cpu1::rsa2048_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa2048_sign | ✅ PASS | token | - | ops_s=14.92 |  |
| cpu1::rsa2048_verify | ✅ PASS | token | - | ops_s=1848.43 |  |
| cpu1::rsa3072_decrypt | ✅ PASS | token | - | ops_s=4.75 |  |
| cpu1::rsa3072_encrypt | ✅ PASS | token | - | ops_s=623.05 |  |
| cpu1::rsa3072_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa3072_sign | ✅ PASS | token | - | ops_s=4.73 |  |
| cpu1::rsa3072_verify | ✅ PASS | token | - | ops_s=939.85 |  |
| cpu1::rsa4096_decrypt | ✅ PASS | token | - | ops_s=2.05 |  |
| cpu1::rsa4096_encrypt | ✅ PASS | token | - | ops_s=396.98 |  |
| cpu1::rsa4096_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa4096_sign | ✅ PASS | token | - | ops_s=2.05 |  |
| cpu1::rsa4096_verify | ✅ PASS | token | - | ops_s=562.43 |  |
| cpu1::sha256 | ✅ PASS | token | - | mb_s_step1k=4.7026, mb_s_step2k=4.9484, mb_s_step4k=4.9904, mb_s_step8k=5.0155, mb_s_step16k=5.0250, mb_s_step32k=5.0328, mb_s_step64k=5.0336, mb_s_step128k=5.0372, mb_s_step256k=5.0351 |  |
| cpu1::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=4.6833, mb_s_step2k=4.9289, mb_s_step4k=4.9685, mb_s_step8k=4.9932, mb_s_step16k=5.0026, mb_s_step32k=5.0105, mb_s_step64k=5.0109, mb_s_step128k=5.0149, mb_s_step256k=5.0125 |  |
| cpu1::sha512 | ✅ PASS | token | - | mb_s_step1k=6.6688, mb_s_step2k=7.2717, mb_s_step4k=7.4106, mb_s_step8k=7.4866, mb_s_step16k=7.5236, mb_s_step32k=7.5433, mb_s_step64k=7.5524, mb_s_step128k=7.5546, mb_s_step256k=7.5598 |  |
| cpu1::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=6.6664, mb_s_step2k=7.2733, mb_s_step4k=7.4159, mb_s_step8k=7.4892, mb_s_step16k=7.5281, mb_s_step32k=7.5468, mb_s_step64k=7.5570, mb_s_step128k=7.5613, mb_s_step256k=7.5640 |  |
| cpu1::sm2_keygen | ✅ PASS | token | - | ops_s=346.62 |  |
| cpu1::sm2_sign | ✅ PASS | token | - | ops_s=315.46 |  |
| cpu1::sm2_verify | ✅ PASS | token | - | ops_s=542.30 |  |
| cpu1::sm3 | ✅ PASS | token | - | mb_s_step1k=2.0098, mb_s_step2k=2.0576, mb_s_step4k=2.0643, mb_s_step8k=2.0682, mb_s_step16k=2.0701, mb_s_step32k=2.0713, mb_s_step64k=2.0716, mb_s_step128k=2.0724, mb_s_step256k=2.0728 |  |
| cpu1::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=2.0067, mb_s_step2k=2.0541, mb_s_step4k=2.0607, mb_s_step8k=2.0647, mb_s_step16k=2.0666, mb_s_step32k=2.0677, mb_s_step64k=2.0678, mb_s_step128k=2.0687, mb_s_step256k=2.0693 |  |
| cpu1::trng0_throughput | ✅ PASS | token | - | mb_s_4k=0.0203 |  |
| cpu1::trng1_throughput | ✅ PASS | token | - | mb_s_32k=5.3307 |  |

## 汇总

OVERALL: PASS
