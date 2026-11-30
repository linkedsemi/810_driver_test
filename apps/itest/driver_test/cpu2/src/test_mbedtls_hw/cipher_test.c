/* ----------------------------------------------------------------------------
 * cpu2 代码区暂缓开关（2026-11-27）
 *
 * prot cpu2 包络只有 ram_ro 376 KiB（代码+rodata）。实测（全部 29 例保留、
 * AES+SM4 硬件 ALT）：对象级 code 23.4K + rodata 22.5K + AES/SM4/GCM 库 8.5K
 * = 约 54 KiB；再加框架为 29 例生成的 catalog 约 21.8K 与 libc 格式化等，
 * 链接后 ROM 增量约 88 KiB（本板 392→480 KiB，>412K 溢出 69,632 B）。
 * 仅把 3x8K bss 改成 malloc 只减数据区（−24 KiB 静态 RAM），对 rodata 无帮助，
 * 所以单靠缓冲压缩无法放进 376K。
 * 用例源码保持完整，仅编译期关闭；hash 套件不受影响。
 *
 * 恢复条件：把 cipher 代码与向量移出 ram_ro（flash 执行区）或平台放宽
 * ram_ro —— 保留全部用例时增量下限约 76 KiB，远超 376K 的余量。满足后把下面
 * MT_MBEDTLS_HW_CIPHER 改成 1，并在 suite.yaml 的 suites 里加回 cipher
 * （sources 已包含本文件）。
 * -------------------------------------------------------------------------- */
#ifndef MT_MBEDTLS_HW_CIPHER
#define MT_MBEDTLS_HW_CIPHER 0
#endif

#if MT_MBEDTLS_HW_CIPHER

/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cipher 套件：AES-128-CBC 加解密 + SM4-ECB/CBC 加解密（标准向量）。
 *
 * 判定 = 标准向量逐字节比对 + 解密回环（expected/cipher_vectors.h）。
 * AES 走 mbedtls 通用 cipher API；SM4 走 LINKEDSEMI sm4_alt 硬件接口
 * （仅 CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT=y 的 case 编译：
 * case_hw_otbn_mix）。sm4_alt 只有 ECB/CTR 原语、无 CBC API（共享树现状，
 * 未改动），SM4-CBC 在测试层用 ECB 原语组合（CBC 语义标准链接），并与
 * OpenSSL 生成的标准 CBC 向量比对——ECB 原语 + 链接逻辑一起被 KAT 覆盖。
 */

#include "mbedtls_test_protocol.h"
#include "mbedtls_test.h"
#include "ztest_glue.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include <mbedtls/aes.h>
#include <mbedtls/gcm.h>
#include "cipher_vectors.h"
#include "cipher_vectors_extra.h"
#include "cipher_vectors_ctr_wrap.h"
#include "cipher_vectors_sm4_gcm.h"

#if defined(CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT)
#include <mbedtls/sm4_alt.h>
#define MT_SM4_BLOCK 16
#endif

ZTEST_SUITE(cipher, NULL, NULL, NULL, NULL, NULL);

/* ---- AES-128-CBC：NIST SP800-38A F.2.1（4 块，加密向量 + 解密回环） ---- */
ZTEST(cipher, aes128_cbc)
{
	mbedtls_aes_context aes;
	unsigned char key[16], iv0[16], iv[16], pt[64], ct[64], dec[64];
	uint32_t t0, us;
	int ret;

	/* mbedtls_aes_crypt_cbc 原地更新 IV → 加/解密各用一份拷贝，
	 * iv0 保持初始向量原件 */
	ret = mt_unhexify(key, MT_AES128CBC_KEY);
	if (ret == 16) {
		ret = mt_unhexify(iv0, MT_AES128CBC_IV);
	}
	if (ret == 16) {
		ret = mt_unhexify(pt, MT_AES128CBC_PT);
	}
	zassert_equal(ret, 64, "aes vector unhexify ret=%d", ret);
	memcpy(iv, iv0, sizeof(iv));

	t0 = k_cycle_get_32();

	mbedtls_aes_init(&aes);
	ret = mbedtls_aes_setkey_enc(&aes, key, 128);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT,
					    sizeof(pt), iv, pt, ct);
	}
	if (ret == 0) {
		uint8_t exp_ct[64];

		zassert_equal(mt_unhexify(exp_ct, MT_AES128CBC_CT), 64,
			      "aes ct hex invalid");
		mt_assert_mem_eq(ct, exp_ct, sizeof(pt), "aes128-cbc enc");
	}

	/* 解密回环：setkey_dec（AES 解密轮密钥路径），IV 用初始向量原件拷贝 */
	if (ret == 0) {
		memcpy(iv, iv0, sizeof(iv));
		ret = mbedtls_aes_setkey_dec(&aes, key, 128);
		if (ret == 0) {
			ret = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_DECRYPT,
						    sizeof(ct), iv, ct, dec);
		}
		if (ret == 0) {
			mt_assert_mem_eq(dec, pt, sizeof(pt), "aes128-cbc dec");
		}
	}
	mbedtls_aes_free(&aes);

	us = (uint32_t)k_cyc_to_us_floor64(k_cycle_get_32() - t0);
	ZT_INFO("aes128_cbc", "algo=aes-128-cbc,bytes=%u,us=%u",
		(unsigned int)sizeof(pt), us);
	zassert_equal(ret, 0, "aes128_cbc ret=%d", ret);
}

#if defined(CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT)
/* ---- SM4-ECB：draft-ribose-cfrg-sm4-10 A.2.1.1（加密向量 + 解密回环） ----
 * sm4_alt 硬件路径按 uint32_t 访问缓冲 → 缓冲 4 字节对齐。 */
ZTEST(cipher, sm4_ecb)
{
	mbedtls_sm4_context sm4;
	unsigned char key[16] __attribute__((aligned(4)));
	unsigned char pt[32] __attribute__((aligned(4)));
	unsigned char enc[32] __attribute__((aligned(4)));
	unsigned char dec[32] __attribute__((aligned(4)));
	uint32_t t0, us;
	int ret;

	zassert_equal(mt_unhexify(key, MT_SM4_KEY), 16, "sm4 key hex invalid");
	zassert_equal(mt_unhexify(pt, MT_SM4_PT), 32, "sm4 pt hex invalid");

	t0 = k_cycle_get_32();

	mbedtls_sm4_init(&sm4);
	ret = mbedtls_sm4_setkey_enc(&sm4, key);
	if (ret == 0) {
		ret = mbedtls_sm4_crypt_ecb(&sm4, MBEDTLS_SM4_ENCRYPT,
					    sizeof(pt), pt, enc);
	}
	if (ret == 0) {
		uint8_t exp_ct[32];

		zassert_equal(mt_unhexify(exp_ct, MT_SM4_ECB_CT), 32,
			      "sm4 ecb ct hex invalid");
		mt_assert_mem_eq(enc, exp_ct, sizeof(pt), "sm4-ecb enc");
	}
	if (ret == 0) {
		ret = mbedtls_sm4_crypt_ecb(&sm4, MBEDTLS_SM4_DECRYPT,
					    sizeof(enc), enc, dec);
		if (ret == 0) {
			mt_assert_mem_eq(dec, pt, sizeof(pt), "sm4-ecb dec");
		}
	}
	mbedtls_sm4_free(&sm4);

	us = (uint32_t)k_cyc_to_us_floor64(k_cycle_get_32() - t0);
	ZT_INFO("sm4_ecb", "algo=sm4-ecb,bytes=%u,us=%u",
		(unsigned int)sizeof(pt), us);
	zassert_equal(ret, 0, "sm4_ecb ret=%d", ret);
}

/* ---- SM4-CBC：CBC 语义用 sm4_alt 的 ECB 原语在测试层组合（见文件头），
 * 与 OpenSSL 生成的标准 CBC 向量比对 + 解密回环。 ---- */
static int sm4_cbc_crypt(mbedtls_sm4_context *sm4, unsigned char *out,
			 const unsigned char *in, size_t len,
			 const unsigned char *iv, bool encrypt)
{
	unsigned char chain[MT_SM4_BLOCK] __attribute__((aligned(4)));
	int ret = 0;

	memcpy(chain, iv, sizeof(chain));

	for (size_t off = 0; off < len && ret == 0; off += MT_SM4_BLOCK) {
		unsigned char block[MT_SM4_BLOCK] __attribute__((aligned(4)));
		unsigned char x[MT_SM4_BLOCK] __attribute__((aligned(4)));

		memcpy(block, in + off, MT_SM4_BLOCK);
		if (encrypt) {
			for (int i = 0; i < MT_SM4_BLOCK; i++) {
				x[i] = block[i] ^ chain[i];
			}
			ret = mbedtls_sm4_crypt_ecb(sm4, MBEDTLS_SM4_ENCRYPT,
						    MT_SM4_BLOCK, x, out + off);
			memcpy(chain, out + off, MT_SM4_BLOCK);
		} else {
			ret = mbedtls_sm4_crypt_ecb(sm4, MBEDTLS_SM4_DECRYPT,
						    MT_SM4_BLOCK, in + off, x);
			if (ret == 0) {
				for (int i = 0; i < MT_SM4_BLOCK; i++) {
					out[off + i] = x[i] ^ chain[i];
				}
				memcpy(chain, in + off, MT_SM4_BLOCK);
			}
		}
	}
	return ret;
}

ZTEST(cipher, sm4_cbc)
{
	mbedtls_sm4_context sm4;
	unsigned char key[16] __attribute__((aligned(4)));
	unsigned char iv[16] __attribute__((aligned(4)));
	unsigned char pt[32] __attribute__((aligned(4)));
	unsigned char enc[32] __attribute__((aligned(4)));
	unsigned char dec[32] __attribute__((aligned(4)));
	uint32_t t0, us;
	int ret;

	zassert_equal(mt_unhexify(key, MT_SM4_KEY), 16, "sm4 key hex invalid");
	zassert_equal(mt_unhexify(pt, MT_SM4_PT), 32, "sm4 pt hex invalid");
	memcpy(iv, key, sizeof(iv));   /* 本向量 key=IV */

	t0 = k_cycle_get_32();

	mbedtls_sm4_init(&sm4);
	ret = mbedtls_sm4_setkey_enc(&sm4, key);
	if (ret == 0) {
		ret = sm4_cbc_crypt(&sm4, enc, pt, sizeof(pt), iv, true);
	}
	if (ret == 0) {
		uint8_t exp_ct[32];

		zassert_equal(mt_unhexify(exp_ct, MT_SM4_CBC_CT), 32,
			      "sm4 cbc ct hex invalid");
		mt_assert_mem_eq(enc, exp_ct, sizeof(pt), "sm4-cbc enc");
	}
	if (ret == 0) {
		ret = sm4_cbc_crypt(&sm4, dec, enc, sizeof(enc), iv, false);
		if (ret == 0) {
			mt_assert_mem_eq(dec, pt, sizeof(pt), "sm4-cbc dec");
		}
	}
	mbedtls_sm4_free(&sm4);

	us = (uint32_t)k_cyc_to_us_floor64(k_cycle_get_32() - t0);
	ZT_INFO("sm4_cbc", "algo=sm4-cbc,bytes=%u,us=%u",
		(unsigned int)sizeof(pt), us);
	zassert_equal(ret, 0, "sm4_cbc ret=%d", ret);
}

/* ---- SM4-CTR：draft-ribose-cfrg-sm4-10 A.2.5.1 风格向量 ---- */
ZTEST(cipher, sm4_ctr)
{
	mbedtls_sm4_context sm4;
	unsigned char key[16] __attribute__((aligned(4)));
	unsigned char iv[16] __attribute__((aligned(4)));
	unsigned char nonce[16] __attribute__((aligned(4)));
	unsigned char sb[16] __attribute__((aligned(4)));
	unsigned char pt[32] __attribute__((aligned(4)));
	unsigned char enc[32] __attribute__((aligned(4)));
	unsigned char dec[32] __attribute__((aligned(4)));
	size_t off;
	uint32_t t0, us;
	int ret;

	zassert_equal(mt_unhexify(key, MT_SM4CTR_KEY), 16, "sm4 ctr key hex invalid");
	zassert_equal(mt_unhexify(iv, MT_SM4CTR_IV), 16, "sm4 ctr iv hex invalid");
	zassert_equal(mt_unhexify(pt, MT_SM4CTR_PT), 32, "sm4 ctr pt hex invalid");

	t0 = k_cycle_get_32();

	mbedtls_sm4_init(&sm4);
	ret = mbedtls_sm4_setkey_enc(&sm4, key);
	if (ret == 0) {
		memcpy(nonce, iv, sizeof(nonce));
		memset(sb, 0, sizeof(sb));
		off = 0;
		ret = mbedtls_sm4_crypt_ctr(&sm4, sizeof(pt), &off, nonce, sb,
					    pt, enc);
	}
	if (ret == 0) {
		uint8_t exp_ct[32];

		zassert_equal(mt_unhexify(exp_ct, MT_SM4CTR_CT), 32,
			      "sm4 ctr ct hex invalid");
		mt_assert_mem_eq(enc, exp_ct, sizeof(pt), "sm4-ctr enc");
	}
	if (ret == 0) {
		memcpy(nonce, iv, sizeof(nonce));
		memset(sb, 0, sizeof(sb));
		off = 0;
		ret = mbedtls_sm4_crypt_ctr(&sm4, sizeof(enc), &off, nonce, sb,
					    enc, dec);
		if (ret == 0) {
			mt_assert_mem_eq(dec, pt, sizeof(pt), "sm4-ctr dec");
		}
	}
	mbedtls_sm4_free(&sm4);

	us = (uint32_t)k_cyc_to_us_floor64(k_cycle_get_32() - t0);
	ZT_INFO("sm4_ctr", "algo=sm4-ctr,bytes=%u,us=%u",
		(unsigned int)sizeof(pt), us);
	zassert_equal(ret, 0, "sm4_ctr ret=%d", ret);
}

