# perf_test 测试报告

- 工程: perf_test
- case: case_default
- 日期: 2026-12-21 17:41:16
- 板级: ls1028_evb@ram（cpu1 / cpu2）
- 环境: 无外部接线（TRNG/crypto/DMA/flash 片内或板载）
- 内存兜底: 不适用（本工程无内存兜底）
- 结果: PASS (84/84)
- 核执行标记: CTRL_EXECUTION=SUCCESSFUL, TGT_EXECUTION=SUCCESSFUL

## 测试项结果

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| cpu2::aes128_cbc | ✅ PASS | token | - | mb_s_128k=13.7782 |  |
| cpu2::aes128_cbc_dec | ✅ PASS | token | - | mb_s_128k=10.8297 |  |
| cpu2::aes128_cfb128 | ✅ PASS | token | - | mb_s_128k=10.9108 |  |
| cpu2::aes128_cfb128_dec | ✅ PASS | token | - | mb_s_128k=11.2673 |  |
| cpu2::aes128_cfb8 | ✅ PASS | token | - | mb_s_128k=0.6854 |  |
| cpu2::aes128_cfb8_dec | ✅ PASS | token | - | mb_s_128k=0.6769 |  |
| cpu2::aes128_ctr | ✅ PASS | token | - | mb_s_128k=16.7761 |  |
| cpu2::aes128_ecb | ✅ PASS | token | - | mb_s_128k=9.7910 |  |
| cpu2::aes128_ecb_dec | ✅ PASS | token | - | mb_s_128k=7.5703 |  |
| cpu2::aes128_ofb | ✅ PASS | token | - | mb_s_128k=11.3807 |  |
| cpu2::aes128_xts | ✅ PASS | token | - | mb_s_128k=9.5687 |  |
| cpu2::aes128_xts_dec | ✅ PASS | token | - | mb_s_128k=8.1104 |  |
| cpu2::aes256_cbc | ✅ PASS | token | - | mb_s_128k=11.4493 |  |
| cpu2::aes256_cbc_dec | ✅ PASS | token | - | mb_s_128k=7.4161 |  |
| cpu2::aes256_cfb128 | ✅ PASS | token | - | mb_s_128k=8.8478 |  |
| cpu2::aes256_cfb128_dec | ✅ PASS | token | - | mb_s_128k=8.9469 |  |
| cpu2::aes256_cfb8 | ✅ PASS | token | - | mb_s_128k=0.5501 |  |
| cpu2::aes256_cfb8_dec | ✅ PASS | token | - | mb_s_128k=0.5518 |  |
| cpu2::aes256_ctr | ✅ PASS | token | - | mb_s_128k=13.4034 |  |
| cpu2::aes256_ecb | ✅ PASS | token | - | mb_s_128k=7.4190 |  |
| cpu2::aes256_ecb_dec | ✅ PASS | token | - | mb_s_128k=5.8808 |  |
| cpu2::aes256_ofb | ✅ PASS | token | - | mb_s_128k=9.1429 |  |
| cpu2::aes256_xts | ✅ PASS | token | - | mb_s_128k=8.1961 |  |
| cpu2::aes256_xts_dec | ✅ PASS | token | - | mb_s_128k=5.9687 |  |
| cpu2::flash1_erase_sector | ✅ PASS | token | - | mb_s_4k=0.2318 |  |
| cpu2::flash1_read_sweep | ✅ PASS | token | - | mb_s_0k=2.2655, mb_s_1k=7.9380, mb_s_4k=21.1134 |  |
| cpu2::flash1_read_unaligned_sweep | ✅ PASS | token | - | mb_s_0k=2.2069, mb_s_1k=7.3143, mb_s_4k=21.0051 |  |
| cpu2::flash1_write_page | ✅ PASS | token | - | mb_s_4k=0.1588 |  |
| cpu2::flash1_write_unaligned_page | ✅ PASS | token | - | mb_s_4k=0.0399 |  |
| cpu2::flash2_erase_sector | ✅ PASS | token | - | mb_s_4k=0.2163 |  |
| cpu2::flash2_read_aligned_sweep | ✅ PASS | token | - | mb_s_0k=8.0000, mb_s_1k=16.0000, mb_s_4k=21.4450 |  |
| cpu2::flash2_read_unaligned_sweep | ✅ PASS | token | - | mb_s_0k=8.0000, mb_s_1k=16.0000, mb_s_4k=21.4450 |  |
| cpu2::flash2_write_aligned_page | ✅ PASS | token | - | mb_s_4k=0.5831 |  |
| cpu2::flash2_write_unaligned_page | ✅ PASS | token | - | mb_s_4k=0.5750 |  |
| cpu2::mem2mem | ✅ PASS | token | - | mb_s_1k=24.9756, mb_s_4k=26.2564, mb_s_16k=26.4685 |  |
| cpu2::sha256 | ✅ PASS | token | - | mb_s_step1k=33.3177, mb_s_step2k=48.4734, mb_s_step4k=62.7139, mb_s_step8k=61.0774, mb_s_step16k=68.1956, mb_s_step32k=72.4155, mb_s_step64k=74.7701, mb_s_step128k=75.8958 |  |
| cpu2::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=12.6983, mb_s_step2k=12.8038, mb_s_step4k=12.8426, mb_s_step8k=12.8894, mb_s_step16k=12.9135, mb_s_step32k=12.9250, mb_s_step64k=12.9313, mb_s_step128k=12.9339 |  |
| cpu2::sha512 | ✅ PASS | token | - | mb_s_step1k=68.5882, mb_s_step2k=120.6924, mb_s_step4k=183.3175, mb_s_step8k=233.2242, mb_s_step16k=269.6955, mb_s_step32k=294.5438, mb_s_step64k=306.9602, mb_s_step128k=315.8361 |  |
| cpu2::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=31.3270, mb_s_step2k=31.7442, mb_s_step4k=31.9922, mb_s_step8k=31.9454, mb_s_step16k=32.1649, mb_s_step32k=32.0469, mb_s_step64k=32.2044, mb_s_step128k=32.2123 |  |
| cpu2::sm3 | ✅ PASS | token | - | mb_s_step1k=33.5652, mb_s_step2k=48.7982, mb_s_step4k=62.9549, mb_s_step8k=61.1914, mb_s_step16k=68.2667, mb_s_step32k=72.4555, mb_s_step64k=74.8555, mb_s_step128k=76.0278 |  |
| cpu2::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=12.7069, mb_s_step2k=12.7913, mb_s_step4k=12.8364, mb_s_step8k=12.8868, mb_s_step16k=12.9122, mb_s_step32k=12.9250, mb_s_step64k=12.9313, mb_s_step128k=12.9339 |  |
| cpu2::sm4_ctr | ✅ PASS | token | - | mb_s_128k=19.0539 |  |
| cpu2::sm4_ctr_dec | ✅ PASS | token | - | mb_s_128k=19.0539 |  |
| cpu2::sm4_ecb | ✅ PASS | token | - | mb_s_128k=44.0134 |  |
| cpu2::sm4_ecb_dec | ✅ PASS | token | - | mb_s_128k=44.0134 |  |
| cpu2::sm4_gcm_dec | ✅ PASS | token | - | mb_s_128k=6.6413 |  |
| cpu2::sm4_gcm_enc | ✅ PASS | token | - | mb_s_128k=6.6467 |  |
| cpu2::spif_erase_sector | ✅ PASS | token | - | mb_s_4k=0.0817 |  |
| cpu2::spif_read_aligned_sweep | ✅ PASS | token | - | mb_s_0k=6.2439, mb_s_1k=14.2222, mb_s_4k=20.7919 |  |
| cpu2::spif_read_unaligned_sweep | ✅ PASS | token | - | mb_s_0k=2.3486, mb_s_1k=7.3143, mb_s_4k=15.3985 |  |
| cpu2::spif_write_aligned_page | ✅ PASS | token | - | mb_s_4k=0.8641 |  |
| cpu2::spif_write_unaligned_page | ✅ PASS | token | - | mb_s_4k=0.8640 |  |
| cpu1::p256_keygen | ✅ PASS | token | - | ops_s=388.20 |  |
| cpu1::p256_sign | ✅ PASS | token | - | ops_s=265.53 |  |
| cpu1::p256_verify | ✅ PASS | token | - | ops_s=322.58 |  |
| cpu1::p384_keygen | ✅ PASS | token | - | ops_s=177.43 |  |
| cpu1::p384_sign | ✅ PASS | token | - | ops_s=135.43 |  |
| cpu1::p384_verify | ✅ PASS | token | - | ops_s=165.18 |  |
| cpu1::rsa2048_decrypt | ✅ PASS | token | - | ops_s=12.58 |  |
| cpu1::rsa2048_encrypt | ✅ PASS | token | - | ops_s=230.26 |  |
| cpu1::rsa2048_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa2048_sign | ✅ PASS | token | - | ops_s=12.77 |  |
| cpu1::rsa2048_verify | ✅ PASS | token | - | ops_s=1100.11 |  |
| cpu1::rsa3072_decrypt | ✅ PASS | token | - | ops_s=4.40 |  |
| cpu1::rsa3072_encrypt | ✅ PASS | token | - | ops_s=138.48 |  |
| cpu1::rsa3072_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa3072_sign | ✅ PASS | token | - | ops_s=4.39 |  |
| cpu1::rsa3072_verify | ✅ PASS | token | - | ops_s=683.53 |  |
| cpu1::rsa4096_decrypt | ✅ PASS | token | - | ops_s=1.94 |  |
| cpu1::rsa4096_encrypt | ✅ PASS | token | - | ops_s=108.64 |  |
| cpu1::rsa4096_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa4096_sign | ✅ PASS | token | - | ops_s=1.93 |  |
| cpu1::rsa4096_verify | ✅ PASS | token | - | ops_s=455.58 |  |
| cpu1::sha256 | ✅ PASS | token | - | mb_s_step1k=3.3176, mb_s_step2k=3.8456, mb_s_step4k=3.9995, mb_s_step8k=4.0746, mb_s_step16k=4.0756, mb_s_step32k=4.1447 |  |
| cpu1::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=3.3287, mb_s_step2k=3.8637, mb_s_step4k=4.0137, mb_s_step8k=4.0797, mb_s_step16k=4.1088, mb_s_step32k=4.1218 |  |
| cpu1::sha512 | ✅ PASS | token | - | mb_s_step1k=3.9437, mb_s_step2k=4.6852, mb_s_step4k=4.8096, mb_s_step8k=4.9581, mb_s_step16k=5.0662, mb_s_step32k=5.0630 |  |
| cpu1::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=3.9584, mb_s_step2k=4.6778, mb_s_step4k=4.8689, mb_s_step8k=4.9551, mb_s_step16k=5.0350, mb_s_step32k=5.0756 |  |
| cpu1::sm2_keygen | ✅ PASS | token | - | ops_s=315.26 |  |
| cpu1::sm2_sign | ✅ PASS | token | - | ops_s=228.47 |  |
| cpu1::sm2_verify | ✅ PASS | token | - | ops_s=413.39 |  |
| cpu1::sm3 | ✅ PASS | token | - | mb_s_step1k=1.7004, mb_s_step2k=1.8408, mb_s_step4k=1.8722, mb_s_step8k=1.8865, mb_s_step16k=1.9017, mb_s_step32k=1.9026 |  |
| cpu1::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=1.6977, mb_s_step2k=1.8480, mb_s_step4k=1.8786, mb_s_step8k=1.8873, mb_s_step16k=1.9049, mb_s_step32k=1.9042 |  |
| cpu1::trng0_throughput | ✅ PASS | token | - | mb_s_4k=0.0203 |  |
| cpu1::trng1_throughput | ✅ PASS | token | - | mb_s_32k=1.4724 |  |

## 汇总

OVERALL: PASS
