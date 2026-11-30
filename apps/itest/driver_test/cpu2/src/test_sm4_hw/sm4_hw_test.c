/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * sm4_hw：cpu2 SM4 硬件 ALT（LinkedSemi sm4_alt）功能核心。
 *
 * 2026-11-27 从 test_mbedtls_hw/cipher_test.c 抽取 9 个 SM4 用例：
 *   sm4_ecb / sm4_cbc / sm4_ctr
 *   sm4_ecb_contract / sm4_ctr_contract / sm4_ctr_nc_off_guard
 *   sm4_gcm_kat / sm4_gcm_inplace / sm4_gcm_contract
 * 断言、向量值、计时和 ZT_INFO 字段逐字保留；AES 用例留在 cpu1。
 *
 * 为什么独立成包：cpu2 cipher 整体因 ram_ro 376K 放不下而暂缓，但 SM4 硬件
 * 路径在 cpu1 无 SM4 ALT、完全零覆盖。只抽 SM4 用例，避免把 AES 代码与
 * 框架 catalog 的大头（29 例约 88K）一起拉进来。
 *
 * sm4_alt 只有 ECB/CTR 原语，无 CBC API；SM4-CBC 在测试层用 ECB 原语组合
 * （CBC 语义标准链接），与 OpenSSL 生成的标准 CBC 向量比对。
 */

#include "sm4_vectors.h"
#include "ztest_glue.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include <mbedtls/sm4_alt.h>

#define SM4_BLOCK 16

ZTEST_SUITE(sm4_hw, NULL, NULL, NULL, NULL, NULL);

/* ---- package-local helpers (avoid duplicate global mt_* when the full
 *      test_mbedtls_hw package is enabled in the same image) ---- */

static int sm4_unhexify(unsigned char *obuf, const char *ibuf)
{
	unsigned char c, c2;
	int len = (int)(strlen(ibuf) / 2);

	while (*ibuf != 0) {
		c = *ibuf++;
		if (c >= '0' && c <= '9') {
			c -= '0';
		} else if (c >= 'a' && c <= 'f') {
			c -= 'a' - 10;
		} else if (c >= 'A' && c <= 'F') {
			c -= 'A' - 10;
		} else {
			return -1;
		}

		c2 = *ibuf++;
		if (c2 >= '0' && c2 <= '9') {
			c2 -= '0';
		} else if (c2 >= 'a' && c2 <= 'f') {
			c2 -= 'a' - 10;
		} else if (c2 >= 'A' && c2 <= 'F') {
			c2 -= 'A' - 10;
		} else {
			return -1;
		}

		*obuf++ = (c << 4) | c2;
	}

	return len;
}

static void sm4_assert_mem_eq(const unsigned char *act, const unsigned char *exp,
			      size_t len, const char *where_fmt, ...)
{
	size_t i;

	for (i = 0; i < len && act[i] == exp[i]; i++) {
	}
	if (i == len) {
		return;
	}

	char where[64];
	va_list ap;

	va_start(ap, where_fmt);
	vsnprintf(where, sizeof(where), where_fmt, ap);
	va_end(ap);

	zassert_mem_equal(act, exp, len,
			  "%s: byte[%u] 0x%02x != 0x%02x",
			  where, (unsigned int)i, act[i], exp[i]);
}

/* ---- SM4-ECB：draft-ribose-cfrg-sm4-10 A.2.1.1（加密向量 + 解密回环） ----
 * sm4_alt 硬件路径按 uint32_t 访问缓冲 → 缓冲 4 字节对齐。 */