/* ======================================================================
 * 2026-11-23 sm4_alt.c API rewrite: setkey_enc/dec + crypt_ecb/crypt_ctr
 * with explicit state, plus the new SM4-GCM one-shot API.
 *
 * Boundary coverage added here:
 *   - ECB length contract (0 / non-block rejected, in-place round trip)
 *   - CTR streaming state (nc_off / stream_block / nonce_counter) and
 *     partial lengths, plus the mbedtls nc_off range guard
 *   - GCM KATs (RFC 8998 A.1 + empty AAD / empty PT / partial tag /
 *     non-block PT), tag rejection with output zeroization, and in-place
 *     decrypt (the branch fixed by d39566f71)
 * ====================================================================== */

/* Big-endian 16-byte counter increment, independent of the driver. */
static void sm4_test_ctr_inc(unsigned char c[16])
{
	for (int i = 15; i >= 0; i--) {
		if (++c[i] != 0) {
			break;
		}
	}
}

/* ---- ECB length contract ---- */
ZTEST(cipher, sm4_ecb_contract)
{
	mbedtls_sm4_context sm4;
	unsigned char key[16] __attribute__((aligned(4)));
	unsigned char pt[32] __attribute__((aligned(4)));
	unsigned char exp[32] __attribute__((aligned(4)));
	unsigned char buf[32] __attribute__((aligned(4)));
	unsigned char out[32] __attribute__((aligned(4)));
	int zero_len, odd_len, over_len, valid, inplace;
	int ret;

	zassert_equal(mt_unhexify(key, MT_SM4_KEY), 16, "sm4 key hex invalid");
	zassert_equal(mt_unhexify(pt, MT_SM4_PT), 32, "sm4 pt hex invalid");
	zassert_equal(mt_unhexify(exp, MT_SM4_ECB_CT), 32, "sm4 ct hex invalid");

	mbedtls_sm4_init(&sm4);
	zassert_equal(mbedtls_sm4_setkey_enc(&sm4, key), 0, "sm4 setkey failed");

	zero_len = mbedtls_sm4_crypt_ecb(&sm4, MBEDTLS_SM4_ENCRYPT, 0, pt, out) != 0;
	odd_len = mbedtls_sm4_crypt_ecb(&sm4, MBEDTLS_SM4_ENCRYPT, 17, pt, out) != 0;
	over_len = mbedtls_sm4_crypt_ecb(&sm4, MBEDTLS_SM4_ENCRYPT, 20, pt, out) != 0;

	ret = mbedtls_sm4_crypt_ecb(&sm4, MBEDTLS_SM4_ENCRYPT, sizeof(pt), pt, out);
	valid = (ret == 0) && (memcmp(out, exp, sizeof(pt)) == 0);

	memcpy(buf, exp, sizeof(buf));
	ret = mbedtls_sm4_crypt_ecb(&sm4, MBEDTLS_SM4_DECRYPT, sizeof(buf), buf, buf);
	inplace = (ret == 0) && (memcmp(buf, pt, sizeof(pt)) == 0);

	mbedtls_sm4_free(&sm4);

	ZT_INFO("sm4_ecb_contract",
		"zero=%d,odd17=%d,over20=%d,valid=%d,inplace_dec=%d",
		zero_len, odd_len, over_len, valid, inplace);

	zassert_true(zero_len, "sm4 ecb length=0 accepted");
	zassert_true(odd_len, "sm4 ecb length=17 accepted");
	zassert_true(over_len, "sm4 ecb length=20 accepted");
	zassert_true(valid, "sm4 ecb valid-length KAT failed");
	zassert_true(inplace, "sm4 ecb in-place decrypt failed");
}

/* ---- CTR streaming contract ---- */
ZTEST(cipher, sm4_ctr_contract)
{
	mbedtls_sm4_context sm4;
	unsigned char key[16] __attribute__((aligned(4)));
	unsigned char iv[16] __attribute__((aligned(4)));
	unsigned char nonce[16] __attribute__((aligned(4)));
	unsigned char sb[16] __attribute__((aligned(4)));
	unsigned char pt[32] __attribute__((aligned(4)));
	unsigned char exp[32] __attribute__((aligned(4)));
	unsigned char ct[32] __attribute__((aligned(4)));
	unsigned char seg[32] __attribute__((aligned(4)));
	unsigned char cnt1[16], cnt2[16];
	size_t off;
	int single_ok, seg_ok, state_ok, len15_ok, len17_ok, inplace_ok;
	int ret;

	zassert_equal(mt_unhexify(key, MT_SM4CTR_KEY), 16, "sm4 ctr key hex invalid");
	zassert_equal(mt_unhexify(iv, MT_SM4CTR_IV), 16, "sm4 ctr iv hex invalid");
	zassert_equal(mt_unhexify(pt, MT_SM4CTR_PT), 32, "sm4 ctr pt hex invalid");
	zassert_equal(mt_unhexify(exp, MT_SM4CTR_CT), 32, "sm4 ctr ct hex invalid");

	memcpy(cnt1, iv, sizeof(cnt1));
	sm4_test_ctr_inc(cnt1);
	memcpy(cnt2, cnt1, sizeof(cnt2));
	sm4_test_ctr_inc(cnt2);

	mbedtls_sm4_init(&sm4);
	zassert_equal(mbedtls_sm4_setkey_enc(&sm4, key), 0, "sm4 ctr setkey failed");

	memcpy(nonce, iv, sizeof(nonce));
	memset(sb, 0, sizeof(sb));
	off = 0;
	ret = mbedtls_sm4_crypt_ctr(&sm4, sizeof(pt), &off, nonce, sb, pt, ct);
	single_ok = (ret == 0) && (memcmp(ct, exp, sizeof(pt)) == 0) && (off == 0);

	/* Segment 7 + 16 + 9: check ciphertext and the exposed state. */
	memcpy(nonce, iv, sizeof(nonce));
	memset(sb, 0, sizeof(sb));
	off = 0;
	ret = mbedtls_sm4_crypt_ctr(&sm4, 7, &off, nonce, sb, pt, seg);
	state_ok = (ret == 0) && (off == 7) && (memcmp(nonce, cnt1, 16) == 0);
	if (ret == 0) {
		ret = mbedtls_sm4_crypt_ctr(&sm4, 16, &off, nonce, sb,
					    pt + 7, seg + 7);
	}
	state_ok = state_ok && (ret == 0) && (off == 7) &&
		   (memcmp(nonce, cnt2, 16) == 0);
	if (ret == 0) {
		ret = mbedtls_sm4_crypt_ctr(&sm4, 9, &off, nonce, sb,
					    pt + 23, seg + 23);
	}
	state_ok = state_ok && (ret == 0) && (off == 0) &&
		   (memcmp(nonce, cnt2, 16) == 0);
	seg_ok = state_ok && (memcmp(seg, exp, sizeof(pt)) == 0);

	/* Partial lengths from a fresh state. */
	memcpy(nonce, iv, sizeof(nonce));
	memset(sb, 0, sizeof(sb));
	off = 0;
	ret = mbedtls_sm4_crypt_ctr(&sm4, 15, &off, nonce, sb, pt, ct);
	len15_ok = (ret == 0) && (memcmp(ct, exp, 15) == 0) && (off == 15);

	memcpy(nonce, iv, sizeof(nonce));
	memset(sb, 0, sizeof(sb));
	off = 0;
	ret = mbedtls_sm4_crypt_ctr(&sm4, 17, &off, nonce, sb, pt, ct);
	len17_ok = (ret == 0) && (memcmp(ct, exp, 17) == 0) && (off == 1);

	/* In-place. */
	memcpy(seg, pt, sizeof(seg));
	memcpy(nonce, iv, sizeof(nonce));
	memset(sb, 0, sizeof(sb));
	off = 0;
	ret = mbedtls_sm4_crypt_ctr(&sm4, sizeof(seg), &off, nonce, sb, seg, seg);
	inplace_ok = (ret == 0) && (memcmp(seg, exp, sizeof(seg)) == 0);

	mbedtls_sm4_free(&sm4);

	ZT_INFO("sm4_ctr_contract",
		"single=%d,seg=%d,state=%d,len15=%d,len17=%d,inplace=%d",
		single_ok, seg_ok, state_ok, len15_ok, len17_ok, inplace_ok);

	zassert_true(single_ok, "sm4 ctr single-call KAT failed");
	zassert_true(seg_ok, "sm4 ctr segmented ciphertext differs");
	zassert_true(state_ok, "sm4 ctr nc_off/nonce_counter state wrong");
	zassert_true(len15_ok, "sm4 ctr length=15 failed");
	zassert_true(len17_ok, "sm4 ctr length=17 failed");
	zassert_true(inplace_ok, "sm4 ctr in-place failed");
}

/* ---- CTR nc_off range: mbedtls contract requires 0..15 ---- */
ZTEST(cipher, sm4_ctr_nc_off_guard)
{
	mbedtls_sm4_context sm4;
	unsigned char key[16] __attribute__((aligned(4)));
	unsigned char iv[16] __attribute__((aligned(4)));
	unsigned char nonce[16] __attribute__((aligned(4)));
	unsigned char sb[16] __attribute__((aligned(4)));
	unsigned char pt[32] __attribute__((aligned(4)));
	unsigned char out[16] __attribute__((aligned(4)));
	size_t off;
	int ret;

	zassert_equal(mt_unhexify(key, MT_SM4CTR_KEY), 16, "sm4 ctr key hex invalid");
	zassert_equal(mt_unhexify(iv, MT_SM4CTR_IV), 16, "sm4 ctr iv hex invalid");
	zassert_equal(mt_unhexify(pt, MT_SM4CTR_PT), 32, "sm4 ctr pt hex invalid");

	mbedtls_sm4_init(&sm4);
	zassert_equal(mbedtls_sm4_setkey_enc(&sm4, key), 0, "sm4 ctr setkey failed");

	memcpy(nonce, iv, sizeof(nonce));
	memset(sb, 0, sizeof(sb));
	off = 16;
	ret = mbedtls_sm4_crypt_ctr(&sm4, 16, &off, nonce, sb, pt, out);

	mbedtls_sm4_free(&sm4);

	ZT_INFO("sm4_ctr_nc_off_guard", "nc_off16_rejected=%d", ret != 0);

	/* OOB stream_block[16] read if the driver does not validate nc_off. */
	zassert_not_equal(ret, 0, "nc_off > 15 must be rejected (CTR contract)");
}

/* ---- GCM KAT helper ---- */
struct sm4_gcm_vec {
	const char *name;
	const char *key, *iv, *aad, *pt, *ct, *tag;
	size_t ptlen, aadlen, taglen;
};

static int sm4_gcm_kat_one(const struct sm4_gcm_vec *v)
{
	mbedtls_sm4_gcm_context gcm;
	unsigned char key[16], iv[12], aad[32], pt[64], exp[64], exp_tag[16];
	unsigned char out[64], back[64], tag[16];
	int ret, ok_enc, ok_dec, ok_reject;

	if (mt_unhexify(key, v->key) != 16 ||
	    mt_unhexify(iv, v->iv) != (int)sizeof(iv) ||
	    mt_unhexify(aad, v->aad) != (int)v->aadlen ||
	    mt_unhexify(pt, v->pt) != (int)v->ptlen ||
	    mt_unhexify(exp, v->ct) != (int)v->ptlen ||
	    mt_unhexify(exp_tag, v->tag) != (int)v->taglen) {
		return -1;
	}

	mbedtls_sm4_gcm_init(&gcm);
	if (mbedtls_sm4_gcm_setkey(&gcm, key) != 0) {
		mbedtls_sm4_gcm_free(&gcm);
		return -2;
	}

	memset(out, 0, sizeof(out));
	memset(tag, 0, sizeof(tag));
	ret = mbedtls_sm4_gcm_crypt_and_tag(&gcm, MBEDTLS_SM4_GCM_ENCRYPT,
					    v->ptlen, iv, sizeof(iv),
					    v->aadlen ? aad : NULL, v->aadlen,
					    pt, out, v->taglen, tag);
	ok_enc = (ret == 0) && (memcmp(out, exp, v->ptlen) == 0) &&
		 (memcmp(tag, exp_tag, v->taglen) == 0);

	memset(back, 0, sizeof(back));
	ret = mbedtls_sm4_gcm_auth_decrypt(&gcm, v->ptlen, iv, sizeof(iv),
					   v->aadlen ? aad : NULL, v->aadlen,
					   exp_tag, v->taglen, exp, back);
	ok_dec = (ret == 0) && (memcmp(back, pt, v->ptlen) == 0);

	/* A tampered tag must be rejected and the output zeroized. */
	memset(back, 0xA5, sizeof(back));
	tag[0] ^= 0x01;
	ret = mbedtls_sm4_gcm_auth_decrypt(&gcm, v->ptlen, iv, sizeof(iv),
					   v->aadlen ? aad : NULL, v->aadlen,
					   tag, v->taglen, exp, back);
	ok_reject = 1;
	if (ret == 0) {
		ok_reject = 0;
	}
	for (size_t i = 0; i < v->ptlen; i++) {
		if (back[i] != 0) {
			ok_reject = 0;
		}
	}

	mbedtls_sm4_gcm_free(&gcm);

	return (ok_enc && ok_dec && ok_reject) ? 0 : -3;
}

