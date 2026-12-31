# perf_test 测试报告

- 工程: perf_test
- case: case_hw_ram
- 日期: 2026-12-27 01:04:31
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
| cpu1::aes128_cfb128 | ✅ PASS | token | - | mb_s_256k=10.9872 |  |
| cpu1::aes128_cfb128_dec | ✅ PASS | token | - | mb_s_256k=11.2421 |  |
| cpu1::aes128_cfb8 | ✅ PASS | token | - | mb_s_256k=0.6748 |  |
| cpu1::aes128_cfb8_dec | ✅ PASS | token | - | mb_s_256k=0.6764 |  |
| cpu1::aes128_ctr | ✅ PASS | token | - | mb_s_256k=16.7804 |  |
| cpu1::aes128_ecb | ✅ PASS | token | - | mb_s_256k=9.8137 |  |
| cpu1::aes128_ecb_dec | ✅ PASS | token | - | mb_s_256k=8.2599 |  |
| cpu1::aes128_ofb | ✅ PASS | token | - | mb_s_256k=11.5097 |  |
| cpu1::aes128_xts | ✅ PASS | token | - | mb_s_256k=9.9758 |  |
| cpu1::aes128_xts_dec | ✅ PASS | token | - | mb_s_256k=8.3897 |  |
| cpu1::aes256_cbc | ✅ PASS | token | - | mb_s_256k=11.4508 |  |
| cpu1::aes256_cbc_dec | ✅ PASS | token | - | mb_s_256k=7.4167 |  |
| cpu1::aes256_cfb128 | ✅ PASS | token | - | mb_s_256k=8.8484 |  |
| cpu1::aes256_cfb128_dec | ✅ PASS | token | - | mb_s_256k=8.9432 |  |
| cpu1::aes256_cfb8 | ✅ PASS | token | - | mb_s_256k=0.5497 |  |
| cpu1::aes256_cfb8_dec | ✅ PASS | token | - | mb_s_256k=0.5518 |  |
| cpu1::aes256_ctr | ✅ PASS | token | - | mb_s_256k=13.4055 |  |
| cpu1::aes256_ecb | ✅ PASS | token | - | mb_s_256k=8.1061 |  |
| cpu1::aes256_ecb_dec | ✅ PASS | token | - | mb_s_256k=5.8816 |  |
| cpu1::aes256_ofb | ✅ PASS | token | - | mb_s_256k=9.0946 |  |
| cpu1::aes256_xts | ✅ PASS | token | - | mb_s_256k=8.2604 |  |
| cpu1::aes256_xts_dec | ✅ PASS | token | - | mb_s_256k=5.9696 |  |
| cpu1::flash1_local_erase_sector | ✅ PASS | token | - | mb_s_4k=0.2351 |  |
| cpu1::flash1_local_read_sweep | ✅ PASS | token | - | mb_s_0k=21.3333, mb_s_1k=37.9259, mb_s_4k=45.0110 |  |
| cpu1::flash1_local_read_unaligned_sweep | ✅ PASS | token | - | mb_s_0k=21.3333, mb_s_1k=37.9259, mb_s_4k=44.5217 |  |
| cpu1::flash1_local_write_page | ✅ PASS | token | - | mb_s_4k=0.1669 |  |
| cpu1::flash1_local_write_unaligned_page | ✅ PASS | token | - | mb_s_4k=0.1670 |  |
| cpu1::sha256 | ✅ PASS | token | - | mb_s_step1k=31.9376, mb_s_step2k=47.0298, mb_s_step4k=61.6809, mb_s_step8k=60.5553, mb_s_step16k=67.8954, mb_s_step32k=72.3355, mb_s_step64k=74.7914, mb_s_step128k=75.9838, mb_s_step256k=76.4714 |  |
| cpu1::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=12.7353, mb_s_step2k=12.8100, mb_s_step4k=12.8489, mb_s_step8k=12.8951, mb_s_step16k=12.9180, mb_s_step32k=12.9199, mb_s_step64k=12.9358, mb_s_step128k=12.9384, mb_s_step256k=12.9403 |  |
| cpu1::sha512 | ✅ PASS | token | - | mb_s_step1k=69.5711, mb_s_step2k=133.0680, mb_s_step4k=201.3395, mb_s_step8k=251.5777, mb_s_step16k=287.7541, mb_s_step32k=309.8629, mb_s_step64k=322.4403, mb_s_step128k=328.9134, mb_s_step256k=332.2484 |  |
| cpu1::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=30.0108, mb_s_step2k=30.2044, mb_s_step4k=30.3232, mb_s_step8k=30.3829, mb_s_step16k=30.4147, mb_s_step32k=30.4288, mb_s_step64k=30.4394, mb_s_step128k=30.4394, mb_s_step256k=30.4429 |  |
| cpu1::sm3 | ✅ PASS | token | - | mb_s_step1k=32.3036, mb_s_step2k=47.4899, mb_s_step4k=62.0753, mb_s_step8k=60.5693, mb_s_step16k=67.9482, mb_s_step32k=72.3156, mb_s_step64k=74.7275, mb_s_step128k=75.9618, mb_s_step256k=76.4268 |  |
| cpu1::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=12.7477, mb_s_step2k=12.8163, mb_s_step4k=12.8521, mb_s_step8k=12.8963, mb_s_step16k=12.9192, mb_s_step32k=12.9307, mb_s_step64k=12.9358, mb_s_step128k=12.9390, mb_s_step256k=12.9403 |  |
| cpu1::sm4_ctr | ✅ PASS | token | - | mb_s_256k=20.8315 |  |
| cpu1::sm4_ctr_dec | ✅ PASS | token | - | mb_s_256k=20.8365 |  |
| cpu1::sm4_ecb | ✅ PASS | token | - | mb_s_256k=44.0208 |  |
| cpu1::sm4_ecb_dec | ✅ PASS | token | - | mb_s_256k=44.0282 |  |
| cpu1::sm4_gcm_dec | ✅ PASS | token | - | mb_s_256k=6.6519 |  |
| cpu1::sm4_gcm_enc | ✅ PASS | token | - | mb_s_256k=6.6440 |  |
| cpu1::trng0_throughput | ✅ PASS | token | - | mb_s_4k=0.0203 |  |
| cpu1::trng1_throughput | ✅ PASS | token | - | mb_s_32k=5.6167 |  |

## 汇总

OVERALL: PASS