ZTEST(sm4_hw, sm4_ecb)
{
	mbedtls_sm4_context sm4;
	unsigned char key[16] __attribute__((aligned(4)));
	unsigned char pt[32] __attribute__((aligned(4)));
	unsigned char enc[32] __attribute__((aligned(4)));
	unsigned char dec[32] __attribute__((aligned(4)));
	uint32_t t0, us;
	int ret;

	zassert_equal(sm4_unhexify(key, SM4V_KEY), 16, "sm4 key hex invalid");
	zassert_equal(sm4_unhexify(pt, SM4V_PT), 32, "sm4 pt hex invalid");

	t0 = k_cycle_get_32();

	mbedtls_sm4_init(&sm4);
	ret = mbedtls_sm4_setkey_enc(&sm4, key);
	if (ret == 0) {
		ret = mbedtls_sm4_crypt_ecb(&sm4, MBEDTLS_SM4_ENCRYPT,
					    sizeof(pt), pt, enc);
	}
	if (ret == 0) {
		uint8_t exp_ct[32];

		zassert_equal(sm4_unhexify(exp_ct, SM4V_ECB_CT), 32,
			      "sm4 ecb ct hex invalid");
		sm4_assert_mem_eq(enc, exp_ct, sizeof(pt), "sm4-ecb enc");
	}
	if (ret == 0) {
		ret = mbedtls_sm4_crypt_ecb(&sm4, MBEDTLS_SM4_DECRYPT,
					    sizeof(enc), enc, dec);
		if (ret == 0) {
			sm4_assert_mem_eq(dec, pt, sizeof(pt), "sm4-ecb dec");
		}
	}
	mbedtls_sm4_free(&sm4);

	us = (uint32_t)k_cyc_to_us_floor64(k_cycle_get_32() - t0);
	ZT_INFO("sm4_ecb", "algo=sm4-ecb,bytes=%u,us=%u",
		(unsigned int)sizeof(pt), us);
	zassert_equal(ret, 0, "sm4_ecb ret=%d", ret);
}

/* ---- SM4-CBC：CBC 语义用 sm4_alt 的 ECB 原语在测试层组合，与 OpenSSL
 * 生成的标准 CBC 向量比对 + 解密回环。 ---- */
static int sm4_cbc_crypt(mbedtls_sm4_context *sm4, unsigned char *out,
			 const unsigned char *in, size_t len,
			 const unsigned char *iv, bool encrypt)
{
	unsigned char chain[SM4_BLOCK] __attribute__((aligned(4)));
	int ret = 0;

	memcpy(chain, iv, sizeof(chain));

	for (size_t off = 0; off < len && ret == 0; off += SM4_BLOCK) {
		unsigned char block[SM4_BLOCK] __attribute__((aligned(4)));
		unsigned char x[SM4_BLOCK] __attribute__((aligned(4)));

		memcpy(block, in + off, SM4_BLOCK);
		if (encrypt) {
			for (int i = 0; i < SM4_BLOCK; i++) {
				x[i] = block[i] ^ chain[i];
			}
			ret = mbedtls_sm4_crypt_ecb(sm4, MBEDTLS_SM4_ENCRYPT,
						    SM4_BLOCK, x, out + off);
			memcpy(chain, out + off, SM4_BLOCK);
		} else {
			ret = mbedtls_sm4_crypt_ecb(sm4, MBEDTLS_SM4_DECRYPT,
						    SM4_BLOCK, in + off, x);
			if (ret == 0) {
				for (int i = 0; i < SM4_BLOCK; i++) {
					out[off + i] = x[i] ^ chain[i];
				}
				memcpy(chain, in + off, SM4_BLOCK);
			}
		}
	}
	return ret;
}

ZTEST(sm4_hw, sm4_cbc)
{
	mbedtls_sm4_context sm4;
	unsigned char key[16] __attribute__((aligned(4)));
	unsigned char iv[16] __attribute__((aligned(4)));
	unsigned char pt[32] __attribute__((aligned(4)));
	unsigned char enc[32] __attribute__((aligned(4)));
	unsigned char dec[32] __attribute__((aligned(4)));
	uint32_t t0, us;
	int ret;

	zassert_equal(sm4_unhexify(key, SM4V_KEY), 16, "sm4 key hex invalid");
	zassert_equal(sm4_unhexify(pt, SM4V_PT), 32, "sm4 pt hex invalid");
	memcpy(iv, key, sizeof(iv));   /* 本向量 key=IV */

	t0 = k_cycle_get_32();

	mbedtls_sm4_init(&sm4);
	ret = mbedtls_sm4_setkey_enc(&sm4, key);
	if (ret == 0) {
		ret = sm4_cbc_crypt(&sm4, enc, pt, sizeof(pt), iv, true);
	}
	if (ret == 0) {
		uint8_t exp_ct[32];

		zassert_equal(sm4_unhexify(exp_ct, SM4V_CBC_CT), 32,
			      "sm4 cbc ct hex invalid");
		sm4_assert_mem_eq(enc, exp_ct, sizeof(pt), "sm4-cbc enc");
	}
	if (ret == 0) {
		ret = sm4_cbc_crypt(&sm4, dec, enc, sizeof(enc), iv, false);
		if (ret == 0) {
			sm4_assert_mem_eq(dec, pt, sizeof(pt), "sm4-cbc dec");
		}
	}
	mbedtls_sm4_free(&sm4);

	us = (uint32_t)k_cyc_to_us_floor64(k_cycle_get_32() - t0);
	ZT_INFO("sm4_cbc", "algo=sm4-cbc,bytes=%u,us=%u",
		(unsigned int)sizeof(pt), us);
	zassert_equal(ret, 0, "sm4_cbc ret=%d", ret);
}