/* ---- GCM KAT + tag rejection ---- */
ZTEST(cipher, sm4_gcm_kat)
{
	static const struct sm4_gcm_vec v[] = {
		{ "RFC", MT_SM4GCM_RFC_KEY, MT_SM4GCM_RFC_IV, MT_SM4GCM_RFC_AAD,
		  MT_SM4GCM_RFC_PT, MT_SM4GCM_RFC_CT, MT_SM4GCM_RFC_TAG,
		  64, 20, MT_SM4GCM_RFC_TAGLEN },
		{ "V1", MT_SM4GCM_V1_KEY, MT_SM4GCM_V1_IV, MT_SM4GCM_V1_AAD,
		  MT_SM4GCM_V1_PT, MT_SM4GCM_V1_CT, MT_SM4GCM_V1_TAG,
		  MT_SM4GCM_V1_PTLEN, MT_SM4GCM_V1_AADLEN, MT_SM4GCM_V1_TAGLEN },
		{ "V2", MT_SM4GCM_V2_KEY, MT_SM4GCM_V2_IV, MT_SM4GCM_V2_AAD,
		  MT_SM4GCM_V2_PT, MT_SM4GCM_V2_CT, MT_SM4GCM_V2_TAG,
		  MT_SM4GCM_V2_PTLEN, MT_SM4GCM_V2_AADLEN, MT_SM4GCM_V2_TAGLEN },
		{ "V3", MT_SM4GCM_V3_KEY, MT_SM4GCM_V3_IV, MT_SM4GCM_V3_AAD,
		  MT_SM4GCM_V3_PT, MT_SM4GCM_V3_CT, MT_SM4GCM_V3_TAG,
		  MT_SM4GCM_V3_PTLEN, MT_SM4GCM_V3_AADLEN, MT_SM4GCM_V3_TAGLEN },
		{ "V4", MT_SM4GCM_V4_KEY, MT_SM4GCM_V4_IV, MT_SM4GCM_V4_AAD,
		  MT_SM4GCM_V4_PT, MT_SM4GCM_V4_CT, MT_SM4GCM_V4_TAG,
		  MT_SM4GCM_V4_PTLEN, MT_SM4GCM_V4_AADLEN, MT_SM4GCM_V4_TAGLEN },
	};
	unsigned int n = (unsigned int)ARRAY_SIZE(v);
	unsigned int mask = 0;

	for (unsigned int i = 0; i < n; i++) {
		if (sm4_gcm_kat_one(&v[i]) == 0) {
			mask |= 1u << i;
		}
	}

	ZT_INFO("sm4_gcm_kat", "algo=sm4-gcm,n=%u,ok_mask=%X", n, mask);
	zassert_equal(mask, (1u << n) - 1,
		      "SM4-GCM KAT/decrypt/tag-reject failed (mask=%X)", mask);
}

/* ---- GCM in-place encrypt/decrypt (d39566f71 fix) ---- */
ZTEST(cipher, sm4_gcm_inplace)
{
	mbedtls_sm4_gcm_context gcm;
	unsigned char key[16], iv[12], aad[20], pt[64], exp[64], exp_tag[16];
	unsigned char buf[64], tag[16];
	int ok_enc, ok_dec;
	int ret;

	zassert_equal(mt_unhexify(key, MT_SM4GCM_RFC_KEY), 16, "gcm key hex invalid");
	zassert_equal(mt_unhexify(iv, MT_SM4GCM_RFC_IV), 12, "gcm iv hex invalid");
	zassert_equal(mt_unhexify(aad, MT_SM4GCM_RFC_AAD), 20, "gcm aad hex invalid");
	zassert_equal(mt_unhexify(pt, MT_SM4GCM_RFC_PT), 64, "gcm pt hex invalid");
	zassert_equal(mt_unhexify(exp, MT_SM4GCM_RFC_CT), 64, "gcm ct hex invalid");
	zassert_equal(mt_unhexify(exp_tag, MT_SM4GCM_RFC_TAG), 16,
		      "gcm tag hex invalid");

	mbedtls_sm4_gcm_init(&gcm);
	zassert_equal(mbedtls_sm4_gcm_setkey(&gcm, key), 0, "gcm setkey failed");

	/* Encrypt with input == output. */
	memcpy(buf, pt, sizeof(buf));
	memset(tag, 0, sizeof(tag));
	ret = mbedtls_sm4_gcm_crypt_and_tag(&gcm, MBEDTLS_SM4_GCM_ENCRYPT,
					    sizeof(buf), iv, sizeof(iv),
					    aad, sizeof(aad), buf, buf,
					    sizeof(tag), tag);
	ok_enc = (ret == 0) && (memcmp(buf, exp, sizeof(buf)) == 0) &&
		 (memcmp(tag, exp_tag, sizeof(tag)) == 0);

	/* Decrypt the ciphertext in place; buf currently holds CT. */
	ret = mbedtls_sm4_gcm_auth_decrypt(&gcm, sizeof(buf), iv, sizeof(iv),
					   aad, sizeof(aad), exp_tag, sizeof(tag),
					   buf, buf);
	ok_dec = (ret == 0) && (memcmp(buf, pt, sizeof(buf)) == 0);

	mbedtls_sm4_gcm_free(&gcm);

	ZT_INFO("sm4_gcm_inplace", "enc=%d,dec=%d", ok_enc, ok_dec);
	zassert_true(ok_enc, "SM4-GCM in-place encrypt failed");
	zassert_true(ok_dec, "SM4-GCM in-place decrypt failed");
}

/* ---- GCM parameter contract ---- */
ZTEST(cipher, sm4_gcm_contract)
{
	mbedtls_sm4_gcm_context gcm;
	unsigned char key[16], iv[12], iv16[16], aad[16], pt[16], out[16], tag[16];
	int null_ctx, null_key, bad_iv, short_tag, long_tag, bad_aad;
	int null_in, null_out, empty_ok, valid_ok;

	memset(key, 0x11, sizeof(key));
	memset(iv, 0x22, sizeof(iv));
	memset(iv16, 0x22, sizeof(iv16));
	memset(aad, 0x33, sizeof(aad));
	memset(pt, 0x44, sizeof(pt));

	mbedtls_sm4_gcm_init(&gcm);
	null_ctx = mbedtls_sm4_gcm_setkey(NULL, key) != 0;
	null_key = mbedtls_sm4_gcm_setkey(&gcm, NULL) != 0;
	zassert_equal(mbedtls_sm4_gcm_setkey(&gcm, key), 0, "gcm setkey failed");

	bad_iv = mbedtls_sm4_gcm_crypt_and_tag(&gcm, MBEDTLS_SM4_GCM_ENCRYPT,
					       sizeof(pt), iv16, sizeof(iv16),
					       NULL, 0, pt, out, 16, tag) != 0;
	short_tag = mbedtls_sm4_gcm_crypt_and_tag(&gcm, MBEDTLS_SM4_GCM_ENCRYPT,
						  sizeof(pt), iv, sizeof(iv),
						  NULL, 0, pt, out, 3, tag) != 0;
	long_tag = mbedtls_sm4_gcm_crypt_and_tag(&gcm, MBEDTLS_SM4_GCM_ENCRYPT,
						 sizeof(pt), iv, sizeof(iv),
						 NULL, 0, pt, out, 17, tag) != 0;
	bad_aad = mbedtls_sm4_gcm_crypt_and_tag(&gcm, MBEDTLS_SM4_GCM_ENCRYPT,
						sizeof(pt), iv, sizeof(iv),
						NULL, sizeof(aad), pt, out,
						16, tag) != 0;
	null_in = mbedtls_sm4_gcm_crypt_and_tag(&gcm, MBEDTLS_SM4_GCM_ENCRYPT,
						sizeof(pt), iv, sizeof(iv),
						NULL, 0, NULL, out, 16, tag) != 0;
	null_out = mbedtls_sm4_gcm_crypt_and_tag(&gcm, MBEDTLS_SM4_GCM_ENCRYPT,
						 sizeof(pt), iv, sizeof(iv),
						 NULL, 0, pt, NULL, 16, tag) != 0;

	/* length 0 with NULL input/output is allowed; the tag still computes. */
	empty_ok = mbedtls_sm4_gcm_crypt_and_tag(&gcm, MBEDTLS_SM4_GCM_ENCRYPT,
						 0, iv, sizeof(iv), NULL, 0,
						 NULL, NULL, 16, tag) == 0;
	valid_ok = mbedtls_sm4_gcm_crypt_and_tag(&gcm, MBEDTLS_SM4_GCM_ENCRYPT,
						 sizeof(pt), iv, sizeof(iv),
						 aad, sizeof(aad), pt, out,
						 16, tag) == 0;

	mbedtls_sm4_gcm_free(&gcm);

	ZT_INFO("sm4_gcm_contract",
		"null_ctx=%d,null_key=%d,bad_iv=%d,short_tag=%d,long_tag=%d,"
		"bad_aad=%d,null_in=%d,null_out=%d,empty=%d,valid=%d",
		null_ctx, null_key, bad_iv, short_tag, long_tag, bad_aad,
		null_in, null_out, empty_ok, valid_ok);

	zassert_true(null_ctx && null_key, "gcm setkey NULL not rejected");
	zassert_true(bad_iv, "gcm non-12-byte IV accepted");
	zassert_true(short_tag && long_tag, "gcm tag_len outside 4..16 accepted");
	zassert_true(bad_aad, "gcm add=NULL with add_len>0 accepted");
	zassert_true(null_in && null_out, "gcm NULL buffer with length>0 accepted");
	zassert_true(empty_ok, "gcm length=0 with NULL buffers rejected");
	zassert_true(valid_ok, "gcm valid call failed");
}
#endif /* CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT */

/* ---- AES-128-CTR：NIST SP800-38A F.5.1（4 块，加密向量 + 解密回环） ---- */
ZTEST(cipher, aes128_ctr)
{
	mbedtls_aes_context aes;
	unsigned char key[16], iv0[16], iv[16], pt[64], ct[64], dec[64];
	unsigned char stream_block[16];
	size_t iv_off = 0;
	uint32_t t0, us;
	int ret;

	ret = mt_unhexify(key, MT_AES128CTR_KEY);
	if (ret == 16) {
		ret = mt_unhexify(iv0, MT_AES128CTR_IV);
	}
	if (ret == 16) {
		ret = mt_unhexify(pt, MT_AES128CTR_PT);
	}
	zassert_equal(ret, 64, "aes ctr vector unhexify ret=%d", ret);
	memcpy(iv, iv0, sizeof(iv));

	t0 = k_cycle_get_32();

	mbedtls_aes_init(&aes);
	ret = mbedtls_aes_setkey_enc(&aes, key, 128);
	if (ret == 0) {
		iv_off = 0;
		memset(stream_block, 0, sizeof(stream_block));
		ret = mbedtls_aes_crypt_ctr(&aes, sizeof(pt), &iv_off,
					    iv, stream_block, pt, ct);
	}
	if (ret == 0) {
		uint8_t exp_ct[64];

		zassert_equal(mt_unhexify(exp_ct, MT_AES128CTR_CT), 64,
			      "aes ctr ct hex invalid");
		mt_assert_mem_eq(ct, exp_ct, sizeof(pt), "aes128-ctr enc");
	}

	if (ret == 0) {
		memcpy(iv, iv0, sizeof(iv));
		ret = mbedtls_aes_setkey_enc(&aes, key, 128);
		if (ret == 0) {
			iv_off = 0;
			memset(stream_block, 0, sizeof(stream_block));
			ret = mbedtls_aes_crypt_ctr(&aes, sizeof(ct), &iv_off,
						    iv, stream_block, ct, dec);
		}
		if (ret == 0) {
			mt_assert_mem_eq(dec, pt, sizeof(pt), "aes128-ctr dec");
		}
	}
	mbedtls_aes_free(&aes);

	us = (uint32_t)k_cyc_to_us_floor64(k_cycle_get_32() - t0);
	ZT_INFO("aes128_ctr", "algo=aes-128-ctr,bytes=%u,us=%u",
		(unsigned int)sizeof(pt), us);
	zassert_equal(ret, 0, "aes128_ctr ret=%d", ret);
}

/* ---- AES-128-GCM：NIST GCMVS-like，2 块 + AAD，tag 验证 ---- */
ZTEST(cipher, aes128_gcm)
{
	mbedtls_gcm_context gcm;
	unsigned char key[16], iv[16], pt[32], aad[16], ct[32], tag[16], dec[32];
	uint32_t t0, us;
	int ret;

	ret = mt_unhexify(key, MT_AES128GCM_KEY);
	if (ret == 16) {
		ret = mt_unhexify(iv, MT_AES128GCM_IV);
	}
	if (ret == 16) {
		ret = mt_unhexify(pt, MT_AES128GCM_PT);
	}
	if (ret == 32) {
		ret = mt_unhexify(aad, MT_AES128GCM_AAD);
	}
	zassert_equal(ret, 16, "aes gcm vector unhexify ret=%d", ret);

	t0 = k_cycle_get_32();

	mbedtls_gcm_init(&gcm);
	ret = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 128);
	if (ret == 0) {
		ret = mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT,
						sizeof(pt), iv, sizeof(iv),
						aad, sizeof(aad), pt, ct,
						sizeof(tag), tag);
	}
	if (ret == 0) {
		uint8_t exp_ct[32], exp_tag[16];

		zassert_equal(mt_unhexify(exp_ct, MT_AES128GCM_CT), 32,
			      "aes gcm ct hex invalid");
		zassert_equal(mt_unhexify(exp_tag, MT_AES128GCM_TAG), 16,
			      "aes gcm tag hex invalid");
		mt_assert_mem_eq(ct, exp_ct, sizeof(pt), "aes128-gcm enc");
		mt_assert_mem_eq(tag, exp_tag, sizeof(tag), "aes128-gcm tag");
	}
	if (ret == 0) {
		ret = mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_DECRYPT,
						sizeof(ct), iv, sizeof(iv),
						aad, sizeof(aad), ct, dec,
						sizeof(tag), tag);
		if (ret == 0) {
			mt_assert_mem_eq(dec, pt, sizeof(pt), "aes128-gcm dec");
		}
	}
	mbedtls_gcm_free(&gcm);

	us = (uint32_t)k_cyc_to_us_floor64(k_cycle_get_32() - t0);
	ZT_INFO("aes128_gcm", "algo=aes-128-gcm,bytes=%u,us=%u",
		(unsigned int)sizeof(pt), us);
	zassert_equal(ret, 0, "aes128_gcm ret=%d", ret);
}

/* ================== AES-CTR ALT 契约用例（2026-09-29 新增） ==================
 *
 * 背景：客户反馈 CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI=y 下
 * modules/crypto/mbedtls/library/aes_alt.c:358 的 mbedtls_aes_crypt_ctr()
 * 未实现 mbedtls 要求的 CTR 调用状态管理（nc_off / stream_block /
 * nonce_counter 三个状态参数一个都没用），且循环体假定长度是 16 的整数倍、
 * 输入输出满足 32 位对齐 —— 非整块输入会越界读写。
 *
 * 既有 aes128_ctr 只覆盖「单次调用 + 4 个整块 + iv_off=0」这一条恰好可能
 * 正确的路径，且只断言密文，故对本缺陷零覆盖。下列各项按 mbedtls 官方
 * 契约补齐。期望值全部取自 NIST SP800-38A F.5.1 公开向量（见
 * expected/cipher_vectors_extra.h，由生成器自校验），不取自被测实现。
 *
 * 写法约定：每个测试项**先算标志、先打 INFO、后断言** —— zassert 会中止
 * 整个测试函数，若把断言放前面，后面的诊断信息就进不了报告。
 */

