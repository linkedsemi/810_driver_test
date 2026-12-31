# mbedtls 测试报告

- 工程: mbedtls_test
- case: case_all_on_max
- 日期: 2026-12-26 22:59:19
- 板级: ls1028_evb@ram/lsqsh/cpu1
- 环境: tgt_uart=COM31, timeout=420s
- 执行标记: SUCCESSFUL
- 内存兜底: 不可用（内存兜底未执行） — 内存兜底未执行（gdb/dump 失败、超时或符号解析失败）。
- 结果: PASS (73/73)

## 测试项结果

| 测试项 | 结果 | 来源 | 期望 | 实测(INFO) | 失败原因 |
|---|---|---|---|---|---|
| aes128_cbc | ✅ PASS | token | 4 块加密向量 + 解密回环 | algo=aes-128-cbc, bytes=64, us=24 |  |
| aes128_ctr | ✅ PASS | token | 4 块 CTR 向量 + 解密回环 | algo=aes-128-ctr, bytes=64, us=22 |  |
| aes128_ctr_carry | ✅ PASS | token | - | algo=aes-128-ctr, n=4, single_ok=1, segmented_ok=1, roundtrip_ok=1, single_bits=1111, seg_bits=1111 |  |
| aes128_ctr_inplace | ✅ PASS | token | - | algo=aes-128-ctr, bytes=64, inplace_eq_nist=1 |  |
| aes128_ctr_len | ✅ PASS | token | - | algo=aes-128-ctr, lens=1_15_17_31, len1=1, len15=1, len17=1, len31=1, guard_ok=1, us=20 |  |
| aes128_ctr_seg | ✅ PASS | token | - | algo=aes-128-ctr, seg=7+16+41, bytes=64, seg_eq_nist=1, state_after7=1, state_after23=1, nc_off_final=0 |  |
| aes128_ctr_unaligned | ✅ PASS | token | - | algo=aes-128-ctr, bytes=64, unaligned_eq_nist=1 |  |
| aes128_ctr_wrap_ext | ✅ PASS | token | - | algo=aes-128-ctr, n=7, single=7F, seg=7F, post=7F, off=7F |  |
| aes128_gcm | ✅ PASS | token | 2 块 ciphertext + 16B tag + 解密回环 | algo=aes-128-gcm, bytes=32, us=140 |  |
| aes128_xts | ✅ PASS | token | - | algo=aes-128-xts, kat1=1, kat2=1, kat3=1, dec1=1, dec2=1, dec3=1, steal55=1 |  |
| aes128_xts_multi_ctx | ✅ PASS | token | - | algo=aes-128-xts, ctx_a_eq_kat=1, ctx_b_eq_kat=1 |  |
| aes192_256_kat | ✅ PASS | token | - | ecb192=1, cbc192=1, dec192=1, ecb256=1, cbc256=1, dec256=1 |  |
| aes192_ctr | ✅ PASS | token | - | algo=aes-192-ctr, bytes=64, kat_and_roundtrip_ok=1 |  |
| aes256_ctr | ✅ PASS | token | - | algo=aes-256-ctr, bytes=64, kat_and_roundtrip_ok=1 |  |
| aes_alt_null_params | ✅ PASS | token | - | setkey_null_ctx=-33, setkey_null_key=-33, ecb_null_ctx=-33, ecb_null_in=-33, ecb_null_out=-33, cbc_null_ctx=-33, cbc_null_iv=-33, cbc_null_in=-33, cbc_null_out=-33, ctr_null_ncoff=-33, ctr_null_ctx=-33 |  |
| aes_cbc_len_contract | ✅ PASS | token | - | zero_len_ok=1, bad_len_ok=1 |  |
| aes_concurrent_ctx | ✅ PASS | token | - | bytes=8192, interleaved_eq_single_threaded=1 |  |
| aes_ctr_state_contract | ✅ PASS | token | - | algo=aes-128-ctr, bad_off=1, zero=1, zero_part=1, last_byte=1, tail15=1 |  |
| aes_ecb_cbc_unaligned | ✅ PASS | token | - | ecb_unaligned_ok=1, cbc_unaligned_ok=1 |  |
| aes_ecb_order | ✅ PASS | token | - | ecb_eq_nist=1, cbc_eq_nist=1, ctr_eq_nist=1, ecb=69c4e0d86a7b0430d8cdb78070b4c55a, cbc=69c4e0d86a7b0430d8cdb78070b4c55a, ctr=69c4e0d86a7b0430d8cdb78070b4c55a, nist=69c4e0d86a7b0430d8cdb78070b4c55a |  |
| sm4_cbc | ✅ PASS | token | 32B CBC 向量 + 解密回环 | algo=sm4-cbc, bytes=32, us=15 |  |
| sm4_ctr | ✅ PASS | token | 32B CTR 向量 + 解密回环 | algo=sm4-ctr, bytes=32, us=12 |  |
| sm4_ctr_contract | ✅ PASS | token | - | single=1, seg=1, state=1, len15=1, len17=1, inplace=1 |  |
| sm4_ctr_nc_off_guard | ✅ PASS | token | - | nc_off16_rejected=1 |  |
| sm4_ecb | ✅ PASS | token | 32B 加密向量 + 解密回环 | algo=sm4-ecb, bytes=32, us=10 |  |
| sm4_ecb_contract | ✅ PASS | token | - | zero=1, odd17=1, over20=1, valid=1, inplace_dec=1 |  |
| sm4_gcm_contract | ✅ PASS | token | - | null_ctx=1, null_key=1, bad_iv=1, short_tag=1, long_tag=1, bad_aad=1, null_in=1, null_out=1, empty=1, valid=1 |  |
| sm4_gcm_inplace | ✅ PASS | token | - | enc=1, dec=1 |  |
| sm4_gcm_kat | ✅ PASS | token | - | algo=sm4-gcm, n=5, ok_mask=1F |  |
| p256_kat | ✅ PASS | token | 黄金 r/s + verify=0 | curve=p256, mode=fixed_k_kat, us=4476 |  |
| p256_keygen | ✅ PASS | token | verify=0 | curve=p256, mode=keygen_sign_verify, keygen_us=17683, sign_us=2577, verify_us=1775 |  |
| p384_keygen | ✅ PASS | token | verify=0 | curve=p384, mode=keygen_sign_verify, keygen_us=28120, sign_us=5842, verify_us=4154 |  |
| sm2_keygen | ✅ PASS | token | verify=0 | curve=sm2, mode=keygen_sign_verify, keygen_us=304172, sign_us=3210, verify_us=1869 |  |
| concurrent_sign_verify | ✅ PASS | token | - | - |  |
| genkey_fixed_rng | ✅ PASS | token | - | - |  |
| scheme_api_arguments | ✅ PASS | token | - | - |  |
| sign_bad_nonce | ✅ PASS | token | - | - |  |
| sign_bad_private_key | ✅ PASS | token | - | - |  |
| sign_matches_software_golden | ✅ PASS | token | - | - |  |
| sign_verify_all_schemes | ✅ PASS | token | - | - |  |
| sign_verify_vectors | ✅ PASS | token | - | - |  |
| verify_negative | ✅ PASS | token | - | - |  |
| sha224_kat | ✅ PASS | token | 4 短向量 + 百万'a' | algo=sha224, vecs=5, long_bytes=1000000, us=213806 |  |
| sha256_alt_null_params | ✅ PASS | token | - | starts_null_ctx=-116, update_null_input=-116 |  |
| sha256_kat | ✅ PASS | token | 4 短向量 + 百万'a'=cdc76e5c... | algo=sha256, vecs=5, long_bytes=1000000, us=214756 |  |
| sha384_kat | ✅ PASS | token | 4 短向量 + 百万'a' | algo=sha384, vecs=5, long_bytes=1000000, us=151582 |  |
| sha512_alt_null_params | ✅ PASS | token | - | starts_null_ctx=-117, update_null_input=-117 |  |
| sha512_kat | ✅ PASS | token | 4 短向量 + 百万'a' | algo=sha512, vecs=5, long_bytes=1000000, us=152102 |  |
| sm3_kat | ✅ PASS | token | 4 短向量 + 百万'a' | algo=sm3, vecs=5, long_bytes=1000000, us=516755 |  |
| concurrent_hash_ecdsa | ✅ PASS | token | - | loops=5, sha_ret=0, ecdsa_ret=0 |  |
| base_mult | ✅ PASS | token | (rx,ry) 与 NIST 向量一致 | - |  |
| field_bytes | ✅ PASS | token | 返回 32/48/66 | - |  |
| point_add | ✅ PASS | token | (rx,ry) 与 NIST 向量一致 | - |  |
| scalar_mult | ✅ PASS | token | (rx,ry) 与 NIST 向量一致 | - |  |
| stress_reentry | ✅ PASS | token | 全部 ret=0 | - |  |
| aes_bad_params | ✅ PASS | token | **仅断言文档化契约**：错误 keybits 返回非 0；合法 setkey 返回 0（NULL 断言已移入 `aes… | - |  |
| ecdsa_tamper_verify | ✅ PASS | token | ret != 0 | - |  |
| heap_stress_keygen | ✅ PASS | token | - | loops=16, pre_used=0, base_used=0, first_after=0, max_after=0, post_used=0, peak_used=2812, peak_blocks=49, heap=65536 |  |
| pointops_base_mult_bad | ✅ PASS | token | ret != 0 | - |  |
| pointops_field_bytes_bad | ✅ PASS | token | ret != 0（-EINVAL） | - |  |
| pointops_point_add_bad | ✅ PASS | token | ret != 0 | - |  |
| pointops_scalar_mult_bad | ✅ PASS | token | ret != 0 | - |  |
| rsa_key_mismatch | ✅ PASS | token | ret != 0 | - |  |
| rsa_keygen_non_f4_fallback | ✅ PASS | token | ret=0 + check_privkey=0 | - |  |
| sha256_bad_params | ✅ PASS | token | **is224=2 返回非 0**（文档化）；len=0 合法；reset 后再 update 正常 | - |  |
| sha384_bad_params | ✅ PASS | token | **is384=2 返回非 0**（文档化）；合法 starts+update 正常 | - |  |
| sm4_bad_params | ✅ PASS | token | 全部返回非 0；合法入参仍返回 0 | - |  |
| rsa2048_keygen | ✅ PASS | token | check=0 + verify=0 | algo=rsa2048, keylen=2048, exponent=65537, time_ms=1477 |  |
| rsa2048_modexp | ✅ PASS | token | decrypt(黄金密文)==黄金明文；sign==黄金签名；verify=0 | algo=rsa2048, stage=signverify, us=67607 |  |
| rsa2048_otbn_hit | ✅ PASS | token | - | hook_ret=0, imem_firmware=8 |  |
| rsa3072_modexp | ✅ PASS | token | decrypt 黄金明文；sign/verify 回环 | algo=rsa3072, stage=signverify, us=212707 |  |
| rsa4096_modexp | ✅ PASS | token | decrypt 黄金明文；sign/verify 回环 | algo=rsa4096, stage=signverify, us=490474 |  |
| concurrent_otbn_hash_ecc | ✅ PASS | token | 两线程均完成、ret=0、不崩溃 | loops=5, sha_ret=0, ecdsa_ret=0 |  |

## 汇总

OVERALL: PASS