/* ---- SM4-CTR：draft-ribose-cfrg-sm4-10 A.2.5.1 风格向量 ---- */
ZTEST(sm4_hw, sm4_ctr)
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

	zassert_equal(sm4_unhexify(key, SM4V_CTR_KEY), 16, "sm4 ctr key hex invalid");
	zassert_equal(sm4_unhexify(iv, SM4V_CTR_IV), 16, "sm4 ctr iv hex invalid");
	zassert_equal(sm4_unhexify(pt, SM4V_CTR_PT), 32, "sm4 ctr pt hex invalid");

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

		zassert_equal(sm4_unhexify(exp_ct, SM4V_CTR_CT), 32,
			      "sm4 ctr ct hex invalid");
		sm4_assert_mem_eq(enc, exp_ct, sizeof(pt), "sm4-ctr enc");
	}
	if (ret == 0) {
		memcpy(nonce, iv, sizeof(nonce));
		memset(sb, 0, sizeof(sb));
		off = 0;
		ret = mbedtls_sm4_crypt_ctr(&sm4, sizeof(enc), &off, nonce, sb,
					    enc, dec);
		if (ret == 0) {
			sm4_assert_mem_eq(dec, pt, sizeof(pt), "sm4-ctr dec");
		}
	}
	mbedtls_sm4_free(&sm4);

	us = (uint32_t)k_cyc_to_us_floor64(k_cycle_get_32() - t0);
	ZT_INFO("sm4_ctr", "algo=sm4-ctr,bytes=%u,us=%u",
		(unsigned int)sizeof(pt), us);
	zassert_equal(ret, 0, "sm4_ctr ret=%d", ret);
}

/* ---- Big-endian 16-byte counter increment, independent of the driver. ---- */
static void sm4_test_ctr_inc(unsigned char c[16])
{
	for (int i = 15; i >= 0; i--) {
		if (++c[i] != 0) {
			break;
		}
	}
}