/* 16 字节 buffer → 小写 hex 字符串（供 INFO 诊断用） */
static void mt_hex(char *dst, size_t dstsz, const unsigned char *buf, size_t len)
{
	size_t i;

	for (i = 0; i < len && (2 * i + 3) <= dstsz; i++) {
		snprintf(dst + 2 * i, 3, "%02x", buf[i]);
	}
	dst[2 * i] = '\0';
}

/* ---- 判定 ALT 的 ECB 数据字节序契约（FIPS-197 附录 C.1） ----
 *
 * aes_alt.c 三条路径对同一组 DATA/RES 寄存器用了互相矛盾的字节序约定：
 *   ECB (:149-159) 不做转换、且是唯一传 CRYPT_TYPE=0x2 的；
 *   CBC (:200-211) 与 CTR (:383-393) 做 __builtin_bswap32、传 CRYPT_TYPE=0x0。
 * 同一硬件不可能两种约定都对。
 *
 * 判别不变量（与硬件字节序无关）：单块 CBC(IV=0) 的密文、以及单块
 * CTR(counter=明文块, 明文=0) 的输出，都必须等于 AES-ECB(同一块)。
 * 三者但凡有一个偏离 FIPS-197 C.1，就说明该路径的字节序契约错。
 * 注意 mbedtls 3.6.2 的 GCM 经 block_cipher.c:189 落到 mbedtls_aes_crypt_ecb，
 * 故 ECB 的判定同时决定 GCM/CFB/OFB/XTS 是否正确。
 */
ZTEST(cipher, aes_ecb_order)
{
	mbedtls_aes_context aes;
	unsigned char key[16], pt[16], nist[16];
	unsigned char by_ecb[16], by_cbc[16], by_ctr[16];
	unsigned char iv[16], counter[16], zeros[16], sb[16];
	char h_ecb[40], h_cbc[40], h_ctr[40], h_nist[40];
	int eq_ecb, eq_cbc, eq_ctr;
	size_t off;
	int ret;

	zassert_equal(mt_unhexify(key, MT_AES128ECB_KEY), 16, "ecb key hex invalid");
	zassert_equal(mt_unhexify(pt, MT_AES128ECB_PT), 16, "ecb pt hex invalid");
	zassert_equal(mt_unhexify(nist, MT_AES128ECB_CT), 16, "ecb ct hex invalid");

	mbedtls_aes_init(&aes);
	zassert_equal(mbedtls_aes_setkey_enc(&aes, key, 128), 0, "ecb setkey failed");

	ret = mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, pt, by_ecb);
	zassert_equal(ret, 0, "ecb ret=%d", ret);

	/* CBC 单块、IV=0 → 等于 AES-ECB(pt) */
	memset(iv, 0, sizeof(iv));
	ret = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT, 16, iv, pt, by_cbc);
	zassert_equal(ret, 0, "cbc(1blk) ret=%d", ret);

	/* CTR 单块、counter=pt、明文全 0 → 输出即 keystream = AES-ECB(pt) */
	memcpy(counter, pt, sizeof(counter));
	memset(zeros, 0, sizeof(zeros));
	memset(sb, 0, sizeof(sb));
	off = 0;
	ret = mbedtls_aes_crypt_ctr(&aes, 16, &off, counter, sb, zeros, by_ctr);
	zassert_equal(ret, 0, "ctr(1blk) ret=%d", ret);

	mbedtls_aes_free(&aes);

	eq_ecb = (memcmp(by_ecb, nist, 16) == 0);
	eq_cbc = (memcmp(by_cbc, nist, 16) == 0);
	eq_ctr = (memcmp(by_ctr, nist, 16) == 0);

	mt_hex(h_ecb, sizeof(h_ecb), by_ecb, 16);
	mt_hex(h_cbc, sizeof(h_cbc), by_cbc, 16);
	mt_hex(h_ctr, sizeof(h_ctr), by_ctr, 16);
	mt_hex(h_nist, sizeof(h_nist), nist, 16);

	ZT_INFO("aes_ecb_order",
		"ecb_eq_nist=%d,cbc_eq_nist=%d,ctr_eq_nist=%d,ecb=%s,cbc=%s,ctr=%s,nist=%s",
		eq_ecb, eq_cbc, eq_ctr, h_ecb, h_cbc, h_ctr, h_nist);

	zassert_true(eq_ecb, "AES-ECB deviates from FIPS-197 C.1: got %s / expect %s",
		     h_ecb, h_nist);
	zassert_true(eq_cbc, "AES-CBC(1blk,IV=0) deviates from FIPS-197 C.1: got %s / expect %s",
		     h_cbc, h_nist);
	zassert_true(eq_ctr, "AES-CTR(1blk,counter=pt) deviates from FIPS-197 C.1: got %s / expect %s",
		     h_ctr, h_nist);
}

/* ---- CTR 分段等价 + 调用状态（mbedtls 契约核心） ----
 *
 * 同一 key/counter/context 下，7+16+41 三次调用的结果必须与一次加密 64 字节
 * 逐字节相同；且每次调用后 nc_off / nonce_counter / stream_block 必须与
 * mbedtls 软件基线（aes.c:1437-1475）一致。
 * 期望状态由 NIST counter 序列直接推出：生成第 1 个 block 后 counter
 * 由 ...FEFF 递增为 ...FF00，生成第 2 个后为 ...FF01；stream_block 即
 * 对应的 keystream 块。
 */
ZTEST(cipher, aes128_ctr_seg)
{
	mbedtls_aes_context aes;
	unsigned char key[16], iv0[16], pt[64], ct[64], exp_ct[64];
	unsigned char ks[64], cnt1[16], cnt2[16];
	unsigned char counter[16], sb[16];
	size_t off1, off2, off3;
	int st1, st2;
	int ret;

	zassert_equal(mt_unhexify(key, MT_AES128CTR_KEY), 16, "ctr key hex invalid");
	zassert_equal(mt_unhexify(iv0, MT_AES128CTR_IV), 16, "ctr iv hex invalid");
	zassert_equal(mt_unhexify(pt, MT_AES128CTR_PT), 64, "ctr pt hex invalid");
	zassert_equal(mt_unhexify(exp_ct, MT_AES128CTR_CT), 64, "ctr ct hex invalid");
	zassert_equal(mt_unhexify(ks, MT_AES128CTR_KS), 64, "ctr ks hex invalid");
	zassert_equal(mt_unhexify(cnt1, MT_AES128CTR_CNT1), 16, "ctr cnt1 hex invalid");
	zassert_equal(mt_unhexify(cnt2, MT_AES128CTR_CNT2), 16, "ctr cnt2 hex invalid");

	mbedtls_aes_init(&aes);
	zassert_equal(mbedtls_aes_setkey_enc(&aes, key, 128), 0, "ctr setkey failed");

	memcpy(counter, iv0, sizeof(counter));
	memset(sb, 0, sizeof(sb));
	off1 = 0;

	ret = mbedtls_aes_crypt_ctr(&aes, 7, &off1, counter, sb, pt, ct);
	zassert_equal(ret, 0, "seg1(7B) ret=%d", ret);

	/* 生成 1 个 block：nc_off=7，counter=CNT1，stream_block=ks[0..15] */
	st1 = (off1 == 7) && (memcmp(counter, cnt1, 16) == 0) &&
	      (memcmp(sb, ks, 16) == 0);

	off2 = off1;
	ret = mbedtls_aes_crypt_ctr(&aes, 16, &off2, counter, sb, pt + 7, ct + 7);
	zassert_equal(ret, 0, "seg2(16B) ret=%d", ret);

	/* 消耗余下 9 字节 + 新生成 1 个 block：nc_off=7，counter=CNT2，sb=ks[16..31] */
	st2 = (off2 == 7) && (memcmp(counter, cnt2, 16) == 0) &&
	      (memcmp(sb, ks + 16, 16) == 0);

	off3 = off2;
	ret = mbedtls_aes_crypt_ctr(&aes, 41, &off3, counter, sb, pt + 23, ct + 23);
	zassert_equal(ret, 0, "seg3(41B) ret=%d", ret);

	mbedtls_aes_free(&aes);

	ZT_INFO("aes128_ctr_seg",
		"algo=aes-128-ctr,seg=7+16+41,bytes=64,seg_eq_nist=%d,state_after7=%d,state_after23=%d,nc_off_final=%u",
		(memcmp(ct, exp_ct, 64) == 0), st1, st2, (unsigned int)off3);

	mt_assert_mem_eq(ct, exp_ct, 64, "aes128-ctr segmented 7+16+41 vs NIST F.5.1");

	zassert_true(st1, "state after 7B call wrong: nc_off=%u (expect 7)",
		     (unsigned int)off1);
	zassert_true(st2, "state after 23B cumulative wrong: nc_off=%u (expect 7)",
		     (unsigned int)off2);
	zassert_equal(off3, 0, "nc_off after 64B cumulative =%u (expect 0)", (unsigned int)off3);
}

/* ---- CTR 非整块长度 + 越界哨兵 ----
 *
 * 契约：任意长度都必须只访问 [0,len) —— 既有实现按 16 字节整块无条件读写，
 * 1/15/17/31 字节都会越界。哨兵字节被改写即判失败。
 */
ZTEST(cipher, aes128_ctr_len)
{
	static const size_t lens[] = { 1, 15, 17, 31 };
	mbedtls_aes_context aes;
	unsigned char key[16], iv0[16], pt[64], exp_ct[64];
	unsigned char counter[16], sb[16];
	unsigned char g[64 + 2];
	int ok_len[4], ok_guard[4];
	size_t off;
	uint32_t t0, us;
	int i, ret;

	zassert_equal(mt_unhexify(key, MT_AES128CTR_KEY), 16, "ctr key hex invalid");
	zassert_equal(mt_unhexify(iv0, MT_AES128CTR_IV), 16, "ctr iv hex invalid");
	zassert_equal(mt_unhexify(pt, MT_AES128CTR_PT), 64, "ctr pt hex invalid");
	zassert_equal(mt_unhexify(exp_ct, MT_AES128CTR_CT), 64, "ctr ct hex invalid");

	mbedtls_aes_init(&aes);
	zassert_equal(mbedtls_aes_setkey_enc(&aes, key, 128), 0, "ctr setkey failed");

	t0 = k_cycle_get_32();

	for (i = 0; i < 4; i++) {
		size_t len = lens[i];

		memset(g, 0xA5, sizeof(g));
		memcpy(counter, iv0, sizeof(counter));
		memset(sb, 0, sizeof(sb));
		off = 0;

		ret = mbedtls_aes_crypt_ctr(&aes, len, &off, counter, sb, pt, g + 1);
		if (ret != 0) {
			zassert_equal(ret, 0, "len=%u ret=%d", (unsigned int)len, ret);
		}

		ok_len[i] = (memcmp(g + 1, exp_ct, len) == 0);
		ok_guard[i] = (g[0] == 0xA5) && (g[len + 1] == 0xA5);
	}

	mbedtls_aes_free(&aes);

	us = (uint32_t)k_cyc_to_us_floor64(k_cycle_get_32() - t0);

	ZT_INFO("aes128_ctr_len",
		"algo=aes-128-ctr,lens=1_15_17_31,len1=%d,len15=%d,len17=%d,len31=%d,guard_ok=%d,us=%u",
		ok_len[0], ok_len[1], ok_len[2], ok_len[3],
		(ok_guard[0] && ok_guard[1] && ok_guard[2] && ok_guard[3]), us);

	zassert_true(ok_len[0], "CTR len=1 ciphertext != NIST F.5.1");
	zassert_true(ok_len[1], "CTR len=15 ciphertext != NIST F.5.1");
	zassert_true(ok_len[2], "CTR len=17 ciphertext != NIST F.5.1");
	zassert_true(ok_len[3], "CTR len=31 ciphertext != NIST F.5.1");
	zassert_true(ok_guard[0] && ok_guard[1] && ok_guard[2] && ok_guard[3],
		     "CTR out-of-bounds on non-block length (buffer guard bytes overwritten)");
}

/* ---- CTR 原地（input == output） ---- */
ZTEST(cipher, aes128_ctr_inplace)
{
	mbedtls_aes_context aes;
	unsigned char key[16], iv0[16], pt[64], exp_ct[64];
	unsigned char counter[16], sb[16];
	unsigned char buf[64];
	int eq;
	size_t off;
	int ret;

	zassert_equal(mt_unhexify(key, MT_AES128CTR_KEY), 16, "ctr key hex invalid");
	zassert_equal(mt_unhexify(iv0, MT_AES128CTR_IV), 16, "ctr iv hex invalid");
	zassert_equal(mt_unhexify(pt, MT_AES128CTR_PT), 64, "ctr pt hex invalid");
	zassert_equal(mt_unhexify(exp_ct, MT_AES128CTR_CT), 64, "ctr ct hex invalid");

	mbedtls_aes_init(&aes);
	zassert_equal(mbedtls_aes_setkey_enc(&aes, key, 128), 0, "ctr setkey failed");

	memcpy(buf, pt, sizeof(buf));
	memcpy(counter, iv0, sizeof(counter));
	memset(sb, 0, sizeof(sb));
	off = 0;

	ret = mbedtls_aes_crypt_ctr(&aes, sizeof(buf), &off, counter, sb, buf, buf);
	zassert_equal(ret, 0, "in-place ret=%d", ret);

	mbedtls_aes_free(&aes);

	eq = (memcmp(buf, exp_ct, sizeof(buf)) == 0);

	ZT_INFO("aes128_ctr_inplace", "algo=aes-128-ctr,bytes=64,inplace_eq_nist=%d", eq);

	mt_assert_mem_eq(buf, exp_ct, sizeof(buf), "aes128-ctr in-place vs NIST F.5.1");
}

