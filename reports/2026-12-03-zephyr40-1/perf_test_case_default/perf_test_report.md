# perf_test (WSL) 测试报告

- 工程: perf_test
- case: case_default
- 日期: 2026-12-04 11:23:22
- 板级: lsqsh_evb@2os
- 环境: tgt_uart=COM31, ctrl_uart=COM14, timeout=600s, host=wsl, gdb=172.24.48.1:1025

## case_default: PASS (cpu1 32/32, cpu2 52/52) CTRL=SUCCESSFUL, TGT=SUCCESSFUL

- 采集时长: 334.7s（timed_out=False；**不参与判定**）

> cpu2 缺项：sha256_otbn、sha256_otbn_unaligned、sha512_otbn、sha512_otbn_unaligned、sm3_otbn、sm3_otbn_unaligned、rsa2048_modexp、proxy_erase、proxy_read、proxy_write、peer_alive
> cpu1 缺项：aes128_cbc、aes128_ctr、aes128_ecb、sm4_ctr、sm4_ecb、mem2mem、flash1_erase、flash1_read、flash1_write、flash2_erase、flash2_read、flash2_write、roundtrip

| 测试项 | 核 | 类别 | 结果 |
|---|---|---|---|
| cpu2::sha256_otbn | CTRL | 性能/功能 | MISSING |
| cpu2::sha256_otbn_unaligned | CTRL | 性能/功能 | MISSING |
| cpu2::sha512_otbn | CTRL | 性能/功能 | MISSING |
| cpu2::sha512_otbn_unaligned | CTRL | 性能/功能 | MISSING |
| cpu2::sm3_otbn | CTRL | 性能/功能 | MISSING |
| cpu2::sm3_otbn_unaligned | CTRL | 性能/功能 | MISSING |
| cpu2::rsa2048_modexp | CTRL | 性能/功能 | MISSING |
| cpu2::proxy_erase | CTRL | 性能/功能 | MISSING |
| cpu2::proxy_read | CTRL | 性能/功能 | MISSING |
| cpu2::proxy_write | CTRL | 性能/功能 | MISSING |
| cpu2::peer_alive | CTRL | 性能/功能 | MISSING |
| cpu1::aes128_cbc | TGT | 性能/功能 | MISSING |
| cpu1::aes128_ctr | TGT | 性能/功能 | MISSING |
| cpu1::aes128_ecb | TGT | 性能/功能 | MISSING |
| cpu1::sha256 | TGT | 性能/功能 | PASS |
| cpu1::sha256_unaligned | TGT | 性能/功能 | PASS |
| cpu1::sha512 | TGT | 性能/功能 | PASS |
| cpu1::sha512_unaligned | TGT | 性能/功能 | PASS |
| cpu1::sm3 | TGT | 性能/功能 | PASS |
| cpu1::sm3_unaligned | TGT | 性能/功能 | PASS |
| cpu1::sm4_ctr | TGT | 性能/功能 | MISSING |
| cpu1::sm4_ecb | TGT | 性能/功能 | MISSING |
| cpu1::mem2mem | TGT | 性能/功能 | MISSING |
| cpu1::flash1_erase | TGT | 性能/功能 | MISSING |
| cpu1::flash1_read | TGT | 性能/功能 | MISSING |
| cpu1::flash1_write | TGT | 性能/功能 | MISSING |
| cpu1::flash2_erase | TGT | 性能/功能 | MISSING |
| cpu1::flash2_read | TGT | 性能/功能 | MISSING |
| cpu1::flash2_write | TGT | 性能/功能 | MISSING |
| cpu1::roundtrip | TGT | 性能/功能 | MISSING |
| cpu1::trng0_throughput | TGT | 性能/功能 | PASS |
| cpu1::trng1_throughput | TGT | 性能/功能 | PASS |
| cpu2::aes128_cbc | CTRL | 性能/功能 | PASS |
| cpu2::aes128_cbc_dec | CTRL | 性能/功能 | PASS |
| cpu2::aes128_cfb128 | CTRL | 性能/功能 | PASS |
| cpu2::aes128_cfb128_dec | CTRL | 性能/功能 | PASS |
| cpu2::aes128_cfb8 | CTRL | 性能/功能 | PASS |
| cpu2::aes128_cfb8_dec | CTRL | 性能/功能 | PASS |
| cpu2::aes128_ctr | CTRL | 性能/功能 | PASS |
| cpu2::aes128_ecb | CTRL | 性能/功能 | PASS |
| cpu2::aes128_ecb_dec | CTRL | 性能/功能 | PASS |
| cpu2::aes128_ofb | CTRL | 性能/功能 | PASS |
| cpu2::aes128_xts | CTRL | 性能/功能 | PASS |
| cpu2::aes128_xts_dec | CTRL | 性能/功能 | PASS |
| cpu2::aes256_cbc | CTRL | 性能/功能 | PASS |
| cpu2::aes256_cbc_dec | CTRL | 性能/功能 | PASS |
| cpu2::aes256_cfb128 | CTRL | 性能/功能 | PASS |
| cpu2::aes256_cfb128_dec | CTRL | 性能/功能 | PASS |
| cpu2::aes256_cfb8 | CTRL | 性能/功能 | PASS |
| cpu2::aes256_cfb8_dec | CTRL | 性能/功能 | PASS |
| cpu2::aes256_ctr | CTRL | 性能/功能 | PASS |
| cpu2::aes256_ecb | CTRL | 性能/功能 | PASS |
| cpu2::aes256_ecb_dec | CTRL | 性能/功能 | PASS |
| cpu2::aes256_ofb | CTRL | 性能/功能 | PASS |
| cpu2::aes256_xts | CTRL | 性能/功能 | PASS |
| cpu2::aes256_xts_dec | CTRL | 性能/功能 | PASS |
| cpu2::flash1_erase_sector | CTRL | 性能/功能 | PASS |
| cpu2::flash1_read_sweep | CTRL | 性能/功能 | PASS |
| cpu2::flash1_read_unaligned_sweep | CTRL | 性能/功能 | PASS |
| cpu2::flash1_write_page | CTRL | 性能/功能 | PASS |
| cpu2::flash1_write_unaligned_page | CTRL | 性能/功能 | PASS |
| cpu2::flash2_erase_sector | CTRL | 性能/功能 | PASS |
| cpu2::flash2_read_aligned_sweep | CTRL | 性能/功能 | PASS |
| cpu2::flash2_read_unaligned_sweep | CTRL | 性能/功能 | PASS |
| cpu2::flash2_write_aligned_page | CTRL | 性能/功能 | PASS |
| cpu2::flash2_write_unaligned_page | CTRL | 性能/功能 | PASS |
| cpu2::mem2mem | CTRL | 性能/功能 | PASS |
| cpu2::sha256 | CTRL | 性能/功能 | PASS |
| cpu2::sha256_unaligned | CTRL | 性能/功能 | PASS |
| cpu2::sha512 | CTRL | 性能/功能 | PASS |
| cpu2::sha512_unaligned | CTRL | 性能/功能 | PASS |
| cpu2::sm3 | CTRL | 性能/功能 | PASS |
| cpu2::sm3_unaligned | CTRL | 性能/功能 | PASS |
| cpu2::sm4_ctr | CTRL | 性能/功能 | PASS |
| cpu2::sm4_ctr_dec | CTRL | 性能/功能 | PASS |
| cpu2::sm4_ecb | CTRL | 性能/功能 | PASS |
| cpu2::sm4_ecb_dec | CTRL | 性能/功能 | PASS |
| cpu2::sm4_gcm_dec | CTRL | 性能/功能 | PASS |
| cpu2::sm4_gcm_enc | CTRL | 性能/功能 | PASS |
| cpu2::spif_erase_sector | CTRL | 性能/功能 | PASS |
| cpu2::spif_read_aligned_sweep | CTRL | 性能/功能 | PASS |
| cpu2::spif_read_unaligned_sweep | CTRL | 性能/功能 | PASS |
| cpu2::spif_write_aligned_page | CTRL | 性能/功能 | PASS |
| cpu2::spif_write_unaligned_page | CTRL | 性能/功能 | PASS |
| cpu1::p256_keygen | TGT | 性能/功能 | PASS |
| cpu1::p256_sign | TGT | 性能/功能 | PASS |
| cpu1::p256_verify | TGT | 性能/功能 | PASS |
| cpu1::p384_keygen | TGT | 性能/功能 | PASS |
| cpu1::p384_sign | TGT | 性能/功能 | PASS |
| cpu1::p384_verify | TGT | 性能/功能 | PASS |
| cpu1::rsa2048_decrypt | TGT | 性能/功能 | PASS |
| cpu1::rsa2048_encrypt | TGT | 性能/功能 | PASS |
| cpu1::rsa2048_keygen | TGT | 性能/功能 | PASS |
| cpu1::rsa2048_sign | TGT | 性能/功能 | PASS |
| cpu1::rsa2048_verify | TGT | 性能/功能 | PASS |
| cpu1::rsa3072_decrypt | TGT | 性能/功能 | PASS |
| cpu1::rsa3072_encrypt | TGT | 性能/功能 | PASS |
| cpu1::rsa3072_keygen | TGT | 性能/功能 | PASS |
| cpu1::rsa3072_sign | TGT | 性能/功能 | PASS |
| cpu1::rsa3072_verify | TGT | 性能/功能 | PASS |
| cpu1::rsa4096_decrypt | TGT | 性能/功能 | PASS |
| cpu1::rsa4096_encrypt | TGT | 性能/功能 | PASS |
| cpu1::rsa4096_keygen | TGT | 性能/功能 | PASS |
| cpu1::rsa4096_sign | TGT | 性能/功能 | PASS |
| cpu1::rsa4096_verify | TGT | 性能/功能 | PASS |
| cpu1::sm2_keygen | TGT | 性能/功能 | PASS |
| cpu1::sm2_sign | TGT | 性能/功能 | PASS |
| cpu1::sm2_verify | TGT | 性能/功能 | PASS |

