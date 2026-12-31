# perf_test 测试报告

- 工程: perf_test
- case: case_hw_xip
- 日期: 2026-12-27 00:55:14
- 板级: ls1028_evb@ram（cpu1 / cpu2）
- 环境: 无外部接线（TRNG/crypto/DMA/flash 片内或板载）
- 内存兜底: 不适用（本工程无内存兜底）
- 结果: PASS (38/38)
- 核执行标记: TGT_EXECUTION=SUCCESSFUL

## 测试项结果

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| cpu1::aes128_cbc | ✅ PASS | token | - | mb_s_256k=9.8990 |  |
| cpu1::aes128_cbc_dec | ✅ PASS | token | - | mb_s_256k=8.2641 |  |
| cpu1::aes128_cfb128 | ✅ PASS | token | - | mb_s_256k=7.0408 |  |
| cpu1::aes128_cfb128_dec | ✅ PASS | token | - | mb_s_256k=7.4933 |  |
| cpu1::aes128_cfb8 | ✅ PASS | token | - | mb_s_256k=0.3891 |  |
| cpu1::aes128_cfb8_dec | ✅ PASS | token | - | mb_s_256k=0.3915 |  |
| cpu1::aes128_ctr | ✅ PASS | token | - | mb_s_256k=16.1987 |  |
| cpu1::aes128_ecb | ✅ PASS | token | - | mb_s_256k=5.4536 |  |
| cpu1::aes128_ecb_dec | ✅ PASS | token | - | mb_s_256k=4.8655 |  |
| cpu1::aes128_ofb | ✅ PASS | token | - | mb_s_256k=7.1573 |  |
| cpu1::aes128_xts | ✅ PASS | token | - | mb_s_256k=5.6911 |  |
| cpu1::aes128_xts_dec | ✅ PASS | token | - | mb_s_256k=5.1368 |  |
| cpu1::aes256_cbc | ✅ PASS | token | - | mb_s_256k=8.6118 |  |
| cpu1::aes256_cbc_dec | ✅ PASS | token | - | mb_s_256k=6.1160 |  |
| cpu1::aes256_cfb128 | ✅ PASS | token | - | mb_s_256k=6.1729 |  |
| cpu1::aes256_cfb128_dec | ✅ PASS | token | - | mb_s_256k=6.5208 |  |
| cpu1::aes256_cfb8 | ✅ PASS | token | - | mb_s_256k=0.3398 |  |
| cpu1::aes256_cfb8_dec | ✅ PASS | token | - | mb_s_256k=0.3487 |  |
| cpu1::aes256_ctr | ✅ PASS | token | - | mb_s_256k=13.0316 |  |
| cpu1::aes256_ecb | ✅ PASS | token | - | mb_s_256k=4.8039 |  |
| cpu1::aes256_ecb_dec | ✅ PASS | token | - | mb_s_256k=3.8940 |  |
| cpu1::aes256_ofb | ✅ PASS | token | - | mb_s_256k=6.2649 |  |
| cpu1::aes256_xts | ✅ PASS | token | - | mb_s_256k=5.1376 |  |
| cpu1::aes256_xts_dec | ✅ PASS | token | - | mb_s_256k=4.1422 |  |
| cpu1::sha256 | ✅ PASS | token | - | mb_s_step1k=6.6418, mb_s_step2k=13.0882, mb_s_step4k=23.9445, mb_s_step8k=32.1255, mb_s_step16k=38.9805, mb_s_step32k=40.1692, mb_s_step64k=44.3860, mb_s_step128k=47.4555, mb_s_step256k=49.2567 |  |
| cpu1::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=3.7544, mb_s_step2k=3.8504, mb_s_step4k=3.8668, mb_s_step8k=3.8802, mb_s_step16k=3.8918, mb_s_step32k=3.8940, mb_s_step64k=3.8958, mb_s_step128k=3.8964, mb_s_step256k=3.8970 |  |
| cpu1::sha512 | ✅ PASS | token | - | mb_s_step1k=26.8976, mb_s_step2k=40.5984, mb_s_step4k=90.9275, mb_s_step8k=161.4187, mb_s_step16k=192.7529, mb_s_step32k=217.9086, mb_s_step64k=225.2096, mb_s_step128k=234.8961, mb_s_step256k=238.0963 |  |
| cpu1::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=14.2191, mb_s_step2k=14.6163, mb_s_step4k=15.2144, mb_s_step8k=15.3570, mb_s_step16k=15.7029, mb_s_step32k=15.7652, mb_s_step64k=15.8616, mb_s_step128k=15.8357, mb_s_step256k=15.8616 |  |
| cpu1::sm3 | ✅ PASS | token | - | mb_s_step1k=6.0653, mb_s_step2k=11.9750, mb_s_step4k=23.0740, mb_s_step8k=32.3355, mb_s_step16k=38.6871, mb_s_step32k=41.0177, mb_s_step64k=44.8877, mb_s_step128k=47.1482, mb_s_step256k=49.2474 |  |
| cpu1::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=3.7510, mb_s_step2k=3.8160, mb_s_step4k=3.8527, mb_s_step8k=3.8746, mb_s_step16k=3.8909, mb_s_step32k=3.8937, mb_s_step64k=3.8955, mb_s_step128k=3.8862, mb_s_step256k=3.8949 |  |
| cpu1::sm4_ctr | ✅ PASS | token | - | mb_s_256k=9.4195 |  |
| cpu1::sm4_ctr_dec | ✅ PASS | token | - | mb_s_256k=9.4198 |  |
| cpu1::sm4_ecb | ✅ PASS | token | - | mb_s_256k=43.9544 |  |
| cpu1::sm4_ecb_dec | ✅ PASS | token | - | mb_s_256k=43.9618 |  |
| cpu1::sm4_gcm_dec | ✅ PASS | token | - | mb_s_256k=2.2448 |  |
| cpu1::sm4_gcm_enc | ✅ PASS | token | - | mb_s_256k=2.2456 |  |
| cpu1::trng0_throughput | ✅ PASS | token | - | mb_s_4k=0.0203 |  |
| cpu1::trng1_throughput | ✅ PASS | token | - | mb_s_32k=2.1571 |  |

## 汇总

OVERALL: PASS