/* ---- CTR 未对齐输入/输出 ----
 *
 * mbedtls 不要求调用方缓冲区满足任何对齐；既有实现强转 (uint32_t*)，
 * 未对齐输入在 RISC-V 上可能直接触发 load/store-address-misaligned。
 * 本项放最后 —— 若真触发异常，不影响前面各项的结果上报。
 */
ZTEST(cipher, aes128_ctr_unaligned)
{
	mbedtls_aes_context aes;
	unsigned char key[16], iv0[16], pt_raw[64], exp_ct[64];
	unsigned char pt[64 + 1], out[64 + 1];
	unsigned char counter[16], sb[16];
	int eq;
	size_t off;
	int ret;

	zassert_equal(mt_unhexify(key, MT_AES128CTR_KEY), 16, "ctr key hex invalid");
	zassert_equal(mt_unhexify(iv0, MT_AES128CTR_IV), 16, "ctr iv hex invalid");
	zassert_equal(mt_unhexify(pt_raw, MT_AES128CTR_PT), 64, "ctr pt hex invalid");
	zassert_equal(mt_unhexify(exp_ct, MT_AES128CTR_CT), 64, "ctr ct hex invalid");

	/* 输入输出都偏移 1 字节 → 必然不是 4 字节对齐 */
	memcpy(pt + 1, pt_raw, 64);

	mbedtls_aes_init(&aes);
	zassert_equal(mbedtls_aes_setkey_enc(&aes, key, 128), 0, "ctr setkey failed");

	memcpy(counter, iv0, sizeof(counter));
	memset(sb, 0, sizeof(sb));
	off = 0;

	ret = mbedtls_aes_crypt_ctr(&aes, 64, &off, counter, sb, pt + 1, out + 1);
	zassert_equal(ret, 0, "unaligned ret=%d", ret);

	mbedtls_aes_free(&aes);

	eq = (memcmp(out + 1, exp_ct, 64) == 0);

	ZT_INFO("aes128_ctr_unaligned", "algo=aes-128-ctr,bytes=64,unaligned_eq_nist=%d", eq);

	mt_assert_mem_eq(out + 1, exp_ct, 64, "aes128-ctr unaligned buffer vs NIST F.5.1");
}

/* ---- AES-128-XTS：IEEE P1619/D16 向量 1-3（KAT + 解密回环 + 未整块回环） ----
 *
 * 本项是 O-42(4) 的回归门禁：驱动原先把 XTS 的 key1 存进**文件级全局量**、
 * 且只存一个指向调用者缓冲的指针 —— 多 context 并存时互相覆盖，调用者改动
 * 或释放 key 缓冲后即悬垂。官方把 key1 存进 ctx->crypt。
 *
 * 真源：mbedtls tests/suites/test_suite_aes.xts.data（IEEE P1619/D16，
 * 出处 http://grouper.ieee.org/groups/1619/email/pdf00086.pdf）。
 * 该向量已由 tests/tmp/gen_cipher_vectors.py 内**按 XTS 定义从零实现**的
 * 参考实现复现验证（见生成器 assert）。
 *
 * 消息用 ASCII：本项目串口采集环节会把测试源码里的非 ASCII 字节损坏成
 * U+FFFD 替换串（runner 2026-09-29 实测），中文标签在报告里读不出来。
 */
#if defined(MBEDTLS_CIPHER_MODE_XTS)
ZTEST(cipher, aes128_xts)
{
	static const struct {
		const char *key, *du, *pt, *ct;
	} vec[3] = {
		{ MT_AES128XTS1_KEY, MT_AES128XTS1_DU, MT_AES128XTS1_PT, MT_AES128XTS1_CT },
		{ MT_AES128XTS2_KEY, MT_AES128XTS2_DU, MT_AES128XTS2_PT, MT_AES128XTS2_CT },
		{ MT_AES128XTS3_KEY, MT_AES128XTS3_DU, MT_AES128XTS3_PT, MT_AES128XTS3_CT },
	};
	mbedtls_aes_xts_context xts;
	unsigned char key[32], du[16], pt[32], exp_ct[32];
	unsigned char ct[32], dec[32];
	unsigned char big_pt[55], big_ct[55], big_dec[55];
	int kat_ok[3], dec_ok[3], steal_ok;
	int i, r1, r2, r3, r4;

	for (i = 0; i < 3; i++) {
		kat_ok[i] = 0;
		dec_ok[i] = 0;

		zassert_equal(mt_unhexify(key, vec[i].key), 32, "xts v%d key hex", i + 1);
		zassert_equal(mt_unhexify(du, vec[i].du), 16, "xts v%d du hex", i + 1);
		zassert_equal(mt_unhexify(pt, vec[i].pt), 32, "xts v%d pt hex", i + 1);
		zassert_equal(mt_unhexify(exp_ct, vec[i].ct), 32, "xts v%d ct hex", i + 1);

		mbedtls_aes_xts_init(&xts);
		r1 = mbedtls_aes_xts_setkey_enc(&xts, key, 256);
		r2 = mbedtls_aes_crypt_xts(&xts, MBEDTLS_AES_ENCRYPT, 32, du, pt, ct);
		mbedtls_aes_xts_free(&xts);
		kat_ok[i] = (r1 == 0) && (r2 == 0) && (memcmp(ct, exp_ct, 32) == 0);

		/* 用 KAT 的密文解回明文（不是本实现自己加密的结果） */
		mbedtls_aes_xts_init(&xts);
		r3 = mbedtls_aes_xts_setkey_dec(&xts, key, 256);
		r4 = mbedtls_aes_crypt_xts(&xts, MBEDTLS_AES_DECRYPT, 32, du, exp_ct, dec);
		mbedtls_aes_xts_free(&xts);
		dec_ok[i] = (r3 == 0) && (r4 == 0) && (memcmp(dec, pt, 32) == 0);
	}

	/* 未整块长度 55B -> 走 ciphertext stealing 分支，加解密须回环一致 */
	for (i = 0; i < 55; i++) {
		big_pt[i] = (unsigned char)(i * 7 + 3);
	}
	zassert_equal(mt_unhexify(key, MT_AES128XTS2_KEY), 32, "xts key hex");
	zassert_equal(mt_unhexify(du, MT_AES128XTS2_DU), 16, "xts du hex");

	mbedtls_aes_xts_init(&xts);
	r1 = mbedtls_aes_xts_setkey_enc(&xts, key, 256);
	r2 = mbedtls_aes_crypt_xts(&xts, MBEDTLS_AES_ENCRYPT, 55, du, big_pt, big_ct);
	mbedtls_aes_xts_free(&xts);
	mbedtls_aes_xts_init(&xts);
	r3 = mbedtls_aes_xts_setkey_dec(&xts, key, 256);
	r4 = mbedtls_aes_crypt_xts(&xts, MBEDTLS_AES_DECRYPT, 55, du, big_ct, big_dec);
	mbedtls_aes_xts_free(&xts);

	/* 密文不得等于明文（防"加密是恒等"的退化通过） */
	steal_ok = (r1 == 0) && (r2 == 0) && (r3 == 0) && (r4 == 0) &&
		   (memcmp(big_dec, big_pt, 55) == 0) &&
		   (memcmp(big_ct, big_pt, 55) != 0);

	ZT_INFO("aes128_xts",
		"algo=aes-128-xts,kat1=%d,kat2=%d,kat3=%d,dec1=%d,dec2=%d,dec3=%d,steal55=%d",
		kat_ok[0], kat_ok[1], kat_ok[2], dec_ok[0], dec_ok[1], dec_ok[2], steal_ok);

	zassert_true(kat_ok[0], "xts IEEE1619 v1 KAT mismatch");
	zassert_true(kat_ok[1], "xts IEEE1619 v2 KAT mismatch");
	zassert_true(kat_ok[2], "xts IEEE1619 v3 KAT mismatch");
	zassert_true(dec_ok[0], "xts IEEE1619 v1 decrypt mismatch");
	zassert_true(dec_ok[1], "xts IEEE1619 v2 decrypt mismatch");
	zassert_true(dec_ok[2], "xts IEEE1619 v3 decrypt mismatch");
	zassert_true(steal_ok, "xts 55B ciphertext-stealing round trip failed");
}

/* ---- AES-128-XTS 双 context 交错 ----
 *
 * O-42(4) 的直接门禁：两个 XTS context 绑定不同密钥后**交错使用**，各自仍须
 * 产出自己的 KAT。旧实现把 key1 存在文件级全局量里，后 setkey 的会覆盖前一个，
 * 于是第一个 context 会用第二个的密钥算出错误密文。
 */
ZTEST(cipher, aes128_xts_multi_ctx)
{
	mbedtls_aes_xts_context a, b;
	unsigned char ka[32], kb[32], dua[16], dub[16];
	unsigned char pa[32], pb[32], ea[32], eb[32];
	unsigned char oa[32], ob[32];
	int ka_ok, kb_ok, r;

	zassert_equal(mt_unhexify(ka, MT_AES128XTS2_KEY), 32, "xts a key hex");
	zassert_equal(mt_unhexify(dua, MT_AES128XTS2_DU), 16, "xts a du hex");
	zassert_equal(mt_unhexify(pa, MT_AES128XTS2_PT), 32, "xts a pt hex");
	zassert_equal(mt_unhexify(ea, MT_AES128XTS2_CT), 32, "xts a ct hex");
	zassert_equal(mt_unhexify(kb, MT_AES128XTS3_KEY), 32, "xts b key hex");
	zassert_equal(mt_unhexify(dub, MT_AES128XTS3_DU), 16, "xts b du hex");
	zassert_equal(mt_unhexify(pb, MT_AES128XTS3_PT), 32, "xts b pt hex");
	zassert_equal(mt_unhexify(eb, MT_AES128XTS3_CT), 32, "xts b ct hex");

	/* 两个 context 先后 setkey —— 旧实现此步即已互相覆盖 */
	mbedtls_aes_xts_init(&a);
	mbedtls_aes_xts_init(&b);
	zassert_equal(mbedtls_aes_xts_setkey_enc(&a, ka, 256), 0, "xts a setkey");
	zassert_equal(mbedtls_aes_xts_setkey_enc(&b, kb, 256), 0, "xts b setkey");

	/* 交错：b -> a -> b -> a */
	r = mbedtls_aes_crypt_xts(&b, MBEDTLS_AES_ENCRYPT, 32, dub, pb, ob);
	kb_ok = (r == 0) && (memcmp(ob, eb, 32) == 0);
	r = mbedtls_aes_crypt_xts(&a, MBEDTLS_AES_ENCRYPT, 32, dua, pa, oa);
	ka_ok = (r == 0) && (memcmp(oa, ea, 32) == 0);
	memset(ob, 0, sizeof(ob));
	r = mbedtls_aes_crypt_xts(&b, MBEDTLS_AES_ENCRYPT, 32, dub, pb, ob);
	kb_ok = kb_ok && (r == 0) && (memcmp(ob, eb, 32) == 0);

	mbedtls_aes_xts_free(&a);
	mbedtls_aes_xts_free(&b);

	ZT_INFO("aes128_xts_multi_ctx",
		"algo=aes-128-xts,ctx_a_eq_kat=%d,ctx_b_eq_kat=%d", ka_ok, kb_ok);

	zassert_true(ka_ok, "xts ctx a output != its own KAT after interleaving with ctx b");
	zassert_true(kb_ok, "xts ctx b output != its own KAT after interleaving with ctx a");
}
#endif /* MBEDTLS_CIPHER_MODE_XTS */

/* ---- ALT NULL 入参加固（只在 LINKEDSEMI 硬件 AES 下编入） ----
 *
 * 这是**超出 mbedtls 契约**的加固承诺：上游 mbedtls_aes_setkey_enc() 对 ctx/key
 * 不做 NULL 检查（library/aes.c 直接解引用 ctx->buf 与 key），软件实现会 fault
 * 而不是返回错误码。因此"NULL 入参返回错误码"只由 LINKEDSEMI 的 ALT 提供，
 * 跑在纯软件 case 上无意义 —— 故用 CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI 门控。
 *
 * 这条覆盖原先混在 robustness_test.c 的 `aes_bad_params` 里，导致纯软件
 * case 因一条它永远无法满足的断言而失败；现拆到此处（见该文件的说明注释）。
 *
 * 判据：每一项都必须**返回非 0**，而不是把测试线程打死。若驱动解引用 NULL，
 * 线程被内核杀掉、ztest 结果停在初值，此时由判定链 R9（执行窗口内出现
 * ZEPHYR FATAL ERROR 判 FAIL）兜住，不会假通过。
 */
