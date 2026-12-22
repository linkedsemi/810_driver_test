# perf_test 测试报告

- 工程: perf_test
- case: case_hw_ram
- 日期: 2026-12-21 13:54:53
- 板级: ls1028_evb@ram（cpu1 / cpu2）
- 环境: 无外部接线（TRNG/crypto/DMA/flash 片内或板载）
- 内存兜底: 不适用（本工程无内存兜底）
- 结果: PASS (43/43)
- 核执行标记: TGT_EXECUTION=SUCCESSFUL

## 测试项结果

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| cpu1::aes128_cbc | ✅ PASS | token | - | mb_s_256k=13.8254 |  |
| cpu1::aes128_cbc_dec | ✅ PASS | token | - | mb_s_256k=10.8306 |  |
| cpu1::aes128_cfb128 | ✅ PASS | token | - | mb_s_256k=11.0024 |  |
| cpu1::aes128_cfb128_dec | ✅ PASS | token | - | mb_s_256k=11.2421 |  |
| cpu1::aes128_cfb8 | ✅ PASS | token | - | mb_s_256k=0.6746 |  |
| cpu1::aes128_cfb8_dec | ✅ PASS | token | - | mb_s_256k=0.6764 |  |
| cpu1::aes128_ctr | ✅ PASS | token | - | mb_s_256k=16.7804 |  |
| cpu1::aes128_ecb | ✅ PASS | token | - | mb_s_256k=9.7914 |  |
| cpu1::aes128_ecb_dec | ✅ PASS | token | - | mb_s_256k=8.2440 |  |
| cpu1::aes128_ofb | ✅ PASS | token | - | mb_s_256k=11.4819 |  |
| cpu1::aes128_xts | ✅ PASS | token | - | mb_s_256k=9.9758 |  |
| cpu1::aes128_xts_dec | ✅ PASS | token | - | mb_s_256k=8.3897 |  |
| cpu1::aes256_cbc | ✅ PASS | token | - | mb_s_256k=11.4503 |  |
| cpu1::aes256_cbc_dec | ✅ PASS | token | - | mb_s_256k=7.4167 |  |
| cpu1::aes256_cfb128 | ✅ PASS | token | - | mb_s_256k=8.8484 |  |
| cpu1::aes256_cfb128_dec | ✅ PASS | token | - | mb_s_256k=8.9432 |  |
| cpu1::aes256_cfb8 | ✅ PASS | token | - | mb_s_256k=0.5497 |  |
| cpu1::aes256_cfb8_dec | ✅ PASS | token | - | mb_s_256k=0.5518 |  |
| cpu1::aes256_ctr | ✅ PASS | token | - | mb_s_256k=13.4055 |  |
| cpu1::aes256_ecb | ✅ PASS | token | - | mb_s_256k=8.1179 |  |
| cpu1::aes256_ecb_dec | ✅ PASS | token | - | mb_s_256k=5.8878 |  |
| cpu1::aes256_ofb | ✅ PASS | token | - | mb_s_256k=9.1000 |  |
| cpu1::aes256_xts | ✅ PASS | token | - | mb_s_256k=8.2604 |  |
| cpu1::aes256_xts_dec | ✅ PASS | token | - | mb_s_256k=5.9696 |  |
| cpu1::flash1_local_erase_sector | ✅ PASS | token | - | mb_s_4k=0.2352 |  |
| cpu1::flash1_local_read_sweep | ✅ PASS | token | - | mb_s_0k=25.6000, mb_s_1k=40.9600, mb_s_4k=45.5111 |  |
| cpu1::flash1_local_read_unaligned_sweep | ✅ PASS | token | - | mb_s_0k=25.6000, mb_s_1k=40.9600, mb_s_4k=45.5111 |  |
| cpu1::flash1_local_write_page | ✅ PASS | token | - | mb_s_4k=0.1672 |  |
| cpu1::flash1_local_write_unaligned_page | ✅ PASS | token | - | mb_s_4k=0.1672 |  |
| cpu1::sha256 | ✅ PASS | token | - | mb_s_step1k=32.2084, mb_s_step2k=47.5329, mb_s_step4k=62.0459, mb_s_step8k=60.7659, mb_s_step16k=68.1247, mb_s_step32k=72.5357, mb_s_step64k=74.9411, mb_s_step128k=76.1161, mb_s_step256k=76.5607 |  |
| cpu1::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=12.6658, mb_s_step2k=12.7763, mb_s_step4k=12.8408, mb_s_step8k=12.8951, mb_s_step16k=12.9224, mb_s_step32k=12.9262, mb_s_step64k=12.9435, mb_s_step128k=12.9467, mb_s_step256k=12.9486 |  |
| cpu1::sha512 | ✅ PASS | token | - | mb_s_step1k=67.8778, mb_s_step2k=130.6800, mb_s_step4k=200.2628, mb_s_step8k=250.8555, mb_s_step16k=287.4386, mb_s_step32k=309.8629, mb_s_step64k=322.4403, mb_s_step128k=328.9134, mb_s_step256k=332.2484 |  |
| cpu1::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=29.9696, mb_s_step2k=30.4571, mb_s_step4k=30.7068, mb_s_step8k=30.8296, mb_s_step16k=30.8950, mb_s_step32k=30.9241, mb_s_step64k=30.9387, mb_s_step128k=30.9424, mb_s_step256k=30.9497 |  |
| cpu1::sm3 | ✅ PASS | token | - | mb_s_step1k=32.2877, mb_s_step2k=47.5243, mb_s_step4k=62.1047, mb_s_step8k=60.8788, mb_s_step16k=68.2667, mb_s_step32k=72.6161, mb_s_step64k=75.0484, mb_s_step128k=76.2047, mb_s_step256k=76.6503 |  |
| cpu1::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=12.6959, mb_s_step2k=12.7913, mb_s_step4k=12.8489, mb_s_step8k=12.8995, mb_s_step16k=12.9250, mb_s_step32k=12.9377, mb_s_step64k=12.9441, mb_s_step128k=12.9473, mb_s_step256k=12.9486 |  |
| cpu1::sm4_ctr | ✅ PASS | token | - | mb_s_256k=20.8299 |  |
| cpu1::sm4_ctr_dec | ✅ PASS | token | - | mb_s_256k=20.8348 |  |
| cpu1::sm4_ecb | ✅ PASS | token | - | mb_s_256k=44.0208 |  |
| cpu1::sm4_ecb_dec | ✅ PASS | token | - | mb_s_256k=44.0208 |  |
| cpu1::sm4_gcm_dec | ✅ PASS | token | - | mb_s_256k=6.6517 |  |
| cpu1::sm4_gcm_enc | ✅ PASS | token | - | mb_s_256k=6.6440 |  |
| cpu1::trng0_throughput | ✅ PASS | token | - | mb_s_4k=0.0203 |  |
| cpu1::trng1_throughput | ✅ PASS | token | - | mb_s_32k=5.0740 |  |

## 汇总

OVERALL: PASS
