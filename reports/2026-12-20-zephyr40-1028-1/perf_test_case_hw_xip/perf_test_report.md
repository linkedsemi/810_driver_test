# perf_test 测试报告

- 工程: perf_test
- case: case_hw_xip
- 日期: 2026-12-21 13:56:37
- 板级: ls1028_evb@ram（cpu1 / cpu2）
- 环境: 无外部接线（TRNG/crypto/DMA/flash 片内或板载）
- 内存兜底: 不适用（本工程无内存兜底）
- 结果: PASS (38/38)
- 核执行标记: TGT_EXECUTION=SUCCESSFUL

## 测试项结果

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| cpu1::aes128_cbc | ✅ PASS | token | - | mb_s_256k=9.8990 |  |
| cpu1::aes128_cbc_dec | ✅ PASS | token | - | mb_s_256k=8.2581 |  |
| cpu1::aes128_cfb128 | ✅ PASS | token | - | mb_s_256k=7.0412 |  |
| cpu1::aes128_cfb128_dec | ✅ PASS | token | - | mb_s_256k=7.5760 |  |
| cpu1::aes128_cfb8 | ✅ PASS | token | - | mb_s_256k=0.3841 |  |
| cpu1::aes128_cfb8_dec | ✅ PASS | token | - | mb_s_256k=0.3847 |  |
| cpu1::aes128_ctr | ✅ PASS | token | - | mb_s_256k=16.1957 |  |
| cpu1::aes128_ecb | ✅ PASS | token | - | mb_s_256k=5.4460 |  |
| cpu1::aes128_ecb_dec | ✅ PASS | token | - | mb_s_256k=4.8605 |  |
| cpu1::aes128_ofb | ✅ PASS | token | - | mb_s_256k=7.2330 |  |
| cpu1::aes128_xts | ✅ PASS | token | - | mb_s_256k=5.6912 |  |
| cpu1::aes128_xts_dec | ✅ PASS | token | - | mb_s_256k=5.1281 |  |
| cpu1::aes256_cbc | ✅ PASS | token | - | mb_s_256k=8.6200 |  |
| cpu1::aes256_cbc_dec | ✅ PASS | token | - | mb_s_256k=6.1160 |  |
| cpu1::aes256_cfb128 | ✅ PASS | token | - | mb_s_256k=6.1571 |  |
| cpu1::aes256_cfb128_dec | ✅ PASS | token | - | mb_s_256k=6.5210 |  |
| cpu1::aes256_cfb8 | ✅ PASS | token | - | mb_s_256k=0.3412 |  |
| cpu1::aes256_cfb8_dec | ✅ PASS | token | - | mb_s_256k=0.3216 |  |
| cpu1::aes256_ctr | ✅ PASS | token | - | mb_s_256k=13.0316 |  |
| cpu1::aes256_ecb | ✅ PASS | token | - | mb_s_256k=4.7981 |  |
| cpu1::aes256_ecb_dec | ✅ PASS | token | - | mb_s_256k=3.8917 |  |
| cpu1::aes256_ofb | ✅ PASS | token | - | mb_s_256k=6.2652 |  |
| cpu1::aes256_xts | ✅ PASS | token | - | mb_s_256k=5.1346 |  |
| cpu1::aes256_xts_dec | ✅ PASS | token | - | mb_s_256k=4.1443 |  |
| cpu1::sha256 | ✅ PASS | token | - | mb_s_step1k=5.9360, mb_s_step2k=11.0665, mb_s_step4k=18.8892, mb_s_step8k=28.4970, mb_s_step16k=30.7140, mb_s_step32k=36.2428, mb_s_step64k=40.3050, mb_s_step128k=43.2438, mb_s_step256k=44.7497 |  |
| cpu1::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=3.9105, mb_s_step2k=4.0322, mb_s_step4k=4.0926, mb_s_step8k=4.0991, mb_s_step16k=4.0993, mb_s_step32k=4.1047, mb_s_step64k=4.1071, mb_s_step128k=4.0991, mb_s_step256k=4.1083 |  |
| cpu1::sha512 | ✅ PASS | token | - | mb_s_step1k=47.7407, mb_s_step2k=51.5930, mb_s_step4k=93.8575, mb_s_step8k=144.5116, mb_s_step16k=179.6737, mb_s_step32k=204.9601, mb_s_step64k=221.4054, mb_s_step128k=233.4319, mb_s_step256k=237.2344 |  |
| cpu1::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=13.0459, mb_s_step2k=13.3563, mb_s_step4k=13.7927, mb_s_step8k=13.9922, mb_s_step16k=13.8364, mb_s_step32k=14.1196, mb_s_step64k=14.1455, mb_s_step128k=14.1401, mb_s_step256k=13.9179 |  |
| cpu1::sm3 | ✅ PASS | token | - | mb_s_step1k=5.6923, mb_s_step2k=11.2383, mb_s_step4k=21.9331, mb_s_step8k=29.4908, mb_s_step16k=30.2218, mb_s_step32k=36.5867, mb_s_step64k=40.6236, mb_s_step128k=42.6112, mb_s_step256k=44.6887 |  |
| cpu1::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=4.0153, mb_s_step2k=4.0727, mb_s_step4k=4.0822, mb_s_step8k=4.0998, mb_s_step16k=4.1045, mb_s_step32k=4.1078, mb_s_step64k=4.1085, mb_s_step128k=4.1095, mb_s_step256k=4.1100 |  |
| cpu1::sm4_ctr | ✅ PASS | token | - | mb_s_256k=9.4202 |  |
| cpu1::sm4_ctr_dec | ✅ PASS | token | - | mb_s_256k=9.4205 |  |
| cpu1::sm4_ecb | ✅ PASS | token | - | mb_s_256k=43.9618 |  |
| cpu1::sm4_ecb_dec | ✅ PASS | token | - | mb_s_256k=43.9544 |  |
| cpu1::sm4_gcm_dec | ✅ PASS | token | - | mb_s_256k=2.2452 |  |
| cpu1::sm4_gcm_enc | ✅ PASS | token | - | mb_s_256k=2.2453 |  |
| cpu1::trng0_throughput | ✅ PASS | token | - | mb_s_4k=0.0203 |  |
| cpu1::trng1_throughput | ✅ PASS | token | - | mb_s_32k=1.8675 |  |

## 汇总

OVERALL: PASS