#if defined(CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI)
ZTEST(cipher, aes_alt_null_params)
{
	mbedtls_aes_context ctx;
	unsigned char key[16], iv[16], in[16], out[16];
	unsigned char nc[16], sb[16];
	size_t off = 0;
	int r;

	memset(key, 0xab, sizeof(key));
	memset(iv, 0, sizeof(iv));
	memset(in, 0, sizeof(in));
	memset(nc, 0, sizeof(nc));
	memset(sb, 0, sizeof(sb));

	mbedtls_aes_init(&ctx);
	zassert_equal(mbedtls_aes_setkey_enc(&ctx, key, 128), 0,
		      "baseline setkey failed");

	/* 每次调用后**立即**打一行 INFO。
	 * 理由：这些调用一旦有哪个漏了 NULL 守卫，测试线程会被内核异常直接打死，
	 * 其后所有代码（包括末尾的汇总 INFO）都不会执行 —— 那样报告里只剩一个
	 * "FAIL 无 reason"，看不出是哪个入参漏了。逐条即时打印后，**故障前的
	 * 结果全部留在报告里**，直接指认漏守卫的那一个。 */
	r = mbedtls_aes_setkey_enc(NULL, key, 128);
	ZT_INFO("aes_alt_null_params", "setkey_null_ctx=%d", r);
	zassert_not_equal(r, 0, "setkey(NULL ctx) must return an error, not fault");

	r = mbedtls_aes_setkey_enc(&ctx, NULL, 128);
	ZT_INFO("aes_alt_null_params", "setkey_null_key=%d", r);
	zassert_not_equal(r, 0, "setkey(NULL key) must return an error, not fault");

	r = mbedtls_aes_crypt_ecb(NULL, MBEDTLS_AES_ENCRYPT, in, out);
	ZT_INFO("aes_alt_null_params", "ecb_null_ctx=%d", r);
	zassert_not_equal(r, 0, "crypt_ecb(NULL ctx) must return an error, not fault");

	r = mbedtls_aes_crypt_ecb(&ctx, MBEDTLS_AES_ENCRYPT, NULL, out);
	ZT_INFO("aes_alt_null_params", "ecb_null_in=%d", r);
	zassert_not_equal(r, 0, "crypt_ecb(NULL input) must return an error, not fault");

	r = mbedtls_aes_crypt_ecb(&ctx, MBEDTLS_AES_ENCRYPT, in, NULL);
	ZT_INFO("aes_alt_null_params", "ecb_null_out=%d", r);
	zassert_not_equal(r, 0, "crypt_ecb(NULL output) must return an error, not fault");

	r = mbedtls_aes_crypt_cbc(NULL, MBEDTLS_AES_ENCRYPT, 16, iv, in, out);
	ZT_INFO("aes_alt_null_params", "cbc_null_ctx=%d", r);
	zassert_not_equal(r, 0, "crypt_cbc(NULL ctx) must return an error, not fault");

	r = mbedtls_aes_crypt_cbc(&ctx, MBEDTLS_AES_ENCRYPT, 16, NULL, in, out);
	ZT_INFO("aes_alt_null_params", "cbc_null_iv=%d", r);
	zassert_not_equal(r, 0, "crypt_cbc(NULL iv) must return an error, not fault");

	r = mbedtls_aes_crypt_cbc(&ctx, MBEDTLS_AES_ENCRYPT, 16, iv, NULL, out);
	ZT_INFO("aes_alt_null_params", "cbc_null_in=%d", r);
	zassert_not_equal(r, 0, "crypt_cbc(NULL input) must return an error, not fault");

	r = mbedtls_aes_crypt_cbc(&ctx, MBEDTLS_AES_ENCRYPT, 16, iv, in, NULL);
	ZT_INFO("aes_alt_null_params", "cbc_null_out=%d", r);
	zassert_not_equal(r, 0, "crypt_cbc(NULL output) must return an error, not fault");

	r = mbedtls_aes_crypt_ctr(&ctx, 16, NULL, nc, sb, in, out);
	ZT_INFO("aes_alt_null_params", "ctr_null_ncoff=%d", r);
	zassert_not_equal(r, 0, "crypt_ctr(NULL nc_off) must return an error, not fault");

	r = mbedtls_aes_crypt_ctr(NULL, 16, &off, nc, sb, in, out);
	ZT_INFO("aes_alt_null_params", "ctr_null_ctx=%d", r);
	zassert_not_equal(r, 0, "crypt_ctr(NULL ctx) must return an error, not fault");

	mbedtls_aes_free(&ctx);
}
#endif /* CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI */

/* ---- ECB/CBC 未对齐缓冲（覆盖 aes_alt.c 的字节访问器回退分支） ----
 *
 * 驱动为对齐的调用方走字访问快路径，未对齐时回退到可移植访问器（在 RISC-V 上
 * 是逐字节读写）。这条回退分支此前只被 CTR 间接覆盖（它走 ECB 核心），
 * **CBC 的回退分支没有别处碰得到** —— 故补本项。
 */
ZTEST(cipher, aes_ecb_cbc_unaligned)
{
	mbedtls_aes_context aes;
	unsigned char key[16], iv0[16], pt_raw[64], ct_raw[64], exp[16];
	unsigned char in[64 + 1], out[64 + 1], ivbuf[16 + 1];
	int ecb_ok, cbc_ok, ret;

	/* ECB：FIPS-197 附录 C.1，输入输出各偏移 1 字节 */
	zassert_equal(mt_unhexify(key, MT_AES128ECB_KEY), 16, "ecb key hex invalid");
	zassert_equal(mt_unhexify(pt_raw, MT_AES128ECB_PT), 16, "ecb pt hex invalid");
	zassert_equal(mt_unhexify(exp, MT_AES128ECB_CT), 16, "ecb ct hex invalid");

	mbedtls_aes_init(&aes);
	zassert_equal(mbedtls_aes_setkey_enc(&aes, key, 128), 0, "ecb setkey failed");

	memcpy(in + 1, pt_raw, 16);
	ret = mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, in + 1, out + 1);
	ecb_ok = (ret == 0) && (memcmp(out + 1, exp, 16) == 0);

	/* CBC：NIST F.2.1 前 2 块；输入/输出/IV 三者全部未对齐 */
	zassert_equal(mt_unhexify(key, MT_AES128CBC_KEY), 16, "cbc key hex invalid");
	zassert_equal(mt_unhexify(iv0, MT_AES128CBC_IV), 16, "cbc iv hex invalid");
	zassert_equal(mt_unhexify(pt_raw, MT_AES128CBC_PT), 64, "cbc pt hex invalid");
	zassert_equal(mt_unhexify(ct_raw, MT_AES128CBC_CT), 64, "cbc ct hex invalid");

	memcpy(in + 1, pt_raw, 32);
	memcpy(ivbuf + 1, iv0, 16);

	zassert_equal(mbedtls_aes_setkey_enc(&aes, key, 128), 0, "cbc setkey failed");
	ret = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT, 32,
				    ivbuf + 1, in + 1, out + 1);
	cbc_ok = (ret == 0) && (memcmp(out + 1, ct_raw, 32) == 0);

	mbedtls_aes_free(&aes);

	ZT_INFO("aes_ecb_cbc_unaligned", "ecb_unaligned_ok=%d,cbc_unaligned_ok=%d",
		ecb_ok, cbc_ok);

	zassert_true(ecb_ok, "AES-ECB with unaligned buffers != FIPS-197 C.1");
	zassert_true(cbc_ok, "AES-CBC with unaligned buffers != NIST F.2.1");
}

/* ---- CTR 跨 32 位字进位（判定混合 CTR 的成立前提） ----
 *
 * 驱动目前的 CTR 是混合实现：**整块交给硬件 CTR 引擎批量算**，再由软件补做
 * 同样次数的 mbedtls_ctr_increment_counter() 去同步 nonce_counter。
 * 这要求硬件的计数器递增规则与 mbedtls 的大端 128 位整体递增**逐位一致**。
 *
 * 既有 NIST F.5.1 向量的计数器是 …FCFDFEFF，只能压到**字节**进位；
 * 本项用 00000000_00000000_FFFFFFFF —— 加 1 必须先回绕低 32 位、再向高字进位，
 * 即进位**跨 32 位字边界**。硬件若在此处规则不同，密钥流会漂。
 *
 * 单次整段 + 分段两种调用形态都查：分段那种还能捉到"软件侧补的递增次数
 * 与硬件实际推进不一致"这类漂移。
 */
ZTEST(cipher, aes128_ctr_carry)
{
	/* 四种分片形状（low = 计数器低 32 位字；until_wrap = 距回绕还差几步）：
	 *   [0] 0xFFFFFFFF / 4 块  → 批次 1+3    回绕落在第一块
	 *   [1] 0xFFFFFFFE / 5 块  → 批次 2+3    回绕落在一小批之后
	 *   [2] 0xFFFFFFFC / 6 块  → 批次 4+2    第一批发满、第二批不受限
	 *   [3] 0xFFFFFFF0 / 10 块 → 单批 10     不需要分片
	 * 只压 until_wrap==1 不够 —— 分片算术最容易写错的正是
	 * "until_wrap 既不等于 1、也不大于总块数"这种边界。 */
	static const struct {
		const char *cnt0, *pt, *ct;
		unsigned int bytes;
	} v[MT_AES128CTR_CARRY_N] = {
		{ MT_AES128CTR_CARRY0_CNT0, MT_AES128CTR_CARRY0_PT, MT_AES128CTR_CARRY0_CT, 64 },
		{ MT_AES128CTR_CARRY1_CNT0, MT_AES128CTR_CARRY1_PT, MT_AES128CTR_CARRY1_CT, 80 },
		{ MT_AES128CTR_CARRY2_CNT0, MT_AES128CTR_CARRY2_PT, MT_AES128CTR_CARRY2_CT, 96 },
		{ MT_AES128CTR_CARRY3_CNT0, MT_AES128CTR_CARRY3_PT, MT_AES128CTR_CARRY3_CT, 160 },
	};
	mbedtls_aes_context aes;
	unsigned char key[16], cnt0[16];
	unsigned char pt[160], exp_ct[160];
	unsigned char cnt[16], sb[16];
	unsigned char ct[160], seg[160], dec[160];
	int ok1[MT_AES128CTR_CARRY_N], ok2[MT_AES128CTR_CARRY_N];
	int ok3[MT_AES128CTR_CARRY_N];
	int single_ok = 1, segmented_ok = 1, roundtrip_ok = 1;
	size_t off;
	unsigned int i;
	int ret;

	zassert_equal(mt_unhexify(key, MT_AES128CTR_CARRY_KEY), 16, "carry key hex invalid");

	mbedtls_aes_init(&aes);
	zassert_equal(mbedtls_aes_setkey_enc(&aes, key, 128), 0, "carry setkey failed");

	for (i = 0; i < MT_AES128CTR_CARRY_N; i++) {
		unsigned int n = v[i].bytes;
		unsigned int half = (n / 2) & ~15u;   /* 分段点落在块边界上 */

		ok1[i] = ok2[i] = ok3[i] = 0;

		zassert_equal(mt_unhexify(cnt0, v[i].cnt0), 16, "carry%u cnt hex", i);
		zassert_equal(mt_unhexify(pt, v[i].pt), (int)n, "carry%u pt hex", i);
		zassert_equal(mt_unhexify(exp_ct, v[i].ct), (int)n, "carry%u ct hex", i);

		/* 形态 1：单次整段 —— 回绕必须发生在硬件批次内部 */
		memcpy(cnt, cnt0, sizeof(cnt));
		memset(sb, 0, sizeof(sb));
		off = 0;
		ret = mbedtls_aes_crypt_ctr(&aes, n, &off, cnt, sb, pt, ct);
		ok1[i] = (ret == 0) && (memcmp(ct, exp_ct, n) == 0);

		/* 形态 2：从中间某块边界切开 —— 每段各自重新分片 */
		memcpy(cnt, cnt0, sizeof(cnt));
		memset(sb, 0, sizeof(sb));
		off = 0;
		ret = mbedtls_aes_crypt_ctr(&aes, half, &off, cnt, sb, pt, seg);
		if (ret == 0) {
			ret = mbedtls_aes_crypt_ctr(&aes, n - half, &off, cnt, sb,
						    pt + half, seg + half);
		}
		ok2[i] = (ret == 0) && (memcmp(seg, exp_ct, n) == 0);

		/* 形态 3：把该向量的密文解回明文（同一计数器流） */
		memcpy(cnt, cnt0, sizeof(cnt));
		memset(sb, 0, sizeof(sb));
		off = 0;
		ret = mbedtls_aes_crypt_ctr(&aes, n, &off, cnt, sb, exp_ct, dec);
		ok3[i] = (ret == 0) && (memcmp(dec, pt, n) == 0);

		single_ok &= ok1[i];
		segmented_ok &= ok2[i];
		roundtrip_ok &= ok3[i];
	}

	mbedtls_aes_free(&aes);

	ZT_INFO("aes128_ctr_carry",
		"algo=aes-128-ctr,n=%d,single_ok=%d,segmented_ok=%d,roundtrip_ok=%d,"
		"single_bits=%d%d%d%d,seg_bits=%d%d%d%d",
		MT_AES128CTR_CARRY_N, single_ok, segmented_ok, roundtrip_ok,
		ok1[0], ok1[1], ok1[2], ok1[3], ok2[0], ok2[1], ok2[2], ok2[3]);

	zassert_true(single_ok,
		     "CTR single-call ciphertext wrong across a 32-bit word wrap "
		     "(until_wrap = 1 / 2 / 4 / 16)");
	zassert_true(segmented_ok,
		     "CTR segmented ciphertext wrong across a 32-bit word wrap");
	zassert_true(roundtrip_ok,
		     "CTR round trip wrong across a 32-bit word wrap");
}

/* ======================================================================
 * AES-CTR coverage for the 2026-11-19 aes_alt.c rewrite.
 *
 * The rewrite replaced "one hardware run per wrap-limited batch, software
 * increments per batch" with "at most two hardware runs, one software
 * counter add".  These tests target that new shape directly:
 *
 *   - AES-192/256 CTR KATs: the key-size branches of aes_hw_setkey() were
 *     never exercised through crypt_ctr (only 128-bit CTR was tested).
 *   - Wrap split boundaries: exact-equal boundary (no split), multi-word
 *     carry, full 128-bit wrap, low word == 0 (guard must not fire), and
 *     wrap combined with a trailing partial block and with nc_off != 0.
 *   - CTR state contract: nc_off > 15 rejected, length 0 leaves state
 *     untouched, and partial-block consumption at nc_off 1 / 15.
 *
 * Vectors come from tests/scripts/gen_ctr_wrap_vectors.py, which builds the
 * expected ciphertext from explicit counter sequences through AES-ECB.
 * ====================================================================== */

/* One NIST SP800-38A CTR KAT (F.5.1/F.5.3/F.5.5) plus the decrypt round trip. */
static int mt_ctr_kat_ok(const char *key_hex, unsigned int keybits,
			 const char *iv_hex, const char *pt_hex,
			 const char *ct_hex, size_t bytes)
{
	mbedtls_aes_context aes;
	unsigned char key[32], iv[16], pt[64], exp[64];
	unsigned char out[64], back[64], counter[16], sb[16];
	size_t off;
	int ok;

	if (mt_unhexify(key, key_hex) != (int)(keybits / 8) ||
	    mt_unhexify(iv, iv_hex) != (int)sizeof(iv) ||
	    mt_unhexify(pt, pt_hex) != (int)bytes ||
	    mt_unhexify(exp, ct_hex) != (int)bytes) {
		return 0;
	}

	mbedtls_aes_init(&aes);
	if (mbedtls_aes_setkey_enc(&aes, key, keybits) != 0) {
		mbedtls_aes_free(&aes);
		return 0;
	}

	memcpy(counter, iv, sizeof(counter));
	memset(sb, 0, sizeof(sb));
	off = 0;
	ok = (mbedtls_aes_crypt_ctr(&aes, bytes, &off, counter, sb, pt, out) == 0) &&
	     (memcmp(out, exp, bytes) == 0);

	/* CTR decryption is the same call with the original IV. */
	memcpy(counter, iv, sizeof(counter));
	memset(sb, 0, sizeof(sb));
	off = 0;
	ok = ok &&
	     (mbedtls_aes_crypt_ctr(&aes, bytes, &off, counter, sb, exp, back) == 0) &&
	     (memcmp(back, pt, bytes) == 0);

	mbedtls_aes_free(&aes);
	return ok;
}

