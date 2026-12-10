# perf_test (WSL) 测试报告

- 工程: perf_test
- case: case_default
- 日期: 2026-12-09 17:29:51
- 板级: lsqsh_evb@2os
- 环境: tgt_uart=COM31, ctrl_uart=COM14, timeout=600s, host=wsl, gdb=172.24.48.1:1025

## case_default: PASS (cpu1 32/32, cpu2 52/52) CTRL=SUCCESSFUL, TGT=SUCCESSFUL

- 采集时长: 331.3s（timed_out=False；**不参与判定**）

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
PERF crypto | p256_keygen | ops=1 | ops/s=386.40 | us=2588
PERF crypto | p256_sign | ops=1 | ops/s=263.02 | us=3802
PERF crypto | p256_verify | ops=1 | ops/s=316.66 | us=3158
PERF crypto | p384_keygen | ops=1 | ops/s=177.62 | us=5630
PERF crypto | p384_sign | ops=1 | ops/s=135.15 | us=7399
PERF crypto | p384_verify | ops=1 | ops/s=163.43 | us=6119
PERF crypto | sm2_keygen | ops=1 | ops/s=315.36 | us=3171
PERF crypto | sm2_sign | ops=1 | ops/s=227.53 | us=4395
PERF crypto | sm2_verify | ops=1 | ops/s=406.01 | us=2463
PERF crypto | sha256 | step=1024 | bytes=32768 | MB/s=3.2163 | KB/s=3216.33 | us=10188
PERF crypto | sha256 | step=2048 | bytes=32768 | MB/s=3.7830 | KB/s=3782.96 | us=8662
PERF crypto | sha256 | step=4096 | bytes=32768 | MB/s=3.8537 | KB/s=3853.70 | us=8503
PERF crypto | sha256 | step=8192 | bytes=32768 | MB/s=3.9946 | KB/s=3994.64 | us=8203
PERF crypto | sha256 | step=16384 | bytes=32768 | MB/s=4.0310 | KB/s=4031.00 | us=8129
PERF crypto | sha256 | step=32768 | bytes=32768 | MB/s=4.1348 | KB/s=4134.76 | us=7925
PERF crypto | sha256_unaligned | step=1024 | bytes=32768 | MB/s=3.2041 | KB/s=3204.07 | us=10227
PERF crypto | sha256_unaligned | step=2048 | bytes=32768 | MB/s=3.7677 | KB/s=3767.74 | us=8697
PERF crypto | sha256_unaligned | step=4096 | bytes=32768 | MB/s=3.9010 | KB/s=3900.95 | us=8400
PERF crypto | sha256_unaligned | step=8192 | bytes=32768 | MB/s=3.9878 | KB/s=3987.83 | us=8217
PERF crypto | sha256_unaligned | step=16384 | bytes=32768 | MB/s=4.0650 | KB/s=4065.00 | us=8061
PERF crypto | sha256_unaligned | step=32768 | bytes=32768 | MB/s=4.0980 | KB/s=4098.05 | us=7996
PERF crypto | sha512 | step=1024 | bytes=32768 | MB/s=3.7656 | KB/s=3765.57 | us=8702
PERF crypto | sha512 | step=2048 | bytes=32768 | MB/s=4.5129 | KB/s=4512.88 | us=7261
PERF crypto | sha512 | step=4096 | bytes=32768 | MB/s=4.7788 | KB/s=4778.77 | us=6857
PERF crypto | sha512 | step=8192 | bytes=32768 | MB/s=4.9679 | KB/s=4967.86 | us=6596
PERF crypto | sha512 | step=16384 | bytes=32768 | MB/s=4.9966 | KB/s=4996.65 | us=6558
PERF crypto | sha512 | step=32768 | bytes=32768 | MB/s=5.0835 | KB/s=5083.46 | us=6446
PERF crypto | sha512_unaligned | step=1024 | bytes=32768 | MB/s=3.7544 | KB/s=3754.35 | us=8728
PERF crypto | sha512_unaligned | step=2048 | bytes=32768 | MB/s=4.5473 | KB/s=4547.32 | us=7206
PERF crypto | sha512_unaligned | step=4096 | bytes=32768 | MB/s=4.7830 | KB/s=4782.95 | us=6851
PERF crypto | sha512_unaligned | step=8192 | bytes=32768 | MB/s=4.8893 | KB/s=4889.29 | us=6702
PERF crypto | sha512_unaligned | step=16384 | bytes=32768 | MB/s=5.0412 | KB/s=5041.23 | us=6500
PERF crypto | sha512_unaligned | step=32768 | bytes=32768 | MB/s=5.0929 | KB/s=5092.94 | us=6434
PERF crypto | sm3 | step=1024 | bytes=32768 | MB/s=1.6975 | KB/s=1697.47 | us=19304
PERF crypto | sm3 | step=2048 | bytes=32768 | MB/s=1.8206 | KB/s=1820.65 | us=17998
PERF crypto | sm3 | step=4096 | bytes=32768 | MB/s=1.8780 | KB/s=1878.04 | us=17448
PERF crypto | sm3 | step=8192 | bytes=32768 | MB/s=1.8668 | KB/s=1866.80 | us=17553
PERF crypto | sm3 | step=16384 | bytes=32768 | MB/s=1.8962 | KB/s=1896.19 | us=17281
PERF crypto | sm3 | step=32768 | bytes=32768 | MB/s=1.9022 | KB/s=1902.24 | us=17226
PERF crypto | sm3_unaligned | step=1024 | bytes=32768 | MB/s=1.6809 | KB/s=1680.93 | us=19494
PERF crypto | sm3_unaligned | step=2048 | bytes=32768 | MB/s=1.8335 | KB/s=1833.48 | us=17872
PERF crypto | sm3_unaligned | step=4096 | bytes=32768 | MB/s=1.8689 | KB/s=1868.93 | us=17533
PERF crypto | sm3_unaligned | step=8192 | bytes=32768 | MB/s=1.8824 | KB/s=1882.35 | us=17408
PERF crypto | sm3_unaligned | step=16384 | bytes=32768 | MB/s=1.9009 | KB/s=1900.92 | us=17238
PERF crypto | sm3_unaligned | step=32768 | bytes=32768 | MB/s=1.9041 | KB/s=1904.12 | us=17209
PERF crypto | rsa2048_decrypt | ops=1 | ops/s=13.16 | us=75986
PERF crypto | rsa2048_encrypt | ops=1 | ops/s=250.44 | us=3993
PERF crypto | rsa2048_keygen | round=1 | us=2007074
PERF crypto | rsa2048_keygen | round=2 | us=850593
PERF crypto | rsa2048_keygen | round=3 | us=324942
PERF crypto | rsa2048_keygen | round=4 | us=1303429
PERF crypto | rsa2048_keygen | round=5 | us=2002169
PERF crypto | rsa2048_sign | ops=1 | ops/s=13.12 | us=76192
PERF crypto | rsa2048_verify | ops=1 | ops/s=1100.11 | us=909
PERF crypto | rsa3072_decrypt | ops=1 | ops/s=4.39 | us=227857
PERF crypto | rsa3072_encrypt | ops=1 | ops/s=85.78 | us=11658
PERF crypto | rsa3072_keygen | round=1 | us=5965149
PERF crypto | rsa3072_keygen | round=2 | us=2167558
PERF crypto | rsa3072_keygen | round=3 | us=2203752
PERF crypto | rsa3072_keygen | round=4 | us=4808002
PERF crypto | rsa3072_keygen | round=5 | us=3773004
PERF crypto | rsa3072_sign | ops=1 | ops/s=4.38 | us=228516
PERF crypto | rsa3072_verify | ops=1 | ops/s=688.23 | us=1453
PERF crypto | rsa4096_decrypt | ops=1 | ops/s=1.94 | us=514421
PERF crypto | rsa4096_encrypt | ops=1 | ops/s=156.59 | us=6386
PERF crypto | rsa4096_keygen | round=1 | us=8872561
PERF crypto | rsa4096_keygen | round=2 | us=11350892
PERF crypto | rsa4096_keygen | round=3 | us=9318905
PERF crypto | rsa4096_keygen | round=4 | us=1752173
PERF crypto | rsa4096_keygen | round=5 | us=26420186
PERF crypto | rsa4096_sign | ops=1 | ops/s=1.94 | us=515857
PERF crypto | rsa4096_verify | ops=1 | ops/s=455.79 | us=2194
PERF trng | trng0_apb | bytes=4096 | MB/s=0.0203 | KB/s=20.29 | us=201864
PERF trng | trng1_dw | bytes=32768 | MB/s=3.2811 | KB/s=3281.07 | us=9987
PERF flash | spif_erase_sector | bytes=4096 | MB/s=0.0817 | KB/s=81.75 | us=50106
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
PERF flash | flash1_erase_sector | bytes=4096 | MB/s=0.0004 | KB/s=0.35 | us=11688756
PERF flash | flash1_read_sweep | bytes=1 | MB/s=0.0088 | KB/s=8.77 | us=114
PERF flash | flash1_read_sweep | bytes=256 | MB/s=2.1880 | KB/s=2188.03 | us=117
PERF flash | flash1_read_sweep | bytes=1024 | MB/s=4.6758 | KB/s=4675.80 | us=219
PERF flash | flash1_read_sweep | bytes=4096 | MB/s=21.1134 | KB/s=21113.40 | us=194
PERF flash | flash1_read_unaligned_sweep | bytes=1 | MB/s=0.0076 | KB/s=7.58 | us=132
PERF flash | flash1_read_unaligned_sweep | bytes=256 | MB/s=2.0645 | KB/s=2064.52 | us=124
PERF flash | flash1_read_unaligned_sweep | bytes=1024 | MB/s=7.2624 | KB/s=7262.41 | us=141
PERF flash | flash1_read_unaligned_sweep | bytes=4096 | MB/s=20.6869 | KB/s=20686.87 | us=198
PERF flash | flash1_write_page | bytes=4096 | MB/s=0.1574 | KB/s=157.39 | us=26024
PERF flash | flash1_write_unaligned_page | bytes=4096 | MB/s=0.0399 | KB/s=39.85 | us=102782
PERF flash | flash2_erase_sector | bytes=4096 | MB/s=0.2160 | KB/s=216.03 | us=18960
PERF flash | flash2_read_aligned_sweep | bytes=1 | MB/s=0.0417 | KB/s=41.67 | us=24
PERF flash | flash2_read_aligned_sweep | bytes=256 | MB/s=7.7576 | KB/s=7757.58 | us=33
PERF flash | flash2_read_aligned_sweep | bytes=1024 | MB/s=15.7538 | KB/s=15753.85 | us=65
PERF flash | flash2_read_aligned_sweep | bytes=4096 | MB/s=21.3333 | KB/s=21333.33 | us=192
PERF flash | flash2_read_unaligned_sweep | bytes=1 | MB/s=0.0417 | KB/s=41.67 | us=24
PERF flash | flash2_read_unaligned_sweep | bytes=256 | MB/s=7.7576 | KB/s=7757.58 | us=33
PERF flash | flash2_read_unaligned_sweep | bytes=1024 | MB/s=15.7538 | KB/s=15753.85 | us=65
PERF flash | flash2_read_unaligned_sweep | bytes=4096 | MB/s=21.3333 | KB/s=21333.33 | us=192
PERF flash | flash2_write_aligned_page | bytes=4096 | MB/s=0.6079 | KB/s=607.90 | us=6738
PERF flash | flash2_write_unaligned_page | bytes=4096 | MB/s=0.6013 | KB/s=601.29 | us=6812
PERF crypto | aes128_cbc | bytes=131072 | MB/s=13.8232 | KB/s=13823.24 | us=9482
PERF crypto | aes128_cbc_dec | bytes=131072 | MB/s=10.8297 | KB/s=10829.71 | us=12103
PERF crypto | aes128_cfb128 | bytes=131072 | MB/s=10.8819 | KB/s=10881.86 | us=12045
PERF crypto | aes128_cfb128_dec | bytes=131072 | MB/s=11.0853 | KB/s=11085.25 | us=11824
PERF crypto | aes128_cfb8 | bytes=131072 | MB/s=0.6854 | KB/s=685.37 | us=191242
PERF crypto | aes128_cfb8_dec | bytes=131072 | MB/s=0.6769 | KB/s=676.89 | us=193638
PERF crypto | aes128_ctr | bytes=131072 | MB/s=16.7783 | KB/s=16778.29 | us=7812
PERF crypto | aes128_ecb | bytes=131072 | MB/s=9.8100 | KB/s=9810.04 | us=13361
PERF crypto | aes128_ecb_dec | bytes=131072 | MB/s=8.2295 | KB/s=8229.55 | us=15927
PERF crypto | aes128_ofb | bytes=131072 | MB/s=11.3817 | KB/s=11381.73 | us=11516
PERF crypto | aes128_xts | bytes=131072 | MB/s=9.9644 | KB/s=9964.42 | us=13154
PERF crypto | aes128_xts_dec | bytes=131072 | MB/s=8.3827 | KB/s=8382.71 | us=15636
PERF crypto | aes256_cbc | bytes=131072 | MB/s=11.4493 | KB/s=11449.34 | us=11448
PERF crypto | aes256_cbc_dec | bytes=131072 | MB/s=7.4161 | KB/s=7416.09 | us=17674
PERF crypto | aes256_cfb128 | bytes=131072 | MB/s=8.8317 | KB/s=8831.75 | us=14841
PERF crypto | aes256_cfb128_dec | bytes=131072 | MB/s=8.9469 | KB/s=8946.89 | us=14650
PERF crypto | aes256_cfb8 | bytes=131072 | MB/s=0.5497 | KB/s=549.65 | us=238463
PERF crypto | aes256_cfb8_dec | bytes=131072 | MB/s=0.5504 | KB/s=550.38 | us=238149
PERF crypto | aes256_ctr | bytes=131072 | MB/s=13.4034 | KB/s=13403.42 | us=9779
PERF crypto | aes256_ecb | bytes=131072 | MB/s=8.1044 | KB/s=8104.37 | us=16173
PERF crypto | aes256_ecb_dec | bytes=131072 | MB/s=5.8874 | KB/s=5887.44 | us=22263
PERF crypto | aes256_ofb | bytes=131072 | MB/s=9.1429 | KB/s=9142.86 | us=14336
PERF crypto | aes256_xts | bytes=131072 | MB/s=8.2596 | KB/s=8259.63 | us=15869
PERF crypto | aes256_xts_dec | bytes=131072 | MB/s=5.9689 | KB/s=5968.94 | us=21959
PERF crypto | sm4_ctr | bytes=131072 | MB/s=19.0539 | KB/s=19053.93 | us=6879
PERF crypto | sm4_ctr_dec | bytes=131072 | MB/s=19.0539 | KB/s=19053.93 | us=6879
PERF crypto | sm4_ecb | bytes=131072 | MB/s=43.9987 | KB/s=43998.66 | us=2979
PERF crypto | sm4_ecb_dec | bytes=131072 | MB/s=44.0134 | KB/s=44013.43 | us=2978
PERF crypto | sm4_gcm_dec | bytes=131072 | MB/s=6.6470 | KB/s=6646.99 | us=19719
PERF crypto | sm4_gcm_enc | bytes=131072 | MB/s=6.6467 | KB/s=6646.65 | us=19720
PERF crypto | sha256 | step=1024 | bytes=131072 | MB/s=32.9244 | KB/s=32924.39 | us=3981
PERF crypto | sha256 | step=2048 | bytes=131072 | MB/s=47.9590 | KB/s=47959.02 | us=2733
PERF crypto | sha256 | step=4096 | bytes=131072 | MB/s=62.3855 | KB/s=62385.53 | us=2101
PERF crypto | sha256 | step=8192 | bytes=131072 | MB/s=60.5413 | KB/s=60541.34 | us=2165
PERF crypto | sha256 | step=16384 | bytes=131072 | MB/s=67.6326 | KB/s=67632.61 | us=1938
PERF crypto | sha256 | step=32768 | bytes=131072 | MB/s=71.9385 | KB/s=71938.53 | us=1822
PERF crypto | sha256 | step=65536 | bytes=131072 | MB/s=74.3460 | KB/s=74346.00 | us=1763
PERF crypto | sha256 | step=131072 | bytes=131072 | MB/s=75.4154 | KB/s=75415.42 | us=1738
PERF crypto | sha256_unaligned | step=1024 | bytes=131072 | MB/s=12.7254 | KB/s=12725.44 | us=10300
PERF crypto | sha256_unaligned | step=2048 | bytes=131072 | MB/s=12.8100 | KB/s=12810.01 | us=10232
PERF crypto | sha256_unaligned | step=4096 | bytes=131072 | MB/s=12.8464 | KB/s=12846.42 | us=10203
PERF crypto | sha256_unaligned | step=8192 | bytes=131072 | MB/s=12.8919 | KB/s=12891.91 | us=10167
PERF crypto | sha256_unaligned | step=16384 | bytes=131072 | MB/s=12.9148 | KB/s=12914.77 | us=10149
PERF crypto | sha256_unaligned | step=32768 | bytes=131072 | MB/s=12.9262 | KB/s=12926.23 | us=10140
PERF crypto | sha256_unaligned | step=65536 | bytes=131072 | MB/s=12.9313 | KB/s=12931.33 | us=10136
PERF crypto | sha256_unaligned | step=131072 | bytes=131072 | MB/s=12.9339 | KB/s=12933.89 | us=10134
PERF crypto | sha512 | step=1024 | bytes=131072 | MB/s=66.1312 | KB/s=66131.18 | us=1982
PERF crypto | sha512 | step=2048 | bytes=131072 | MB/s=115.9929 | KB/s=115992.92 | us=1130
PERF crypto | sha512 | step=4096 | bytes=131072 | MB/s=178.8158 | KB/s=178815.83 | us=733
PERF crypto | sha512 | step=8192 | bytes=131072 | MB/s=229.5482 | KB/s=229548.16 | us=571
PERF crypto | sha512 | step=16384 | bytes=131072 | MB/s=266.9491 | KB/s=266949.08 | us=491
PERF crypto | sha512 | step=32768 | bytes=131072 | MB/s=293.2260 | KB/s=293225.95 | us=447
PERF crypto | sha512 | step=65536 | bytes=131072 | MB/s=305.5291 | KB/s=305529.14 | us=429
PERF crypto | sha512 | step=131072 | bytes=131072 | MB/s=312.8210 | KB/s=312821.00 | us=419
PERF crypto | sha512_unaligned | step=1024 | bytes=131072 | MB/s=31.0597 | KB/s=31059.72 | us=4220
PERF crypto | sha512_unaligned | step=2048 | bytes=131072 | MB/s=31.4246 | KB/s=31424.60 | us=4171
PERF crypto | sha512_unaligned | step=4096 | bytes=131072 | MB/s=31.6446 | KB/s=31644.62 | us=4142
PERF crypto | sha512_unaligned | step=8192 | bytes=131072 | MB/s=31.7750 | KB/s=31775.03 | us=4125
PERF crypto | sha512_unaligned | step=16384 | bytes=131072 | MB/s=31.8213 | KB/s=31821.32 | us=4119
PERF crypto | sha512_unaligned | step=32768 | bytes=131072 | MB/s=31.8600 | KB/s=31859.99 | us=4114
PERF crypto | sha512_unaligned | step=65536 | bytes=131072 | MB/s=31.8677 | KB/s=31867.74 | us=4113
PERF crypto | sha512_unaligned | step=131072 | bytes=131072 | MB/s=31.8910 | KB/s=31891.00 | us=4110
PERF crypto | sm3 | step=1024 | bytes=131072 | MB/s=33.0573 | KB/s=33057.25 | us=3965
PERF crypto | sm3 | step=2048 | bytes=131072 | MB/s=48.0645 | KB/s=48064.54 | us=2727
PERF crypto | sm3 | step=4096 | bytes=131072 | MB/s=62.4450 | KB/s=62444.97 | us=2099
PERF crypto | sm3 | step=8192 | bytes=131072 | MB/s=60.5973 | KB/s=60597.32 | us=2163
PERF crypto | sm3 | step=16384 | bytes=131072 | MB/s=67.7725 | KB/s=67772.49 | us=1934
PERF crypto | sm3 | step=32768 | bytes=131072 | MB/s=71.9780 | KB/s=71978.03 | us=1821
PERF crypto | sm3 | step=65536 | bytes=131072 | MB/s=74.3460 | KB/s=74346.00 | us=1763
PERF crypto | sm3 | step=131072 | bytes=131072 | MB/s=75.4154 | KB/s=75415.42 | us=1738
PERF crypto | sm3_unaligned | step=1024 | bytes=131072 | MB/s=12.7589 | KB/s=12758.88 | us=10273
PERF crypto | sm3_unaligned | step=2048 | bytes=131072 | MB/s=12.8175 | KB/s=12817.52 | us=10226
PERF crypto | sm3_unaligned | step=4096 | bytes=131072 | MB/s=12.8502 | KB/s=12850.20 | us=10200
PERF crypto | sm3_unaligned | step=8192 | bytes=131072 | MB/s=12.8932 | KB/s=12893.17 | us=10166
PERF crypto | sm3_unaligned | step=16384 | bytes=131072 | MB/s=12.9160 | KB/s=12916.04 | us=10148
PERF crypto | sm3_unaligned | step=32768 | bytes=131072 | MB/s=12.9262 | KB/s=12926.23 | us=10140
PERF crypto | sm3_unaligned | step=65536 | bytes=131072 | MB/s=12.9313 | KB/s=12931.33 | us=10136
PERF crypto | sm3_unaligned | step=131072 | bytes=131072 | MB/s=12.9339 | KB/s=12933.89 | us=10134
```

## 汇总

OVERALL: PASS