/* ---- ECB length contract ---- */
ZTEST(sm4_hw, sm4_ecb_contract)
{
	mbedtls_sm4_context sm4;
	unsigned char key[16] __attribute__((aligned(4)));
	unsigned char pt[32] __attribute__((aligned(4)));
	unsigned char exp[32] __attribute__((aligned(4)));
	unsigned char buf[32] __attribute__((aligned(4)));
	unsigned char out[32] __attribute__((aligned(4)));
	int zero_len, odd_len, over_len, valid, inplace;
	int ret;

	zassert_equal(sm4_unhexify(key, SM4V_KEY), 16, "sm4 key hex invalid");
	zassert_equal(sm4_unhexify(pt, SM4V_PT), 32, "sm4 pt hex invalid");
	zassert_equal(sm4_unhexify(exp, SM4V_ECB_CT), 32, "sm4 ct hex invalid");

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
ZTEST(sm4_hw, sm4_ctr_contract)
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

	zassert_equal(sm4_unhexify(key, SM4V_CTR_KEY), 16, "sm4 ctr key hex invalid");
	zassert_equal(sm4_unhexify(iv, SM4V_CTR_IV), 16, "sm4 ctr iv hex invalid");
	zassert_equal(sm4_unhexify(pt, SM4V_CTR_PT), 32, "sm4 ctr pt hex invalid");
	zassert_equal(sm4_unhexify(exp, SM4V_CTR_CT), 32, "sm4 ctr ct hex invalid");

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
ZTEST(sm4_hw, sm4_ctr_nc_off_guard)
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

	zassert_equal(sm4_unhexify(key, SM4V_CTR_KEY), 16, "sm4 ctr key hex invalid");
	zassert_equal(sm4_unhexify(iv, SM4V_CTR_IV), 16, "sm4 ctr iv hex invalid");
	zassert_equal(sm4_unhexify(pt, SM4V_CTR_PT), 32, "sm4 ctr pt hex invalid");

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

	if (sm4_unhexify(key, v->key) != 16 ||
	    sm4_unhexify(iv, v->iv) != (int)sizeof(iv) ||
	    sm4_unhexify(aad, v->aad) != (int)v->aadlen ||
	    sm4_unhexify(pt, v->pt) != (int)v->ptlen ||
	    sm4_unhexify(exp, v->ct) != (int)v->ptlen ||
	    sm4_unhexify(exp_tag, v->tag) != (int)v->taglen) {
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
ZTEST(sm4_hw, sm4_gcm_kat)
{
	static const struct sm4_gcm_vec v[] = {
		{ "RFC", SM4V_GCM_RFC_KEY, SM4V_GCM_RFC_IV, SM4V_GCM_RFC_AAD,
		  SM4V_GCM_RFC_PT, SM4V_GCM_RFC_CT, SM4V_GCM_RFC_TAG,
		  64, 20, SM4V_GCM_RFC_TAGLEN },
		{ "V1", SM4V_GCM_V1_KEY, SM4V_GCM_V1_IV, SM4V_GCM_V1_AAD,
		  SM4V_GCM_V1_PT, SM4V_GCM_V1_CT, SM4V_GCM_V1_TAG,
		  SM4V_GCM_V1_PTLEN, SM4V_GCM_V1_AADLEN, SM4V_GCM_V1_TAGLEN },
		{ "V2", SM4V_GCM_V2_KEY, SM4V_GCM_V2_IV, SM4V_GCM_V2_AAD,
		  SM4V_GCM_V2_PT, SM4V_GCM_V2_CT, SM4V_GCM_V2_TAG,
		  SM4V_GCM_V2_PTLEN, SM4V_GCM_V2_AADLEN, SM4V_GCM_V2_TAGLEN },
		{ "V3", SM4V_GCM_V3_KEY, SM4V_GCM_V3_IV, SM4V_GCM_V3_AAD,
		  SM4V_GCM_V3_PT, SM4V_GCM_V3_CT, SM4V_GCM_V3_TAG,
		  SM4V_GCM_V3_PTLEN, SM4V_GCM_V3_AADLEN, SM4V_GCM_V3_TAGLEN },
		{ "V4", SM4V_GCM_V4_KEY, SM4V_GCM_V4_IV, SM4V_GCM_V4_AAD,
		  SM4V_GCM_V4_PT, SM4V_GCM_V4_CT, SM4V_GCM_V4_TAG,
		  SM4V_GCM_V4_PTLEN, SM4V_GCM_V4_AADLEN, SM4V_GCM_V4_TAGLEN },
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
ZTEST(sm4_hw, sm4_gcm_inplace)
{
	mbedtls_sm4_gcm_context gcm;
	unsigned char key[16], iv[12], aad[20], pt[64], exp[64], exp_tag[16];
	unsigned char buf[64], tag[16];
	int ok_enc, ok_dec;
	int ret;

	zassert_equal(sm4_unhexify(key, SM4V_GCM_RFC_KEY), 16, "gcm key hex invalid");
	zassert_equal(sm4_unhexify(iv, SM4V_GCM_RFC_IV), 12, "gcm iv hex invalid");
	zassert_equal(sm4_unhexify(aad, SM4V_GCM_RFC_AAD), 20, "gcm aad hex invalid");
	zassert_equal(sm4_unhexify(pt, SM4V_GCM_RFC_PT), 64, "gcm pt hex invalid");
	zassert_equal(sm4_unhexify(exp, SM4V_GCM_RFC_CT), 64, "gcm ct hex invalid");
	zassert_equal(sm4_unhexify(exp_tag, SM4V_GCM_RFC_TAG), 16,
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
ZTEST(sm4_hw, sm4_gcm_contract)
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