ZTEST(cipher, aes192_ctr)
{
	int ok = mt_ctr_kat_ok(MT_AES192CTR_KEY, 192, MT_AES192CTR_IV,
			       MT_AES192CTR_PT, MT_AES192CTR_CT, 64);

	ZT_INFO("aes192_ctr", "algo=aes-192-ctr,bytes=64,kat_and_roundtrip_ok=%d", ok);
	zassert_true(ok, "AES-192-CTR NIST SP800-38A F.5.3 KAT/round trip failed");
}

ZTEST(cipher, aes256_ctr)
{
	int ok = mt_ctr_kat_ok(MT_AES256CTR_KEY, 256, MT_AES256CTR_IV,
			       MT_AES256CTR_PT, MT_AES256CTR_CT, 64);

	ZT_INFO("aes256_ctr", "algo=aes-256-ctr,bytes=64,kat_and_roundtrip_ok=%d", ok);
	zassert_true(ok, "AES-256-CTR NIST SP800-38A F.5.5 KAT/round trip failed");
}

/* Wrap-split boundaries of the rewritten mbedtls_aes_crypt_ctr().
 *
 * Each vector is run twice: one call, and (where seg != 0) a split inside
 * the first partial block so the rest resumes from stream_block with
 * nc_off != 0 while crossing the 32-bit word wrap.
 */
ZTEST(cipher, aes128_ctr_wrap_ext)
{
	static const struct {
		const char *name;
		const char *cnt0, *pt, *ct, *post;
		size_t bytes;
		size_t seg;        /* 0 = no segmented variant, else first chunk */
		size_t final_off;
	} v[] = {
		{ "W0", MT_AES128CTR_W0_CNT0, MT_AES128CTR_W0_PT, MT_AES128CTR_W0_CT,
		  MT_AES128CTR_W0_POST, 16, 0, 0 },
		{ "W1", MT_AES128CTR_W1_CNT0, MT_AES128CTR_W1_PT, MT_AES128CTR_W1_CT,
		  MT_AES128CTR_W1_POST, 64, 0, 0 },
		{ "W2", MT_AES128CTR_W2_CNT0, MT_AES128CTR_W2_PT, MT_AES128CTR_W2_CT,
		  MT_AES128CTR_W2_POST, 32, 0, 0 },
		{ "W3", MT_AES128CTR_W3_CNT0, MT_AES128CTR_W3_PT, MT_AES128CTR_W3_CT,
		  MT_AES128CTR_W3_POST, 48, 0, 0 },
		{ "W4", MT_AES128CTR_W4_CNT0, MT_AES128CTR_W4_PT, MT_AES128CTR_W4_CT,
		  MT_AES128CTR_W4_POST, 71, 7, 7 },
		{ "W5", MT_AES128CTR_W5_CNT0, MT_AES128CTR_W5_PT, MT_AES128CTR_W5_CT,
		  MT_AES128CTR_W5_POST, 73, 7, 9 },
		{ "W6", MT_AES128CTR_W6_CNT0, MT_AES128CTR_W6_PT, MT_AES128CTR_W6_CT,
		  MT_AES128CTR_W6_POST, 105, 7, 9 },
	};
	mbedtls_aes_context aes;
	unsigned char key[16], cnt0[16], pt[112], exp[112], post[16];
	unsigned char cnt[16], sb[16], ct[112], seg[112];
	unsigned int n = (unsigned int)ARRAY_SIZE(v);
	unsigned int single_mask = 0, seg_mask = 0, post_mask = 0, off_mask = 0;
	unsigned int i;
	int ret;

	zassert_equal(mt_unhexify(key, MT_AES128CTR_WRAP_KEY), 16,
		      "wrap key hex invalid");

	mbedtls_aes_init(&aes);
	zassert_equal(mbedtls_aes_setkey_enc(&aes, key, 128), 0, "wrap setkey failed");

	for (i = 0; i < n; i++) {
		size_t off;
		int ok_single, ok_seg = 1, ok_post, ok_off;

		zassert_equal(mt_unhexify(cnt0, v[i].cnt0), 16,
			      "%s cnt0 hex invalid", v[i].name);
		zassert_equal(mt_unhexify(pt, v[i].pt), (int)v[i].bytes,
			      "%s pt hex invalid", v[i].name);
		zassert_equal(mt_unhexify(exp, v[i].ct), (int)v[i].bytes,
			      "%s ct hex invalid", v[i].name);
		zassert_equal(mt_unhexify(post, v[i].post), 16,
			      "%s post hex invalid", v[i].name);

		/* Shape 1: a single call. */
		memcpy(cnt, cnt0, sizeof(cnt));
		memset(sb, 0, sizeof(sb));
		off = 0;
		ret = mbedtls_aes_crypt_ctr(&aes, v[i].bytes, &off, cnt, sb, pt, ct);
		ok_single = (ret == 0) && (memcmp(ct, exp, v[i].bytes) == 0);
		ok_post = (memcmp(cnt, post, sizeof(post)) == 0);
		ok_off = (off == v[i].final_off);

		/* Shape 2: split off stream_block, crossing the wrap. */
		if (v[i].seg != 0) {
			size_t off2 = 0;

			memcpy(cnt, cnt0, sizeof(cnt));
			memset(sb, 0, sizeof(sb));
			ret = mbedtls_aes_crypt_ctr(&aes, v[i].seg, &off2, cnt, sb,
						    pt, seg);
			if (ret == 0) {
				ret = mbedtls_aes_crypt_ctr(&aes,
							    v[i].bytes - v[i].seg,
							    &off2, cnt, sb,
							    pt + v[i].seg,
							    seg + v[i].seg);
			}
			ok_seg = (ret == 0) && (memcmp(seg, exp, v[i].bytes) == 0) &&
				 (off2 == v[i].final_off) &&
				 (memcmp(cnt, post, sizeof(post)) == 0);
		}

		single_mask |= (unsigned int)ok_single << i;
		seg_mask |= (unsigned int)ok_seg << i;
		post_mask |= (unsigned int)ok_post << i;
		off_mask |= (unsigned int)ok_off << i;
	}

	mbedtls_aes_free(&aes);

	ZT_INFO("aes128_ctr_wrap_ext",
		"algo=aes-128-ctr,n=%u,single=%X,seg=%X,post=%X,off=%X",
		n, single_mask, seg_mask, post_mask, off_mask);

	zassert_equal(single_mask, (1u << n) - 1,
		      "CTR ciphertext wrong at a wrap/split boundary (mask=%X)",
		      single_mask);
	zassert_equal(seg_mask, (1u << n) - 1,
		      "CTR segmented call across a wrap wrong (mask=%X)", seg_mask);
	zassert_equal(post_mask, (1u << n) - 1,
		      "CTR nonce_counter after wrap advance wrong (mask=%X)", post_mask);
	zassert_equal(off_mask, (1u << n) - 1,
		      "CTR nc_off after call wrong (mask=%X)", off_mask);
}

/* CTR calling-state contract: invalid nc_off, zero length, partial blocks. */
ZTEST(cipher, aes_ctr_state_contract)
{
	mbedtls_aes_context aes;
	unsigned char key[16], iv0[16], ks[64], pt[64];
	unsigned char counter[16], counter0[16], sb[16], sb0[16];
	unsigned char in[16], out[16], want[16];
	size_t off, i;
	int ret;
	int bad_off_ok, zero_ok, zero_part_ok, last_byte_ok, tail15_ok;

	zassert_equal(mt_unhexify(key, MT_AES128CTR_KEY), 16, "ctr key hex invalid");
	zassert_equal(mt_unhexify(iv0, MT_AES128CTR_IV), 16, "ctr iv hex invalid");
	zassert_equal(mt_unhexify(ks, MT_AES128CTR_KS), 64, "ctr ks hex invalid");
	zassert_equal(mt_unhexify(pt, MT_AES128CTR_PT), 64, "ctr pt hex invalid");

	mbedtls_aes_init(&aes);
	zassert_equal(mbedtls_aes_setkey_enc(&aes, key, 128), 0, "ctr setkey failed");

	/* nc_off > 15 must be rejected without touching output. */
	memcpy(counter, iv0, sizeof(counter));
	memset(sb, 0, sizeof(sb));
	memset(out, 0x5A, sizeof(out));
	off = 16;
	ret = mbedtls_aes_crypt_ctr(&aes, sizeof(out), &off, counter, sb, pt, out);
	bad_off_ok = (ret != 0) && (out[0] == 0x5A);

	/* length == 0 on a fresh state: no state change. */
	memcpy(counter, iv0, sizeof(counter));
	memcpy(counter0, iv0, sizeof(counter0));
	memset(sb, 0x5A, sizeof(sb));
	memcpy(sb0, sb, sizeof(sb0));
	off = 0;
	ret = mbedtls_aes_crypt_ctr(&aes, 0, &off, counter, sb, pt, out);
	zero_ok = (ret == 0) && (off == 0) &&
		  (memcmp(counter, counter0, sizeof(counter)) == 0) &&
		  (memcmp(sb, sb0, sizeof(sb)) == 0);

	/* length == 0 with a partially consumed block: state preserved. */
	off = 7;
	ret = mbedtls_aes_crypt_ctr(&aes, 0, &off, counter, sb, pt, out);
	zero_part_ok = (ret == 0) && (off == 7) &&
		       (memcmp(counter, counter0, sizeof(counter)) == 0) &&
		       (memcmp(sb, sb0, sizeof(sb)) == 0);

	/* nc_off == 15, 1 byte: consume only the last keystream byte. */
	memcpy(sb, ks, sizeof(sb));
	memcpy(counter, iv0, sizeof(counter));
	in[0] = 0x5A;
	off = 15;
	ret = mbedtls_aes_crypt_ctr(&aes, 1, &off, counter, sb, in, out);
	last_byte_ok = (ret == 0) &&
		       (out[0] == (unsigned char)(0x5A ^ ks[15])) &&
		       (off == 0) && (memcmp(counter, iv0, sizeof(counter)) == 0);

	/* nc_off == 1, 15 bytes: consume the rest, counter unchanged.
	 * The block was already partially consumed, so output byte i uses
	 * keystream byte i + 1 — not the same offset as a fresh NIST call. */
	for (i = 0; i < 15; i++) {
		want[i] = (unsigned char)(pt[i] ^ ks[i + 1]);
	}
	memcpy(sb, ks, sizeof(sb));
	memcpy(counter, iv0, sizeof(counter));
	off = 1;
	ret = mbedtls_aes_crypt_ctr(&aes, 15, &off, counter, sb, pt, out);
	tail15_ok = (ret == 0) && (memcmp(out, want, 15) == 0) &&
		    (off == 0) && (memcmp(counter, iv0, sizeof(counter)) == 0);

	mbedtls_aes_free(&aes);

	ZT_INFO("aes_ctr_state_contract",
		"algo=aes-128-ctr,bad_off=%d,zero=%d,zero_part=%d,last_byte=%d,tail15=%d",
		bad_off_ok, zero_ok, zero_part_ok, last_byte_ok, tail15_ok);

	zassert_true(bad_off_ok, "nc_off=16 was not rejected");
	zassert_true(zero_ok, "length=0 changed CTR state");
	zassert_true(zero_part_ok, "length=0 with nc_off=7 changed CTR state");
	zassert_true(last_byte_ok, "nc_off=15 / 1 byte consumed the wrong byte");
	zassert_true(tail15_ok, "nc_off=1 / 15 bytes ciphertext or state wrong");
}

/* ---- AES 并发：两个 context 交错使用同一硬件引擎 ----
 *
 * ★ 这是**唯一能发现"共享寄存器无互斥"的用例** —— 其余 AES 用例都是单线程顺序
 *   调用，结构上碰不到这条路径。
 *
 * 为什么要这么绕：ztest 的测试线程优先级是 -1（**协作式**），协作式线程不会被
 * 其它线程抢占，所以"两个线程互相打断"在测试线程里造不出来。办法是把被观察的
 * 长操作放进一个**可抢占**的独立线程 A，再由测试线程在 A 跑到半途时放行线程 B。
 *
 * 时序（tick = 100us，实测 CONFIG_SYS_CLOCK_TICKS_PER_SEC=10000）：
 *   t0      测试线程创建 B(prio 0) 与 A(prio 5)，然后 k_sleep(2 tick)
 *   t0+     B 先跑：给自己 setkey，然后阻塞在信号量上
 *   t0..    A 跑：对 8KB 做 CBC（约 0.5ms = 5 tick，远长于 2 tick）
 *   t0+2t   测试线程醒（prio -1，高于两者）→ 给出信号量 → join A（阻塞）
 *   t0+2t   B 就绪且 prio 0 高于 A 的 5 ⇒ **抢占 A**，此刻 A 正处在缓冲区中途
 *   t0+2t   B 对**另一个 context** 做一次 ECB ⇒ 改写共享的 KEY 与 CR 寄存器
 *   之后     B 退出 → A 从被打断处继续 ⇒ 其剩余块是在 B 的 KEY/CR 上算的
 *
 * 判定：A 的密文必须等于单线程参考值。
 *   - 当前驱动**没有任何互斥** ⇒ 必然不符（预期 FAIL）
 *   - 修好后（锁跨越整个 API 调用，或 CBC 改软件链接）⇒ 相符（预期 PASS）
 *
 * 本项刻意从**线程**（非 ISR）上下文制造交错，故对"睡眠锁"与"自旋锁"两种修法都有效。
 *
 * ⚠️ 诚实声明：若 A 在测试线程醒来之前就跑完（机器更慢/中断干扰），会退化成
 *    "没交错"从而 PASS。所以 **FAIL 能证明竞态存在，PASS 不能证明它不存在**。
 *    这里 A 的耗时约为等待窗口的 2.7 倍，留了余量。
 */