## 性能数据（PERF）

```text
PERF crypto | p256_keygen | ops=1 | ops/s=385.06 | us=2597
PERF crypto | p256_sign | ops=1 | ops/s=259.67 | us=3851
PERF crypto | p256_verify | ops=1 | ops/s=308.45 | us=3242
PERF crypto | p384_keygen | ops=1 | ops/s=177.24 | us=5642
PERF crypto | p384_sign | ops=1 | ops/s=134.46 | us=7437
PERF crypto | p384_verify | ops=1 | ops/s=161.68 | us=6185
PERF crypto | sm2_keygen | ops=1 | ops/s=313.09 | us=3194
PERF crypto | sm2_sign | ops=1 | ops/s=226.81 | us=4409
PERF crypto | sm2_verify | ops=1 | ops/s=410.51 | us=2436
PERF crypto | sha256 | step=1024 | bytes=32768 | MB/s=3.2592 | KB/s=3259.20 | us=10054
PERF crypto | sha256 | step=2048 | bytes=32768 | MB/s=3.7411 | KB/s=3741.07 | us=8759
PERF crypto | sha256 | step=4096 | bytes=32768 | MB/s=3.9084 | KB/s=3908.40 | us=8384
PERF crypto | sha256 | step=8192 | bytes=32768 | MB/s=4.0335 | KB/s=4033.48 | us=8124
PERF crypto | sha256 | step=16384 | bytes=32768 | MB/s=4.0756 | KB/s=4075.62 | us=8040
PERF crypto | sha256 | step=32768 | bytes=32768 | MB/s=4.1073 | KB/s=4107.30 | us=7978
PERF crypto | sha256_unaligned | step=1024 | bytes=32768 | MB/s=3.2755 | KB/s=3275.49 | us=10004
PERF crypto | sha256_unaligned | step=2048 | bytes=32768 | MB/s=3.8240 | KB/s=3824.02 | us=8569
PERF crypto | sha256_unaligned | step=4096 | bytes=32768 | MB/s=3.9314 | KB/s=3931.37 | us=8335
PERF crypto | sha256_unaligned | step=8192 | bytes=32768 | MB/s=4.0201 | KB/s=4020.12 | us=8151
PERF crypto | sha256_unaligned | step=16384 | bytes=32768 | MB/s=4.0605 | KB/s=4060.47 | us=8070
PERF crypto | sha256_unaligned | step=32768 | bytes=32768 | MB/s=4.0685 | KB/s=4068.54 | us=8054
PERF crypto | sha512 | step=1024 | bytes=32768 | MB/s=3.7965 | KB/s=3796.55 | us=8631
PERF crypto | sha512 | step=2048 | bytes=32768 | MB/s=4.5587 | KB/s=4558.71 | us=7188
PERF crypto | sha512 | step=4096 | bytes=32768 | MB/s=4.7114 | KB/s=4711.43 | us=6955
PERF crypto | sha512 | step=8192 | bytes=32768 | MB/s=4.8281 | KB/s=4828.05 | us=6787
PERF crypto | sha512 | step=16384 | bytes=32768 | MB/s=4.9157 | KB/s=4915.69 | us=6666
PERF crypto | sha512 | step=32768 | bytes=32768 | MB/s=4.9679 | KB/s=4967.86 | us=6596
PERF crypto | sha512_unaligned | step=1024 | bytes=32768 | MB/s=3.8133 | KB/s=3813.34 | us=8593
PERF crypto | sha512_unaligned | step=2048 | bytes=32768 | MB/s=4.5423 | KB/s=4542.28 | us=7214
PERF crypto | sha512_unaligned | step=4096 | bytes=32768 | MB/s=4.7094 | KB/s=4709.40 | us=6958
PERF crypto | sha512_unaligned | step=8192 | bytes=32768 | MB/s=4.8473 | KB/s=4847.34 | us=6760
PERF crypto | sha512_unaligned | step=16384 | bytes=32768 | MB/s=4.9032 | KB/s=4903.19 | us=6683
PERF crypto | sha512_unaligned | step=32768 | bytes=32768 | MB/s=4.9238 | KB/s=4923.82 | us=6655
PERF crypto | sm3 | step=1024 | bytes=32768 | MB/s=1.7092 | KB/s=1709.25 | us=19171
PERF crypto | sm3 | step=2048 | bytes=32768 | MB/s=1.8474 | KB/s=1847.44 | us=17737
PERF crypto | sm3 | step=4096 | bytes=32768 | MB/s=1.8734 | KB/s=1873.42 | us=17491
PERF crypto | sm3 | step=8192 | bytes=32768 | MB/s=1.8919 | KB/s=1891.92 | us=17320
PERF crypto | sm3 | step=16384 | bytes=32768 | MB/s=1.9054 | KB/s=1905.45 | us=17197
PERF crypto | sm3 | step=32768 | bytes=32768 | MB/s=1.9079 | KB/s=1907.89 | us=17175
PERF crypto | sm3_unaligned | step=1024 | bytes=32768 | MB/s=1.7101 | KB/s=1710.14 | us=19161
PERF crypto | sm3_unaligned | step=2048 | bytes=32768 | MB/s=1.8341 | KB/s=1834.10 | us=17866
PERF crypto | sm3_unaligned | step=4096 | bytes=32768 | MB/s=1.8758 | KB/s=1875.78 | us=17469
PERF crypto | sm3_unaligned | step=8192 | bytes=32768 | MB/s=1.8936 | KB/s=1893.56 | us=17305
PERF crypto | sm3_unaligned | step=16384 | bytes=32768 | MB/s=1.9051 | KB/s=1905.12 | us=17200
PERF crypto | sm3_unaligned | step=32768 | bytes=32768 | MB/s=1.9041 | KB/s=1904.12 | us=17209
PERF crypto | rsa2048_decrypt | ops=1 | ops/s=13.10 | us=76334
PERF crypto | rsa2048_encrypt | ops=1 | ops/s=257.07 | us=3890
PERF crypto | rsa2048_keygen | round=1 | us=1190604
PERF crypto | rsa2048_keygen | round=2 | us=1164720
PERF crypto | rsa2048_keygen | round=3 | us=3135445
PERF crypto | rsa2048_keygen | round=4 | us=1125143
PERF crypto | rsa2048_keygen | round=5 | us=1461574
PERF crypto | rsa2048_sign | ops=1 | ops/s=13.11 | us=76249
PERF crypto | rsa2048_verify | ops=1 | ops/s=1104.97 | us=905
PERF crypto | rsa3072_decrypt | ops=1 | ops/s=4.42 | us=226221
PERF crypto | rsa3072_encrypt | ops=1 | ops/s=118.34 | us=8450
PERF crypto | rsa3072_keygen | round=1 | us=1291920
PERF crypto | rsa3072_keygen | round=2 | us=3963377
PERF crypto | rsa3072_keygen | round=3 | us=8076454
PERF crypto | rsa3072_keygen | round=4 | us=3887906
PERF crypto | rsa3072_keygen | round=5 | us=9032671
PERF crypto | rsa3072_sign | ops=1 | ops/s=4.40 | us=227340
PERF crypto | rsa3072_verify | ops=1 | ops/s=692.52 | us=1444
PERF crypto | rsa4096_decrypt | ops=1 | ops/s=1.95 | us=513511
PERF crypto | rsa4096_encrypt | ops=1 | ops/s=166.53 | us=6005
PERF crypto | rsa4096_keygen | round=1 | us=13433127
PERF crypto | rsa4096_keygen | round=2 | us=12187109
PERF crypto | rsa4096_keygen | round=3 | us=11852165
PERF crypto | rsa4096_keygen | round=4 | us=4891924
PERF crypto | rsa4096_keygen | round=5 | us=2408239
PERF crypto | rsa4096_sign | ops=1 | ops/s=1.94 | us=516447
PERF crypto | rsa4096_verify | ops=1 | ops/s=451.88 | us=2213
PERF trng | trng0_apb | bytes=4096 | MB/s=0.0002 | KB/s=0.18 | us=22755108
PERF trng | trng1_dw | bytes=32768 | MB/s=3.2300 | KB/s=3229.97 | us=10145
PERF flash | spif_erase_sector | bytes=4096 | MB/s=0.0817 | KB/s=81.71 | us=50129
PERF flash | spif_read_aligned_sweep | bytes=1 | MB/s=0.0238 | KB/s=23.81 | us=42
PERF flash | spif_read_aligned_sweep | bytes=256 | MB/s=6.2439 | KB/s=6243.90 | us=41
PERF flash | spif_read_aligned_sweep | bytes=1024 | MB/s=14.2222 | KB/s=14222.22 | us=72
PERF flash | spif_read_aligned_sweep | bytes=4096 | MB/s=20.7919 | KB/s=20791.88 | us=197
PERF flash | spif_read_unaligned_sweep | bytes=1 | MB/s=0.0238 | KB/s=23.81 | us=42
PERF flash | spif_read_unaligned_sweep | bytes=256 | MB/s=2.3486 | KB/s=2348.62 | us=109
PERF flash | spif_read_unaligned_sweep | bytes=1024 | MB/s=7.2624 | KB/s=7262.41 | us=141
PERF flash | spif_read_unaligned_sweep | bytes=4096 | MB/s=15.3985 | KB/s=15398.50 | us=266
PERF flash | spif_write_aligned_page | bytes=4096 | MB/s=0.8641 | KB/s=864.14 | us=4740
PERF flash | spif_write_unaligned_page | bytes=4096 | MB/s=0.8640 | KB/s=863.95 | us=4741
PERF dma | mem2mem | bytes=1024 | MB/s=23.8140 | KB/s=23813.95 | us=43
PERF dma | mem2mem | bytes=4096 | MB/s=24.2367 | KB/s=24236.69 | us=169
PERF dma | mem2mem | bytes=16384 | MB/s=24.3810 | KB/s=24380.95 | us=672
PERF flash | flash1_erase_sector | bytes=4096 | MB/s=0.0003 | KB/s=0.30 | us=13529423
PERF flash | flash1_read_sweep | bytes=1 | MB/s=0.0110 | KB/s=10.99 | us=91
PERF flash | flash1_read_sweep | bytes=256 | MB/s=2.5347 | KB/s=2534.65 | us=101
PERF flash | flash1_read_sweep | bytes=1024 | MB/s=6.6928 | KB/s=6692.81 | us=153
PERF flash | flash1_read_sweep | bytes=4096 | MB/s=23.5402 | KB/s=23540.23 | us=174
PERF flash | flash1_read_unaligned_sweep | bytes=1 | MB/s=0.0083 | KB/s=8.33 | us=120
PERF flash | flash1_read_unaligned_sweep | bytes=256 | MB/s=2.4381 | KB/s=2438.10 | us=105
PERF flash | flash1_read_unaligned_sweep | bytes=1024 | MB/s=8.6050 | KB/s=8605.04 | us=119
PERF flash | flash1_read_unaligned_sweep | bytes=4096 | MB/s=23.0112 | KB/s=23011.24 | us=178
PERF flash | flash1_write_page | bytes=4096 | MB/s=0.1587 | KB/s=158.70 | us=25810
PERF flash | flash1_write_unaligned_page | bytes=4096 | MB/s=0.0399 | KB/s=39.94 | us=102550
PERF flash | flash2_erase_sector | bytes=4096 | MB/s=0.2164 | KB/s=216.41 | us=18927
PERF flash | flash2_read_aligned_sweep | bytes=1 | MB/s=0.0417 | KB/s=41.67 | us=24
PERF flash | flash2_read_aligned_sweep | bytes=256 | MB/s=7.7576 | KB/s=7757.58 | us=33
PERF flash | flash2_read_aligned_sweep | bytes=1024 | MB/s=15.7538 | KB/s=15753.85 | us=65
PERF flash | flash2_read_aligned_sweep | bytes=4096 | MB/s=21.3333 | KB/s=21333.33 | us=192
PERF flash | flash2_read_unaligned_sweep | bytes=1 | MB/s=0.0417 | KB/s=41.67 | us=24
PERF flash | flash2_read_unaligned_sweep | bytes=256 | MB/s=7.7576 | KB/s=7757.58 | us=33
PERF flash | flash2_read_unaligned_sweep | bytes=1024 | MB/s=15.7538 | KB/s=15753.85 | us=65
PERF flash | flash2_read_unaligned_sweep | bytes=4096 | MB/s=21.3333 | KB/s=21333.33 | us=192
PERF flash | flash2_write_aligned_page | bytes=4096 | MB/s=0.6095 | KB/s=609.52 | us=6720
PERF flash | flash2_write_unaligned_page | bytes=4096 | MB/s=0.6074 | KB/s=607.44 | us=6743
PERF crypto | aes128_cbc | bytes=131072 | MB/s=13.8232 | KB/s=13823.24 | us=9482
PERF crypto | aes128_cbc_dec | bytes=131072 | MB/s=10.8297 | KB/s=10829.71 | us=12103
PERF crypto | aes128_cfb128 | bytes=131072 | MB/s=10.8819 | KB/s=10881.86 | us=12045
PERF crypto | aes128_cfb128_dec | bytes=131072 | MB/s=11.0834 | KB/s=11083.38 | us=11826
PERF crypto | aes128_cfb8 | bytes=131072 | MB/s=0.6854 | KB/s=685.37 | us=191242
PERF crypto | aes128_cfb8_dec | bytes=131072 | MB/s=0.6769 | KB/s=676.89 | us=193638
PERF crypto | aes128_ctr | bytes=131072 | MB/s=16.7783 | KB/s=16778.29 | us=7812
PERF crypto | aes128_ecb | bytes=131072 | MB/s=9.8100 | KB/s=9810.04 | us=13361
PERF crypto | aes128_ecb_dec | bytes=131072 | MB/s=8.2295 | KB/s=8229.55 | us=15927
PERF crypto | aes128_ofb | bytes=131072 | MB/s=11.3817 | KB/s=11381.73 | us=11516
PERF crypto | aes128_xts | bytes=131072 | MB/s=9.4541 | KB/s=9454.13 | us=13864
PERF crypto | aes128_xts_dec | bytes=131072 | MB/s=8.3827 | KB/s=8382.71 | us=15636
PERF crypto | aes256_cbc | bytes=131072 | MB/s=11.4493 | KB/s=11449.34 | us=11448
PERF crypto | aes256_cbc_dec | bytes=131072 | MB/s=7.4161 | KB/s=7416.09 | us=17674
PERF crypto | aes256_cfb128 | bytes=131072 | MB/s=8.8478 | KB/s=8847.85 | us=14814
PERF crypto | aes256_cfb128_dec | bytes=131072 | MB/s=8.9469 | KB/s=8946.89 | us=14650
PERF crypto | aes256_cfb8 | bytes=131072 | MB/s=0.5502 | KB/s=550.20 | us=238226
PERF crypto | aes256_cfb8_dec | bytes=131072 | MB/s=0.5504 | KB/s=550.36 | us=238155
PERF crypto | aes256_ctr | bytes=131072 | MB/s=13.4007 | KB/s=13400.67 | us=9781
PERF crypto | aes256_ecb | bytes=131072 | MB/s=8.1044 | KB/s=8104.37 | us=16173
PERF crypto | aes256_ecb_dec | bytes=131072 | MB/s=5.8877 | KB/s=5887.70 | us=22262
PERF crypto | aes256_ofb | bytes=131072 | MB/s=9.1422 | KB/s=9142.22 | us=14337
PERF crypto | aes256_xts | bytes=131072 | MB/s=8.2596 | KB/s=8259.63 | us=15869
PERF crypto | aes256_xts_dec | bytes=131072 | MB/s=5.9689 | KB/s=5968.94 | us=21959
PERF crypto | sm4_ctr | bytes=131072 | MB/s=19.0539 | KB/s=19053.93 | us=6879
PERF crypto | sm4_ctr_dec | bytes=131072 | MB/s=19.0539 | KB/s=19053.93 | us=6879
PERF crypto | sm4_ecb | bytes=131072 | MB/s=44.0134 | KB/s=44013.43 | us=2978
PERF crypto | sm4_ecb_dec | bytes=131072 | MB/s=43.9987 | KB/s=43998.66 | us=2979
PERF crypto | sm4_gcm_dec | bytes=131072 | MB/s=6.6473 | KB/s=6647.33 | us=19718
PERF crypto | sm4_gcm_enc | bytes=131072 | MB/s=6.6467 | KB/s=6646.65 | us=19720
PERF crypto | sha256 | step=1024 | bytes=131072 | MB/s=33.0573 | KB/s=33057.25 | us=3965
PERF crypto | sha256 | step=2048 | bytes=131072 | MB/s=48.0117 | KB/s=48011.72 | us=2730
PERF crypto | sha256 | step=4096 | bytes=131072 | MB/s=62.4450 | KB/s=62444.97 | us=2099
PERF crypto | sha256 | step=8192 | bytes=131072 | MB/s=60.6534 | KB/s=60653.40 | us=2161
PERF crypto | sha256 | step=16384 | bytes=131072 | MB/s=67.8427 | KB/s=67842.65 | us=1932
PERF crypto | sha256 | step=32768 | bytes=131072 | MB/s=72.0572 | KB/s=72057.17 | us=1819
PERF crypto | sha256 | step=65536 | bytes=131072 | MB/s=74.4304 | KB/s=74430.44 | us=1761
PERF crypto | sha256 | step=131072 | bytes=131072 | MB/s=75.5023 | KB/s=75502.30 | us=1736
PERF crypto | sha256_unaligned | step=1024 | bytes=131072 | MB/s=12.7254 | KB/s=12725.44 | us=10300
PERF crypto | sha256_unaligned | step=2048 | bytes=131072 | MB/s=12.8100 | KB/s=12810.01 | us=10232
PERF crypto | sha256_unaligned | step=4096 | bytes=131072 | MB/s=12.8489 | KB/s=12848.94 | us=10201
PERF crypto | sha256_unaligned | step=8192 | bytes=131072 | MB/s=12.8919 | KB/s=12891.91 | us=10167
PERF crypto | sha256_unaligned | step=16384 | bytes=131072 | MB/s=12.9148 | KB/s=12914.77 | us=10149
PERF crypto | sha256_unaligned | step=32768 | bytes=131072 | MB/s=12.9262 | KB/s=12926.23 | us=10140
PERF crypto | sha256_unaligned | step=65536 | bytes=131072 | MB/s=12.9313 | KB/s=12931.33 | us=10136
PERF crypto | sha256_unaligned | step=131072 | bytes=131072 | MB/s=12.9352 | KB/s=12935.16 | us=10133
PERF crypto | sha512 | step=1024 | bytes=131072 | MB/s=65.9980 | KB/s=65997.99 | us=1986
PERF crypto | sha512 | step=2048 | bytes=131072 | MB/s=115.9929 | KB/s=115992.92 | us=1130
PERF crypto | sha512 | step=4096 | bytes=131072 | MB/s=179.5507 | KB/s=179550.68 | us=730
PERF crypto | sha512 | step=8192 | bytes=131072 | MB/s=229.5482 | KB/s=229548.16 | us=571
PERF crypto | sha512 | step=16384 | bytes=131072 | MB/s=267.4939 | KB/s=267493.88 | us=490
PERF crypto | sha512 | step=32768 | bytes=131072 | MB/s=293.2260 | KB/s=293225.95 | us=447
PERF crypto | sha512 | step=65536 | bytes=131072 | MB/s=305.5291 | KB/s=305529.14 | us=429
PERF crypto | sha512 | step=131072 | bytes=131072 | MB/s=315.0769 | KB/s=315076.92 | us=416
PERF crypto | sha512_unaligned | step=1024 | bytes=131072 | MB/s=31.0671 | KB/s=31067.08 | us=4219
PERF crypto | sha512_unaligned | step=2048 | bytes=131072 | MB/s=31.4321 | KB/s=31432.13 | us=4170
PERF crypto | sha512_unaligned | step=4096 | bytes=131072 | MB/s=31.6523 | KB/s=31652.26 | us=4141
PERF crypto | sha512_unaligned | step=8192 | bytes=131072 | MB/s=31.7827 | KB/s=31782.74 | us=4124
PERF crypto | sha512_unaligned | step=16384 | bytes=131072 | MB/s=31.8290 | KB/s=31829.04 | us=4118
PERF crypto | sha512_unaligned | step=32768 | bytes=131072 | MB/s=31.8677 | KB/s=31867.74 | us=4113
PERF crypto | sha512_unaligned | step=65536 | bytes=131072 | MB/s=31.8755 | KB/s=31875.49 | us=4112
PERF crypto | sha512_unaligned | step=131072 | bytes=131072 | MB/s=31.8988 | KB/s=31898.76 | us=4109
PERF crypto | sm3 | step=1024 | bytes=131072 | MB/s=33.1996 | KB/s=33199.59 | us=3948
PERF crypto | sm3 | step=2048 | bytes=131072 | MB/s=48.2414 | KB/s=48241.44 | us=2717
PERF crypto | sm3 | step=4096 | bytes=131072 | MB/s=62.5642 | KB/s=62564.20 | us=2095
PERF crypto | sm3 | step=8192 | bytes=131072 | MB/s=60.6534 | KB/s=60653.40 | us=2161
PERF crypto | sm3 | step=16384 | bytes=131072 | MB/s=67.8778 | KB/s=67877.78 | us=1931
PERF crypto | sm3 | step=32768 | bytes=131072 | MB/s=72.0572 | KB/s=72057.17 | us=1819
PERF crypto | sm3 | step=65536 | bytes=131072 | MB/s=74.4304 | KB/s=74430.44 | us=1761
PERF crypto | sm3 | step=131072 | bytes=131072 | MB/s=75.5023 | KB/s=75502.30 | us=1736
PERF crypto | sm3_unaligned | step=1024 | bytes=131072 | MB/s=12.7589 | KB/s=12758.88 | us=10273
PERF crypto | sm3_unaligned | step=2048 | bytes=131072 | MB/s=12.8175 | KB/s=12817.52 | us=10226
PERF crypto | sm3_unaligned | step=4096 | bytes=131072 | MB/s=12.8489 | KB/s=12848.94 | us=10201
PERF crypto | sm3_unaligned | step=8192 | bytes=131072 | MB/s=12.8932 | KB/s=12893.17 | us=10166
PERF crypto | sm3_unaligned | step=16384 | bytes=131072 | MB/s=12.9160 | KB/s=12916.04 | us=10148
PERF crypto | sm3_unaligned | step=32768 | bytes=131072 | MB/s=12.9262 | KB/s=12926.23 | us=10140
PERF crypto | sm3_unaligned | step=65536 | bytes=131072 | MB/s=12.9326 | KB/s=12932.61 | us=10135
PERF crypto | sm3_unaligned | step=131072 | bytes=131072 | MB/s=12.9352 | KB/s=12935.16 | us=10133
```

## 汇总

OVERALL: PASS
