# perf_test 测试报告

- 工程: perf_test
- case: case_hw_ram
- 日期: 2026-12-09 17:31:04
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
| cpu1::aes128_cfb128 | ✅ PASS | token | - | mb_s_256k=11.0483 |  |
| cpu1::aes128_cfb128_dec | ✅ PASS | token | - | mb_s_256k=11.2687 |  |
| cpu1::aes128_cfb8 | ✅ PASS | token | - | mb_s_256k=0.6352 |  |
| cpu1::aes128_cfb8_dec | ✅ PASS | token | - | mb_s_256k=0.6409 |  |
| cpu1::aes128_ctr | ✅ PASS | token | - | mb_s_256k=16.7804 |  |
| cpu1::aes128_ecb | ✅ PASS | token | - | mb_s_256k=8.9116 |  |
| cpu1::aes128_ecb_dec | ✅ PASS | token | - | mb_s_256k=7.6322 |  |
| cpu1::aes128_ofb | ✅ PASS | token | - | mb_s_256k=11.5112 |  |
| cpu1::aes128_xts | ✅ PASS | token | - | mb_s_256k=9.9391 |  |
| cpu1::aes128_xts_dec | ✅ PASS | token | - | mb_s_256k=8.3924 |  |
| cpu1::aes256_cbc | ✅ PASS | token | - | mb_s_256k=11.4508 |  |
| cpu1::aes256_cbc_dec | ✅ PASS | token | - | mb_s_256k=7.4167 |  |
| cpu1::aes256_cfb128 | ✅ PASS | token | - | mb_s_256k=8.8475 |  |
| cpu1::aes256_cfb128_dec | ✅ PASS | token | - | mb_s_256k=8.9475 |  |
| cpu1::aes256_cfb8 | ✅ PASS | token | - | mb_s_256k=0.5302 |  |
| cpu1::aes256_cfb8_dec | ✅ PASS | token | - | mb_s_256k=0.5274 |  |
| cpu1::aes256_ctr | ✅ PASS | token | - | mb_s_256k=13.4062 |  |
| cpu1::aes256_ecb | ✅ PASS | token | - | mb_s_256k=7.5111 |  |
| cpu1::aes256_ecb_dec | ✅ PASS | token | - | mb_s_256k=5.5618 |  |
| cpu1::aes256_ofb | ✅ PASS | token | - | mb_s_256k=9.1000 |  |
| cpu1::aes256_xts | ✅ PASS | token | - | mb_s_256k=8.2604 |  |
| cpu1::aes256_xts_dec | ✅ PASS | token | - | mb_s_256k=5.9695 |  |
| cpu1::sha256 | ✅ PASS | token | - | mb_s_step1k=31.8522, mb_s_step2k=46.9961, mb_s_step4k=61.6519, mb_s_step8k=60.1800, mb_s_step16k=67.5281, mb_s_step32k=71.8991, mb_s_step64k=74.3039, mb_s_step128k=75.4806, mb_s_step256k=75.9178 |  |
| cpu1::sha256_unaligned | ✅ PASS | token | - | mb_s_step1k=12.7508, mb_s_step2k=12.8194, mb_s_step4k=12.8628, mb_s_step8k=12.9065, mb_s_step16k=12.9281, mb_s_step32k=12.9390, mb_s_step64k=12.9447, mb_s_step128k=12.9473, mb_s_step256k=12.9486 |  |
| cpu1::sha512 | ✅ PASS | token | - | mb_s_step1k=64.2667, mb_s_step2k=123.8866, mb_s_step4k=190.7889, mb_s_step8k=243.4020, mb_s_step16k=282.1787, mb_s_step32k=306.6012, mb_s_step64k=320.4694, mb_s_step128k=328.0901, mb_s_step256k=331.8278 |  |
| cpu1::sha512_unaligned | ✅ PASS | token | - | mb_s_step1k=30.2183, mb_s_step2k=30.6386, mb_s_step4k=30.8079, mb_s_step8k=30.8841, mb_s_step16k=30.9314, mb_s_step32k=30.9461, mb_s_step64k=30.9607, mb_s_step128k=30.9643, mb_s_step256k=30.9716 |  |
| cpu1::sm3 | ✅ PASS | token | - | mb_s_step1k=32.1176, mb_s_step2k=47.2076, mb_s_step4k=61.8118, mb_s_step8k=60.2768, mb_s_step16k=67.5803, mb_s_step32k=71.9583, mb_s_step64k=74.3249, mb_s_step128k=75.4806, mb_s_step256k=75.9178 |  |
| cpu1::sm3_unaligned | ✅ PASS | token | - | mb_s_step1k=12.7527, mb_s_step2k=12.8200, mb_s_step4k=12.8533, mb_s_step8k=12.9065, mb_s_step16k=12.9281, mb_s_step32k=12.9390, mb_s_step64k=12.9447, mb_s_step128k=12.9473, mb_s_step256k=12.9486 |  |
| cpu1::sm4_ctr | ✅ PASS | token | - | mb_s_256k=20.8365 |  |
| cpu1::sm4_ctr_dec | ✅ PASS | token | - | mb_s_256k=20.8365 |  |
| cpu1::sm4_ecb | ✅ PASS | token | - | mb_s_256k=44.0208 |  |
| cpu1::sm4_ecb_dec | ✅ PASS | token | - | mb_s_256k=44.0282 |  |
| cpu1::sm4_gcm_dec | ✅ PASS | token | - | mb_s_256k=6.6478 |  |
| cpu1::sm4_gcm_enc | ✅ PASS | token | - | mb_s_256k=6.6394 |  |
| cpu1::trng0_throughput | ✅ PASS | token | - | mb_s_4k=0.0203 |  |
| cpu1::trng1_throughput | ✅ PASS | token | - | mb_s_32k=4.0524 |  |

## 汇总

OVERALL: PASS