#define CONC_BYTES 8192

static K_THREAD_STACK_DEFINE(conc_a_stack, 4096);
static K_THREAD_STACK_DEFINE(conc_b_stack, 4096);
static struct k_thread conc_a_td, conc_b_td;
static K_SEM_DEFINE(conc_b_go, 0, 1);

static mbedtls_aes_context conc_ctx_a, conc_ctx_b;
/* The three 8 KiB buffers are used by one test only, so they are allocated
 * from the shared libc arena (CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE, 32 KiB)
 * instead of living in .bss for the whole boot.  This removes 24 KiB of
 * permanent static RAM; the test size, timing window and pass criteria are
 * unchanged.  malloc() returns max_align_t alignment, which satisfies the
 * 4-byte alignment the AES path needs. */
static unsigned char *conc_in;
static unsigned char *conc_out;
static unsigned char *conc_ref;
static unsigned char conc_key_a[16], conc_key_b[16], conc_iv[16];

/* A（可抢占，低优先级）：长 CBC —— 给 B 留出足够宽的抢占窗口 */
static void conc_thread_a(void *p1, void *p2, void *p3)
{
	unsigned char iv[16];

	ARG_UNUSED(p1); ARG_UNUSED(p2); ARG_UNUSED(p3);
	memcpy(iv, conc_iv, sizeof(iv));
	(void)mbedtls_aes_setkey_enc(&conc_ctx_a, conc_key_a, 128);
	(void)mbedtls_aes_crypt_cbc(&conc_ctx_a, MBEDTLS_AES_ENCRYPT,
				    CONC_BYTES, iv, conc_in, conc_out);
}

/* B（可抢占，优先级高于 A）：被放行后只做**一次 ECB**，就足以改写共享寄存器 */
static void conc_thread_b(void *p1, void *p2, void *p3)
{
	unsigned char blk[16], out[16];

	ARG_UNUSED(p1); ARG_UNUSED(p2); ARG_UNUSED(p3);
	(void)mbedtls_aes_setkey_enc(&conc_ctx_b, conc_key_b, 128);

	/* 超时兜底：万一 A 先跑完，B 也不能永远挂着 */
	if (k_sem_take(&conc_b_go, K_MSEC(100)) == 0) {
		memcpy(blk, conc_key_b, sizeof(blk));
		(void)mbedtls_aes_crypt_ecb(&conc_ctx_b, MBEDTLS_AES_ENCRYPT,
					    blk, out);
	}
}

ZTEST(cipher, aes_concurrent_ctx)
{
	unsigned char iv[16];
	unsigned char *arena;
	int same;
	int i;

	/* 3x8 KiB buffers live only for this test: take them from the libc arena
	 * (32 KiB) instead of keeping 24 KiB in .bss for the whole boot.  Same
	 * size / same timing / same criterion as before. */
	arena = malloc(3U * CONC_BYTES);
	zassert_not_null(arena,
			 "cipher concurrency: malloc(%u) failed (libc arena size?)",
			 (unsigned int)(3U * CONC_BYTES));
	conc_in  = arena;
	conc_out = arena + CONC_BYTES;
	conc_ref = arena + 2U * CONC_BYTES;

	/* 两把不同的密钥 —— 若 B 覆盖成功，A 的密文必然改变 */
	for (i = 0; i < 16; i++) {
		conc_key_a[i] = (unsigned char)(0x10 + i);
		conc_key_b[i] = (unsigned char)(0xA0 + i);
		conc_iv[i]    = (unsigned char)(0x30 + i);
		conc_in[i]    = conc_key_a[i];
	}
	for (i = 16; i < CONC_BYTES; i++) {
		conc_in[i] = (unsigned char)(i * 31 + 7);
	}

	/* 1) 单线程参考值 */
	mbedtls_aes_init(&conc_ctx_a);
	zassert_equal(mbedtls_aes_setkey_enc(&conc_ctx_a, conc_key_a, 128), 0,
		      "reference setkey failed");
	memcpy(iv, conc_iv, sizeof(iv));
	zassert_equal(mbedtls_aes_crypt_cbc(&conc_ctx_a, MBEDTLS_AES_ENCRYPT,
					    CONC_BYTES, iv, conc_in, conc_ref), 0,
		      "reference cbc failed");
	mbedtls_aes_free(&conc_ctx_a);

	/* 2) 并发跑：A 长 CBC，中途被 B 的一次 ECB 打断 */
	mbedtls_aes_init(&conc_ctx_a);
	mbedtls_aes_init(&conc_ctx_b);
	memset(conc_out, 0, CONC_BYTES);
	k_sem_reset(&conc_b_go);

	k_thread_create(&conc_b_td, conc_b_stack,
			K_THREAD_STACK_SIZEOF(conc_b_stack),
			conc_thread_b, NULL, NULL, NULL,
			K_PRIO_PREEMPT(0), 0, K_NO_WAIT);
	k_thread_create(&conc_a_td, conc_a_stack,
			K_THREAD_STACK_SIZEOF(conc_a_stack),
			conc_thread_a, NULL, NULL, NULL,
			K_PRIO_PREEMPT(5), 0, K_NO_WAIT);

	/* 让 A 跑进缓冲区中途（2 tick = 200us ≪ A 的 ~0.5ms） */
	k_sleep(K_TICKS(2));
	k_sem_give(&conc_b_go);

	(void)k_thread_join(&conc_a_td, K_MSEC(500));
	(void)k_thread_join(&conc_b_td, K_MSEC(500));

	mbedtls_aes_free(&conc_ctx_a);
	mbedtls_aes_free(&conc_ctx_b);

	same = (memcmp(conc_out, conc_ref, CONC_BYTES) == 0);

	free(arena);
	conc_in = conc_out = conc_ref = NULL;

	ZT_INFO("aes_concurrent_ctx",
		"bytes=%d,interleaved_eq_single_threaded=%d", CONC_BYTES, same);

	zassert_true(same,
		     "two AES contexts interleaved on the shared engine produced wrong ciphertext: "
		     "the driver has no mutual exclusion around the LSCRYPT registers");
}

/* ---- AES-192 / AES-256 KAT：覆盖驱动里**独立的密钥装载分支** ----
 *
 * `aes_hw_setkey()` 对 192 位（KEY4/KEY5）与 256 位（KEY4..KEY7）各有独立的
 * 装载代码，而既有回归**只测过 128 位** ⇒ 那两个分支从未被执行过。
 * 顺序/偏移/CRYPT_AESKS 一旦写错，只有用非 128 位密钥的调用方才踩得到，
 * 且表现为**静默的错误密文**。
 *
 * ECB 真源 FIPS-197 C.2/C.3；CBC 真源 NIST SP800-38A F.2.2/F.2.3（前 2 块）。
 * 注意两部分用的是**不同的密钥**（两套标准各自选例）。
 */
ZTEST(cipher, aes192_256_kat)
{
	static const struct {
		unsigned int keybits;
		const char *ekey, *ept, *ect;
		const char *ckey, *civ, *cpt, *cct;
	} v[2] = {
		{ 192, MT_AES192_ECB_KEY, MT_AES192_ECB_PT, MT_AES192_ECB_CT,
		  MT_AES192_CBC_KEY, MT_AES192_CBC_IV, MT_AES192_CBC_PT, MT_AES192_CBC_CT },
		{ 256, MT_AES256_ECB_KEY, MT_AES256_ECB_PT, MT_AES256_ECB_CT,
		  MT_AES256_CBC_KEY, MT_AES256_CBC_IV, MT_AES256_CBC_PT, MT_AES256_CBC_CT },
	};
	mbedtls_aes_context aes;
	/* ct is reused by the CBC leg, which writes 32 bytes. */
	unsigned char key[32], pt[16], ct[32], exp[16];
	unsigned char iv[16], iv0[16], cpt[32], cct[32], cdec[32];
	int ecb_ok[2], cbc_ok[2], dec_ok[2];
	int i, ret;

	for (i = 0; i < 2; i++) {
		ecb_ok[i] = cbc_ok[i] = dec_ok[i] = 0;

		/* --- ECB --- */
		zassert_equal(mt_unhexify(key, v[i].ekey), (int)(v[i].keybits / 8),
			      "aes%u key hex invalid", v[i].keybits);
		zassert_equal(mt_unhexify(pt, v[i].ept), 16, "aes%u ecb pt hex", v[i].keybits);
		zassert_equal(mt_unhexify(exp, v[i].ect), 16, "aes%u ecb ct hex", v[i].keybits);

		mbedtls_aes_init(&aes);
		ret = mbedtls_aes_setkey_enc(&aes, key, v[i].keybits);
		if (ret == 0) {
			ret = mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, pt, ct);
		}
		mbedtls_aes_free(&aes);
		ecb_ok[i] = (ret == 0) && (memcmp(ct, exp, 16) == 0);

		/* --- CBC：加密 KAT + 解密回环 --- */
		zassert_equal(mt_unhexify(key, v[i].ckey), (int)(v[i].keybits / 8),
			      "aes%u cbc key hex invalid", v[i].keybits);
		zassert_equal(mt_unhexify(iv0, v[i].civ), 16, "aes%u cbc iv hex", v[i].keybits);
		zassert_equal(mt_unhexify(cpt, v[i].cpt), 32, "aes%u cbc pt hex", v[i].keybits);
		zassert_equal(mt_unhexify(cct, v[i].cct), 32, "aes%u cbc ct hex", v[i].keybits);

		mbedtls_aes_init(&aes);
		ret = mbedtls_aes_setkey_enc(&aes, key, v[i].keybits);
		if (ret == 0) {
			memcpy(iv, iv0, sizeof(iv));
			ret = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT, 32, iv, cpt, ct);
		}
		cbc_ok[i] = (ret == 0) && (memcmp(ct, cct, 32) == 0);

		if (ret == 0) {
			memcpy(iv, iv0, sizeof(iv));
			ret = mbedtls_aes_setkey_dec(&aes, key, v[i].keybits);
		}
		if (ret == 0) {
			ret = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_DECRYPT, 32, iv, cct, cdec);
		}
		dec_ok[i] = (ret == 0) && (memcmp(cdec, cpt, 32) == 0);

		mbedtls_aes_free(&aes);
	}

	ZT_INFO("aes192_256_kat",
		"ecb192=%d,cbc192=%d,dec192=%d,ecb256=%d,cbc256=%d,dec256=%d",
		ecb_ok[0], cbc_ok[0], dec_ok[0], ecb_ok[1], cbc_ok[1], dec_ok[1]);

	zassert_true(ecb_ok[0], "AES-192 ECB != FIPS-197 C.2 (KEY4/KEY5 load path)");
	zassert_true(cbc_ok[0], "AES-192 CBC != NIST F.2.2");
	zassert_true(dec_ok[0], "AES-192 CBC decrypt round trip failed");
	zassert_true(ecb_ok[1], "AES-256 ECB != FIPS-197 C.3 (KEY4..KEY7 load path)");
	zassert_true(cbc_ok[1], "AES-256 CBC != NIST F.2.3");
	zassert_true(dec_ok[1], "AES-256 CBC decrypt round trip failed");
}

/* ---- CBC 长度契约 ----
 *
 * 现驱动用 `__ASSERT_NO_MSG(length % 16 == 0)` 代替错误码：
 *   - CONFIG_ASSERT=y（本工程）⇒ 非整块长度直接 kernel fatal；
 *   - CONFIG_ASSERT=n（生产常见）⇒ 断言被编译掉，循环按整块**越界读写**。
 * 上游 `library/aes.c` 的正确行为是返回 `MBEDTLS_ERR_AES_INVALID_INPUT_LENGTH`。
 *
 * 另：`length == 0` 时驱动没有早退，加密分支会读 `output` 之前 16 字节，
 * 解密分支会把**未初始化的栈**写进调用方的 `iv`。正确行为是返回 0 且
 * **完全不触碰** `iv` / `output`。
 *
 * 注意顺序：先把不涉及断言的 `length==0` 查完并打印 INFO，再做可能触发
 * kernel fatal 的非整块检查 —— 否则断言一旦发生，测试线程被打死，前面的
 * 结果就进不了报告。
 */
ZTEST(cipher, aes_cbc_len_contract)
{
	mbedtls_aes_context aes;
	unsigned char key[16], iv[16], iv0[16];
	unsigned char in[32], out[40];
	int ret, zero_ok, bad_len_ok;

	zassert_equal(mt_unhexify(key, MT_AES128CBC_KEY), 16, "cbc key hex invalid");
	zassert_equal(mt_unhexify(iv0, MT_AES128CBC_IV), 16, "cbc iv hex invalid");
	memset(in, 0x11, sizeof(in));

	mbedtls_aes_init(&aes);
	zassert_equal(mbedtls_aes_setkey_enc(&aes, key, 128), 0, "cbc setkey failed");

	/* 1) length == 0：必须返回 0，且 iv 与 output 原封不动 */
	memset(out, 0x5A, sizeof(out));
	memcpy(iv, iv0, sizeof(iv));
	ret = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT, 0, iv, in, out + 4);
	zero_ok = (ret == 0) &&
		  (memcmp(iv, iv0, sizeof(iv)) == 0) &&   /* iv 未被改写 */
		  (out[4] == 0x5A);                       /* output 未被写入 */

	ZT_INFO("aes_cbc_len_contract", "zero_len_ok=%d", zero_ok);

	/* 2) 非整块长度：必须返回错误码，而不是断言 / 越界 */
	memset(out, 0xA5, sizeof(out));
	memcpy(iv, iv0, sizeof(iv));
	ret = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT, 17, iv, in, out + 4);
	bad_len_ok = (ret != 0);

	mbedtls_aes_free(&aes);

	ZT_INFO("aes_cbc_len_contract", "bad_len_ok=%d", bad_len_ok);

	zassert_true(zero_ok,
		     "CBC length==0 must return 0 and leave iv/output untouched");
	zassert_true(bad_len_ok,
		     "CBC with length=17 must return MBEDTLS_ERR_AES_INVALID_INPUT_LENGTH, not assert/overrun");
}

#endif /* MT_MBEDTLS_HW_CIPHER */
