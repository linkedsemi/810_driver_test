# perf_test 测试报告

- 工程: perf_test
- case: case_hw_ram
- 日期: 2026-12-04 12:20:19
- 板级: lsqsh_evb@2os（cpu1 / cpu2）
- 环境: 无外部接线（TRNG/crypto/DMA/flash 片内或板载）
- 内存兜底: 不适用（本工程无内存兜底）
- 结果: PASS (38/38)
- 核执行标记: TGT_EXECUTION=SUCCESSFUL

## 测试项结果

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| cpu1::aes128_cbc | ✅ PASS | token | - | mb_s_256k=13.8254 |  |
| cpu1::aes128_cbc_dec | ✅ PASS | token | - | mb_s_256k=10.8306 |  |
| cpu1::aes128_cfb128 | ✅ PASS | token | - | mb_s_256k=10.9473 |  |
| cpu1::aes128_cfb128_dec | ✅ PASS | token | - | mb_s_256k=11.2682 |  |
| cpu1::aes128_cfb8 | ✅ PASS | token | - | mb_s_256k=0.6459 |  |
| cpu1::aes128_cfb8_dec | ✅ PASS | token | - | mb_s_256k=0.6494 |  |
| cpu1::aes128_ctr | ✅ PASS | token | - | mb_s_256k=16.7804 |  |
| cpu1::aes128_ecb | ✅ PASS | token | - | mb_s_256k=9.7695 |  |
| cpu1::aes128_ecb_dec | ✅ PASS | token | - | mb_s_256k=8.2420 |  |
| cpu1::aes128_ofb | ✅ PASS | token | - | mb_s_256k=11.5112 |  |
| cpu1::aes128_xts | ✅ PASS | token | - | mb_s_256k=9.9391 |  |
| cpu1::aes128_xts_dec | ✅ PASS | token | - | mb_s_256k=8.3926 |  |
| cpu1::aes256_cbc | ✅ PASS | token | - | mb_s_256k=11.4508 |  |
| cpu1::aes256_cbc_dec | ✅ PASS | token | - | mb_s_256k=7.4167 |  |
| cpu1::aes256_cfb128 | ✅ PASS | token | - | mb_s_256k=8.8475 |  |
| cpu1::aes256_cfb128_dec | ✅ PASS | token | - | mb_s_256k=8.9441 |  |
| cpu1::aes256_cfb8 | ✅ PASS | token | - | mb_s_256k=0.5295 |  |
| cpu1::aes256_cfb8_dec | ✅ PASS | token | - | mb_s_256k=0.5269 |  |
| cpu1::aes256_ctr | ✅ PASS | token | - | mb_s_256k=13.4062 |  |
| cpu1::aes256_ecb | ✅ PASS | token | - | mb_s_256k=8.1139 |  |
| cpu1::aes256_ecb_dec | ✅ PASS | token | - | mb_s_256k=5.8853 |  |
| cpu1::aes256_ofb | ✅ PASS | token | - | mb_s_256k=9.1000 |  |
| cpu1::aes256_xts | ✅ PASS | token | - | mb_s_256k=8.2503 |  |
| cpu1::aes256_xts_dec | ✅ PASS | token | - | mb_s_256k=5.9651 |  |
| cpu1::sha256 | ✅ PASS | token | - | mb_s_step1k=33.0406, mb_s_step2k=48.1794, mb_s_step4k=62.6389, mb_s_step8k=61.0489, mb_s_step16k=68.2844, mb_s_step32k=72.5960, mb_s_step64k=74.9411, mb_s_step128k=76.0940, mb_s_step256k=76.5384 |  |
| cpu1::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=12.7285, mb_s_step2k=12.8044, mb_s_step4k=12.8502, mb_s_step8k=12.8957, mb_s_step16k=12.9186, mb_s_step32k=12.9301, mb_s_step64k=12.9358, mb_s_step128k=12.9384, mb_s_step256k=12.9396 |  |
| cpu1::sha512 | ✅ PASS | token | - | mb_s_step1k=67.4933, mb_s_step2k=130.6800, mb_s_step4k=200.5692, mb_s_step8k=251.0958, mb_s_step16k=287.4386, mb_s_step32k=309.8629, mb_s_step64k=322.0442, mb_s_step128k=328.9134, mb_s_step256k=332.2484 |  |
| cpu1::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=30.4182, mb_s_step2k=30.9570, mb_s_step4k=31.1928, mb_s_step8k=31.3157, mb_s_step16k=31.3719, mb_s_step32k=31.4020, mb_s_step64k=31.4171, mb_s_step128k=31.4246, mb_s_step256k=31.4284 |  |
| cpu1::sm3 | ✅ PASS | token | - | mb_s_step1k=33.3347, mb_s_step2k=48.4197, mb_s_step4k=62.7739, mb_s_step8k=61.0489, mb_s_step16k=68.3022, mb_s_step32k=72.5759, mb_s_step64k=74.9411, mb_s_step128k=76.0940, mb_s_step256k=76.5384 |  |
| cpu1::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=12.7403, mb_s_step2k=12.8100, mb_s_step4k=12.8533, mb_s_step8k=12.8976, mb_s_step16k=12.9192, mb_s_step32k=12.9307, mb_s_step64k=12.9256, mb_s_step128k=12.9390, mb_s_step256k=12.9403 |  |
| cpu1::sm4_ctr | ✅ PASS | token | - | mb_s_256k=20.8365 |  |
| cpu1::sm4_ctr_dec | ✅ PASS | token | - | mb_s_256k=20.8365 |  |
| cpu1::sm4_ecb | ✅ PASS | token | - | mb_s_256k=44.0208 |  |
| cpu1::sm4_ecb_dec | ✅ PASS | token | - | mb_s_256k=44.0208 |  |
| cpu1::sm4_gcm_dec | ✅ PASS | token | - | mb_s_256k=6.6517 |  |
| cpu1::sm4_gcm_enc | ✅ PASS | token | - | mb_s_256k=6.6436 |  |
| cpu1::trng0_throughput | ✅ PASS | token | - | mb_s_4k=0.1212 |  |
| cpu1::trng1_throughput | ✅ PASS | token | - | mb_s_32k=5.2818 |  |

## 汇总

OVERALL: PASS
