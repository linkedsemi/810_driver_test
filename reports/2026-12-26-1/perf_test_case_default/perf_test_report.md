# perf_test 测试报告

- 工程: perf_test
- case: case_default
- 日期: 2026-12-27 01:15:00
- 板级: ls1028_evb@ram（cpu1 / cpu2）
- 环境: 无外部接线（TRNG/crypto/DMA/flash 片内或板载）
- 内存兜底: 不适用（本工程无内存兜底）
- 结果: PASS (84/84)
- 核执行标记: CTRL_EXECUTION=SUCCESSFUL, TGT_EXECUTION=SUCCESSFUL

## 测试项结果

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| cpu2::aes128_cbc | ✅ PASS | token | - | mb_s_128k=13.8437 |  |
| cpu2::aes128_cbc_dec | ✅ PASS | token | - | mb_s_128k=10.8414 |  |
| cpu2::aes128_cfb128 | ✅ PASS | token | - | mb_s_128k=10.6200 |  |
| cpu2::aes128_cfb128_dec | ✅ PASS | token | - | mb_s_128k=11.2412 |  |
| cpu2::aes128_cfb8 | ✅ PASS | token | - | mb_s_128k=0.6680 |  |
| cpu2::aes128_cfb8_dec | ✅ PASS | token | - | mb_s_128k=0.6731 |  |
| cpu2::aes128_ctr | ✅ PASS | token | - | mb_s_128k=16.7761 |  |
| cpu2::aes128_ecb | ✅ PASS | token | - | mb_s_128k=9.8049 |  |
| cpu2::aes128_ecb_dec | ✅ PASS | token | - | mb_s_128k=8.2430 |  |
| cpu2::aes128_ofb | ✅ PASS | token | - | mb_s_128k=11.3738 |  |
| cpu2::aes128_xts | ✅ PASS | token | - | mb_s_128k=9.6689 |  |
| cpu2::aes128_xts_dec | ✅ PASS | token | - | mb_s_128k=8.1335 |  |
| cpu2::aes256_cbc | ✅ PASS | token | - | mb_s_128k=11.4634 |  |
| cpu2::aes256_cbc_dec | ✅ PASS | token | - | mb_s_128k=7.4220 |  |
| cpu2::aes256_cfb128 | ✅ PASS | token | - | mb_s_128k=8.6877 |  |
| cpu2::aes256_cfb128_dec | ✅ PASS | token | - | mb_s_128k=8.9304 |  |
| cpu2::aes256_cfb8 | ✅ PASS | token | - | mb_s_128k=0.5464 |  |
| cpu2::aes256_cfb8_dec | ✅ PASS | token | - | mb_s_128k=0.5484 |  |
| cpu2::aes256_ctr | ✅ PASS | token | - | mb_s_128k=13.4034 |  |
| cpu2::aes256_ecb | ✅ PASS | token | - | mb_s_128k=8.0769 |  |
| cpu2::aes256_ecb_dec | ✅ PASS | token | - | mb_s_128k=5.8787 |  |
| cpu2::aes256_ofb | ✅ PASS | token | - | mb_s_128k=9.1422 |  |
| cpu2::aes256_xts | ✅ PASS | token | - | mb_s_128k=8.2440 |  |
| cpu2::aes256_xts_dec | ✅ PASS | token | - | mb_s_128k=5.9594 |  |
| cpu2::flash1_erase_sector | ✅ PASS | token | - | mb_s_4k=0.2315 |  |
| cpu2::flash1_read_sweep | ✅ PASS | token | - | mb_s_0k=2.3486, mb_s_1k=8.1270, mb_s_4k=22.0215 |  |
| cpu2::flash1_read_unaligned_sweep | ✅ PASS | token | - | mb_s_0k=2.2857, mb_s_1k=7.6418, mb_s_4k=21.3333 |  |
| cpu2::flash1_write_page | ✅ PASS | token | - | mb_s_4k=0.1581 |  |
| cpu2::flash1_write_unaligned_page | ✅ PASS | token | - | mb_s_4k=0.0399 |  |
| cpu2::flash2_erase_sector | ✅ PASS | token | - | mb_s_4k=0.2157 |  |
| cpu2::flash2_read_aligned_sweep | ✅ PASS | token | - | mb_s_0k=7.7576, mb_s_1k=15.7538, mb_s_4k=21.2228 |  |
| cpu2::flash2_read_unaligned_sweep | ✅ PASS | token | - | mb_s_0k=7.7576, mb_s_1k=15.7538, mb_s_4k=21.2228 |  |
| cpu2::flash2_write_aligned_page | ✅ PASS | token | - | mb_s_4k=0.5796 |  |
| cpu2::flash2_write_unaligned_page | ✅ PASS | token | - | mb_s_4k=0.5798 |  |
| cpu2::mem2mem | ✅ PASS | token | - | mb_s_1k=25.6000, mb_s_4k=26.2564, mb_s_16k=26.4685 |  |
| cpu2::sha256 | ✅ PASS | token | - | mb_s_step1k=33.0406, mb_s_step2k=48.1705, mb_s_step4k=62.5045, mb_s_step8k=61.0205, mb_s_step16k=68.0187, mb_s_step32k=72.2160, mb_s_step64k=74.5151, mb_s_step128k=75.6330 |  |
| cpu2::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=12.6762, mb_s_step2k=12.7925, mb_s_step4k=12.8364, mb_s_step8k=12.8868, mb_s_step16k=12.9122, mb_s_step32k=12.9250, mb_s_step64k=12.9313, mb_s_step128k=12.9339 |  |
| cpu2::sha512 | ✅ PASS | token | - | mb_s_step1k=70.4688, mb_s_step2k=121.9274, mb_s_step4k=183.3175, mb_s_step8k=233.2242, mb_s_step16k=270.2515, mb_s_step32k=294.5438, mb_s_step64k=306.9602, mb_s_step128k=314.3213 |  |
| cpu2::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=31.8677, mb_s_step2k=32.1807, mb_s_step4k=32.3555, mb_s_step8k=32.4918, mb_s_step16k=32.5160, mb_s_step32k=32.5726, mb_s_step64k=32.5483, mb_s_step128k=32.5888 |  |
| cpu2::sm3 | ✅ PASS | token | - | mb_s_step1k=32.9990, mb_s_step2k=48.1528, mb_s_step4k=62.4747, mb_s_step8k=60.9921, mb_s_step16k=68.0187, mb_s_step32k=72.1762, mb_s_step64k=74.4304, mb_s_step128k=75.5894 |  |
| cpu2::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=12.7713, mb_s_step2k=12.8238, mb_s_step4k=12.8527, mb_s_step8k=12.8944, mb_s_step16k=12.9160, mb_s_step32k=12.9262, mb_s_step64k=12.9313, mb_s_step128k=12.9339 |  |
| cpu2::sm4_ctr | ✅ PASS | token | - | mb_s_128k=20.8315 |  |
| cpu2::sm4_ctr_dec | ✅ PASS | token | - | mb_s_128k=20.8348 |  |
| cpu2::sm4_ecb | ✅ PASS | token | - | mb_s_128k=44.0134 |  |
| cpu2::sm4_ecb_dec | ✅ PASS | token | - | mb_s_128k=44.0134 |  |
| cpu2::sm4_gcm_dec | ✅ PASS | token | - | mb_s_128k=6.7577 |  |
| cpu2::sm4_gcm_enc | ✅ PASS | token | - | mb_s_128k=6.7573 |  |
| cpu2::spif_erase_sector | ✅ PASS | token | - | mb_s_4k=0.0818 |  |
| cpu2::spif_read_aligned_sweep | ✅ PASS | token | - | mb_s_0k=6.4000, mb_s_1k=14.4225, mb_s_4k=20.8980 |  |
| cpu2::spif_read_unaligned_sweep | ✅ PASS | token | - | mb_s_0k=2.2857, mb_s_1k=7.2624, mb_s_4k=15.3985 |  |
| cpu2::spif_write_aligned_page | ✅ PASS | token | - | mb_s_4k=0.5158 |  |
| cpu2::spif_write_unaligned_page | ✅ PASS | token | - | mb_s_4k=0.5158 |  |
| cpu1::p256_keygen | ✅ PASS | token | - | ops_s=385.65 |  |
| cpu1::p256_sign | ✅ PASS | token | - | ops_s=263.99 |  |
| cpu1::p256_verify | ✅ PASS | token | - | ops_s=316.26 |  |
| cpu1::p384_keygen | ✅ PASS | token | - | ops_s=177.90 |  |
| cpu1::p384_sign | ✅ PASS | token | - | ops_s=135.43 |  |
| cpu1::p384_verify | ✅ PASS | token | - | ops_s=163.53 |  |
| cpu1::rsa2048_decrypt | ✅ PASS | token | - | ops_s=12.95 |  |
| cpu1::rsa2048_encrypt | ✅ PASS | token | - | ops_s=205.13 |  |
| cpu1::rsa2048_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa2048_sign | ✅ PASS | token | - | ops_s=12.93 |  |
| cpu1::rsa2048_verify | ✅ PASS | token | - | ops_s=1090.51 |  |
| cpu1::rsa3072_decrypt | ✅ PASS | token | - | ops_s=4.43 |  |
| cpu1::rsa3072_encrypt | ✅ PASS | token | - | ops_s=169.12 |  |
| cpu1::rsa3072_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa3072_sign | ✅ PASS | token | - | ops_s=4.41 |  |
| cpu1::rsa3072_verify | ✅ PASS | token | - | ops_s=679.35 |  |
| cpu1::rsa4096_decrypt | ✅ PASS | token | - | ops_s=1.94 |  |
| cpu1::rsa4096_encrypt | ✅ PASS | token | - | ops_s=81.35 |  |
| cpu1::rsa4096_keygen | ✅ PASS | token | - | - |  |
| cpu1::rsa4096_sign | ✅ PASS | token | - | ops_s=1.94 |  |
| cpu1::rsa4096_verify | ✅ PASS | token | - | ops_s=453.51 |  |
| cpu1::sha256 | ✅ PASS | token | - | mb_s_step1k=3.3036, mb_s_step2k=3.9126, mb_s_step4k=4.0285, mb_s_step8k=4.1094, mb_s_step16k=4.1615, mb_s_step32k=4.1833 |  |
| cpu1::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=3.2972, mb_s_step2k=3.8940, mb_s_step4k=4.0610, mb_s_step8k=4.1202, mb_s_step16k=4.1679, mb_s_step32k=4.1563 |  |
| cpu1::sha512 | ✅ PASS | token | - | mb_s_step1k=3.8245, mb_s_step2k=4.5423, mb_s_step4k=4.7421, mb_s_step8k=4.9098, mb_s_step16k=4.9746, mb_s_step32k=5.0787 |  |
| cpu1::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=3.7838, mb_s_step2k=4.5753, mb_s_step4k=4.7739, mb_s_step8k=4.8864, mb_s_step16k=5.0089, mb_s_step32k=4.9982 |  |
| cpu1::sm2_keygen | ✅ PASS | token | - | ops_s=316.16 |  |
| cpu1::sm2_sign | ✅ PASS | token | - | ops_s=228.31 |  |
| cpu1::sm2_verify | ✅ PASS | token | - | ops_s=413.56 |  |
| cpu1::sm3 | ✅ PASS | token | - | mb_s_step1k=1.6948, mb_s_step2k=1.8438, mb_s_step4k=1.8749, mb_s_step8k=1.8929, mb_s_step16k=1.9070, mb_s_step32k=1.9061 |  |
| cpu1::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=1.6991, mb_s_step2k=1.8488, mb_s_step4k=1.8765, mb_s_step8k=1.8943, mb_s_step16k=1.9097, mb_s_step32k=1.9104 |  |
| cpu1::trng0_throughput | ✅ PASS | token | - | mb_s_4k=0.0203 |  |
| cpu1::trng1_throughput | ✅ PASS | token | - | mb_s_32k=1.4117 |  |

## 汇总

OVERALL: PASS
