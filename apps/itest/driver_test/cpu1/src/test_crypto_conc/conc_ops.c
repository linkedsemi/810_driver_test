/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Self-checking crypto operations for the concurrent soak test.
 * All functions are re-entrant: every caller uses thread-private contexts
 * and buffers; the only shared state is what the drivers/mbedtls protect
 * themselves (which is exactly what this test exercises).
 */

#define MBEDTLS_ALLOW_PRIVATE_ACCESS

#include "conc_ops.h"
#include "crypto_conc_common.h"

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include <mbedtls/aes.h>
#include <mbedtls/gcm.h>
#include <mbedtls/sha256.h>
#include <mbedtls/sha512.h>
#include <mbedtls/bignum.h>
#include <mbedtls/ecp.h>
#include <mbedtls/ecdsa.h>
#include <mbedtls/rsa.h>

#include "hash_vectors.h"

#if defined(CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI) || 	defined(CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT)
#include "cipher_vectors.h"
#include "cipher_vectors_extra.h"
#endif
#if defined(CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT)
#include "cipher_vectors_sm4_gcm.h"
#endif
#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN)
#include "pointops_vectors.h"
#include "alt_vectors.h"
#endif
#if defined(CONFIG_MBEDTLS_RSA_LINKEDSEMI_OTBN_ALT)
#include "rsa_vectors.h"
#include "rsa_vectors_3072_4096.h"
#include "rsa_pq_vectors.h"
#endif

#if defined(CONFIG_MBEDTLS_SM3_LINKEDSEMI_OTBN_ALT) || \
	defined(CONFIG_MBEDTLS_SM3_LINKEDSEMI_HARDWARE_ALT)
#include <mbedtls/sm3_alt.h>
#define CC_HAVE_SM3 1
#endif

#if defined(CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT)
#include <mbedtls/sm4_alt.h>
#define CC_HAVE_SM4 1
#endif

#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN)
#include <otbn_pointops.h>
#include <otbn_ecc_scheme.h>
#define CC_HAVE_OTBN 1
#endif

#define CC_FAIL(e, name, code, det) \
	do { \
		(e)->stage = (name); \
		(e)->detail = (det); \
		return (code); \
	} while (0)

static const char *const hash_names[CC_HASH_COUNT] = {
	"sha224", "sha256", "sha384", "sha512", "sm3"
};

static int chk_mem(const uint8_t *act, const uint8_t *exp, size_t len,
		   struct cc_err *e, const char *stage)
{
	int diff = cc_mem_diff(act, exp, len);

	if (diff >= 0) {
		e->stage = stage;
		e->detail = diff;
		return -1;
	}
	return 0;
}

/* ======================================================================
 * Hash
 * ====================================================================== */

union hash_ctx {
	mbedtls_sha256_context sha256;
	mbedtls_sha512_context sha512;
#ifdef CC_HAVE_SM3
	mbedtls_sm3_context sm3;
#endif
};

static void hash_init(int alg, union hash_ctx *c)
{
	if (alg == CC_HASH_SHA224 || alg == CC_HASH_SHA256) {
		mbedtls_sha256_init(&c->sha256);
	} else if (alg == CC_HASH_SHA384 || alg == CC_HASH_SHA512) {
		mbedtls_sha512_init(&c->sha512);
	}
#ifdef CC_HAVE_SM3
	else if (alg == CC_HASH_SM3) {
		mbedtls_sm3_init(&c->sm3);
	}
#endif
}

static void hash_free(int alg, union hash_ctx *c)
{
	if (alg == CC_HASH_SHA224 || alg == CC_HASH_SHA256) {
		mbedtls_sha256_free(&c->sha256);
	} else if (alg == CC_HASH_SHA384 || alg == CC_HASH_SHA512) {
		mbedtls_sha512_free(&c->sha512);
	}
#ifdef CC_HAVE_SM3
	else if (alg == CC_HASH_SM3) {
		mbedtls_sm3_free(&c->sm3);
	}
#endif
}

static int hash_starts(int alg, union hash_ctx *c)
{
	switch (alg) {
	case CC_HASH_SHA224:
		return mbedtls_sha256_starts(&c->sha256, 1);
	case CC_HASH_SHA256:
		return mbedtls_sha256_starts(&c->sha256, 0);
	case CC_HASH_SHA384:
		return mbedtls_sha512_starts(&c->sha512, 1);
	case CC_HASH_SHA512:
		return mbedtls_sha512_starts(&c->sha512, 0);
	case CC_HASH_SM3:
#ifdef CC_HAVE_SM3
		return mbedtls_sm3_starts(&c->sm3);
#else
		return -ENOTSUP;
#endif
	default:
		return -EINVAL;
	}
}

static int hash_update(int alg, union hash_ctx *c, const uint8_t *in, size_t len)
{
	switch (alg) {
	case CC_HASH_SHA224:
	case CC_HASH_SHA256:
		return mbedtls_sha256_update(&c->sha256, in, len);
	case CC_HASH_SHA384:
	case CC_HASH_SHA512:
		return mbedtls_sha512_update(&c->sha512, in, len);
	case CC_HASH_SM3:
#ifdef CC_HAVE_SM3
		return mbedtls_sm3_update(&c->sm3, in, len);
#else
		return -ENOTSUP;
#endif
	default:
		return -EINVAL;
	}
}

static int hash_finish(int alg, union hash_ctx *c, uint8_t *out)
{
	switch (alg) {
	case CC_HASH_SHA224:
	case CC_HASH_SHA256:
		return mbedtls_sha256_finish(&c->sha256, out);
	case CC_HASH_SHA384:
	case CC_HASH_SHA512:
		return mbedtls_sha512_finish(&c->sha512, out);
	case CC_HASH_SM3:
#ifdef CC_HAVE_SM3
		return mbedtls_sm3_finish(&c->sm3, out);
#else
		return -ENOTSUP;
#endif
	default:
		return -EINVAL;
	}
}

static size_t hash_md_size(int alg)
{
	switch (alg) {
	case CC_HASH_SHA224:
		return 28;
	case CC_HASH_SHA384:
		return 48;
	case CC_HASH_SHA512:
		return 64;
	default:
		return 32;
	}
}

static int hash_calc(int alg, const uint8_t *in, size_t len, int million,
		     uint32_t *rng, uint8_t *out)
{
	union hash_ctx c;
	int ret;

	hash_init(alg, &c);
	ret = hash_starts(alg, &c);
	if (ret == 0) {
		if (million) {
			const uint8_t *chunk = cc_long_chunk();
			size_t off = 0;

			while (off < len && ret == 0) {
				size_t n = len - off;

				if (n > 1000U) {
					n = 1000U;
				}
				ret = hash_update(alg, &c, chunk, n);
				off += n;
			}
		} else if (len == 0) {
			ret = hash_update(alg, &c, in, 0);
		} else if (rng != NULL) {
			size_t off = 0;

			while (off < len && ret == 0) {
				size_t rem = len - off;
				size_t n = 1 + cc_rand_below(rng, (uint32_t)rem);

				if (n > rem) {
					n = rem;
				}
				ret = hash_update(alg, &c, in + off, n);
				off += n;
			}
		} else {
			ret = hash_update(alg, &c, in, len);
		}
	}
	if (ret == 0) {
		ret = hash_finish(alg, &c, out);
	}
	hash_free(alg, &c);
	return ret;
}

static const struct mt_hash_vector *hash_vec_table(int alg, size_t *count)
{
	switch (alg) {
	case CC_HASH_SHA224:
		*count = ARRAY_SIZE(mt_sha224_vecs);
		return mt_sha224_vecs;
	case CC_HASH_SHA256:
		*count = ARRAY_SIZE(mt_sha256_vecs);
		return mt_sha256_vecs;
	case CC_HASH_SHA384:
		*count = ARRAY_SIZE(mt_sha384_vecs);
		return mt_sha384_vecs;
	case CC_HASH_SHA512:
		*count = ARRAY_SIZE(mt_sha512_vecs);
		return mt_sha512_vecs;
	case CC_HASH_SM3:
#ifdef CC_HAVE_SM3
		*count = ARRAY_SIZE(mt_sm3_vecs);
		return mt_sm3_vecs;
#else
		*count = 0;
		return NULL;
#endif
	default:
		*count = 0;
		return NULL;
	}
}

int cc_hash_vec_count(int alg)
{
	size_t n = 0;

	(void)hash_vec_table(alg, &n);
	return (int)n;
}

int cc_hash_kat(int alg, int vec_idx, uint32_t *rng, struct cc_err *e)
{
	const struct mt_hash_vector *vecs;
	size_t nvecs = 0;
	uint8_t md[64];
	uint8_t exp[64];
	const char *in;
	size_t len;
	int million, ret, hexlen;

	if (alg < 0 || alg >= CC_HASH_COUNT) {
		CC_FAIL(e, "hash_bad_alg", -EINVAL, alg);
	}
	vecs = hash_vec_table(alg, &nvecs);
	if (vecs == NULL || vec_idx < 0 || (size_t)vec_idx >= nvecs) {
		CC_FAIL(e, hash_names[alg < 0 || alg >= CC_HASH_COUNT ? 0 : alg],
			-EINVAL, vec_idx);
	}

	million = (vecs[vec_idx].input == MT_HASH_MILLION_A);
	in = vecs[vec_idx].input;
	len = million ? MT_HASH_MILLION_A_LEN : strlen(vecs[vec_idx].input);

	ret = hash_calc(alg, (const uint8_t *)(million ? NULL : in), len,
			million, rng, md);
	if (ret != 0) {
		CC_FAIL(e, hash_names[alg], ret, 0);
	}

	hexlen = cc_unhexify(exp, vecs[vec_idx].md_hex);
	if (hexlen != (int)hash_md_size(alg)) {
		CC_FAIL(e, hash_names[alg], -EINVAL, hexlen);
	}
	if (chk_mem(md, exp, hash_md_size(alg), e, hash_names[alg]) != 0) {
		return -1;
	}
	return 0;
}

int cc_hash_random(int alg, uint32_t *rng, struct cc_err *e)
{
	uint8_t msg[128];
	uint8_t md1[64];
	uint8_t md2[64];
	size_t len;
	int ret;

	if (alg < 0 || alg >= CC_HASH_COUNT) {
		CC_FAIL(e, "hash_random_bad_alg", -EINVAL, alg);
	}
	len = cc_rand_below(rng, sizeof(msg) + 1);
	cc_rand_bytes(rng, msg, len);

	ret = hash_calc(alg, msg, len, 0, NULL, md1);
	if (ret != 0) {
		CC_FAIL(e, hash_names[alg], ret, 1);
	}
	ret = hash_calc(alg, msg, len, 0, rng, md2);
	if (ret != 0) {
		CC_FAIL(e, hash_names[alg], ret, 2);
	}
	if (chk_mem(md1, md2, hash_md_size(alg), e, hash_names[alg]) != 0) {
		return -1;
	}
	return 0;
}

/* ======================================================================
 * AES
 * ====================================================================== */

#if defined(CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI)

int cc_aes_vec_count(int alg)
{
	return (alg == CC_AES_XTS) ? 3 : 1;
}

static int aes_kat_cbc(struct cc_err *e)
{
	mbedtls_aes_context aes;
	unsigned char key[16], iv0[16], iv[16], pt[64], ct[64], dec[64], exp[64];
	int ret;

	if (cc_unhexify(key, MT_AES128CBC_KEY) != 16 ||
	    cc_unhexify(iv0, MT_AES128CBC_IV) != 16 ||
	    cc_unhexify(pt, MT_AES128CBC_PT) != 64 ||
	    cc_unhexify(exp, MT_AES128CBC_CT) != 64) {
		CC_FAIL(e, "aes_cbc_vector", -EINVAL, 0);
	}

	mbedtls_aes_init(&aes);
	memcpy(iv, iv0, sizeof(iv));
	ret = mbedtls_aes_setkey_enc(&aes, key, 128);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT,
					    sizeof(pt), iv, pt, ct);
	}
	if (ret != 0) {
		mbedtls_aes_free(&aes);
		CC_FAIL(e, "aes_cbc_enc", ret, 0);
	}
	if (chk_mem(ct, exp, sizeof(pt), e, "aes_cbc_kat") != 0) {
		mbedtls_aes_free(&aes);
		return -1;
	}
	memcpy(iv, iv0, sizeof(iv));
	ret = mbedtls_aes_setkey_dec(&aes, key, 128);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_DECRYPT,
					    sizeof(ct), iv, ct, dec);
	}
	mbedtls_aes_free(&aes);
	if (ret != 0) {
		CC_FAIL(e, "aes_cbc_dec", ret, 0);
	}
	if (chk_mem(dec, pt, sizeof(pt), e, "aes_cbc_dec_cmp") != 0) {
		return -1;
	}
	return 0;
}

static int aes_kat_ctr(struct cc_err *e)
{
	mbedtls_aes_context aes;
	unsigned char key[16], iv0[16], iv[16], pt[64], ct[64], dec[64], exp[64];
	unsigned char sb[16];
	size_t off;
	int ret;

	if (cc_unhexify(key, MT_AES128CTR_KEY) != 16 ||
	    cc_unhexify(iv0, MT_AES128CTR_IV) != 16 ||
	    cc_unhexify(pt, MT_AES128CTR_PT) != 64 ||
	    cc_unhexify(exp, MT_AES128CTR_CT) != 64) {
		CC_FAIL(e, "aes_ctr_vector", -EINVAL, 0);
	}

	mbedtls_aes_init(&aes);
	memcpy(iv, iv0, sizeof(iv));
	memset(sb, 0, sizeof(sb));
	off = 0;
	ret = mbedtls_aes_setkey_enc(&aes, key, 128);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_ctr(&aes, sizeof(pt), &off, iv, sb,
					    pt, ct);
	}
	if (ret != 0) {
		mbedtls_aes_free(&aes);
		CC_FAIL(e, "aes_ctr_enc", ret, 0);
	}
	if (chk_mem(ct, exp, sizeof(pt), e, "aes_ctr_kat") != 0) {
		mbedtls_aes_free(&aes);
		return -1;
	}
	memcpy(iv, iv0, sizeof(iv));
	memset(sb, 0, sizeof(sb));
	off = 0;
	ret = mbedtls_aes_setkey_enc(&aes, key, 128);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_ctr(&aes, sizeof(ct), &off, iv, sb,
					    ct, dec);
	}
	mbedtls_aes_free(&aes);
	if (ret != 0) {
		CC_FAIL(e, "aes_ctr_dec", ret, 0);
	}
	if (chk_mem(dec, pt, sizeof(pt), e, "aes_ctr_dec_cmp") != 0) {
		return -1;
	}
	return 0;
}

static int aes_kat_gcm(struct cc_err *e)
{
	mbedtls_gcm_context gcm;
	unsigned char key[16], iv[16], pt[32], aad[16], ct[32], tag[16];
	unsigned char dec[32], exp_ct[32], exp_tag[16];
	int ret;

	if (cc_unhexify(key, MT_AES128GCM_KEY) != 16 ||
	    cc_unhexify(iv, MT_AES128GCM_IV) != 16 ||
	    cc_unhexify(pt, MT_AES128GCM_PT) != 32 ||
	    cc_unhexify(aad, MT_AES128GCM_AAD) != 16 ||
	    cc_unhexify(exp_ct, MT_AES128GCM_CT) != 32 ||
	    cc_unhexify(exp_tag, MT_AES128GCM_TAG) != 16) {
		CC_FAIL(e, "aes_gcm_vector", -EINVAL, 0);
	}

	mbedtls_gcm_init(&gcm);
	ret = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 128);
	if (ret == 0) {
		ret = mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT,
						sizeof(pt), iv, sizeof(iv),
						aad, sizeof(aad), pt, ct,
						sizeof(tag), tag);
	}
	if (ret != 0) {
		mbedtls_gcm_free(&gcm);
		CC_FAIL(e, "aes_gcm_enc", ret, 0);
	}
	if (chk_mem(ct, exp_ct, sizeof(pt), e, "aes_gcm_ct") != 0 ||
	    chk_mem(tag, exp_tag, sizeof(tag), e, "aes_gcm_tag") != 0) {
		mbedtls_gcm_free(&gcm);
		return -1;
	}
	ret = mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_DECRYPT,
					sizeof(ct), iv, sizeof(iv),
					aad, sizeof(aad), ct, dec,
					sizeof(tag), tag);
	mbedtls_gcm_free(&gcm);
	if (ret != 0) {
		CC_FAIL(e, "aes_gcm_dec", ret, 0);
	}
	if (chk_mem(dec, pt, sizeof(pt), e, "aes_gcm_dec_cmp") != 0) {
		return -1;
	}
	return 0;
}

static int aes_kat_ecb(struct cc_err *e)
{
	mbedtls_aes_context aes;
	unsigned char key[16], pt[16], ct[16], dec[16], exp[16];
	int ret;

	if (cc_unhexify(key, MT_AES128ECB_KEY) != 16 ||
	    cc_unhexify(pt, MT_AES128ECB_PT) != 16 ||
	    cc_unhexify(exp, MT_AES128ECB_CT) != 16) {
		CC_FAIL(e, "aes_ecb_vector", -EINVAL, 0);
	}

	mbedtls_aes_init(&aes);
	ret = mbedtls_aes_setkey_enc(&aes, key, 128);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, pt, ct);
	}
	if (ret != 0) {
		mbedtls_aes_free(&aes);
		CC_FAIL(e, "aes_ecb_enc", ret, 0);
	}
	if (chk_mem(ct, exp, sizeof(pt), e, "aes_ecb_kat") != 0) {
		mbedtls_aes_free(&aes);
		return -1;
	}
	ret = mbedtls_aes_setkey_dec(&aes, key, 128);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_DECRYPT, ct, dec);
	}
	mbedtls_aes_free(&aes);
	if (ret != 0) {
		CC_FAIL(e, "aes_ecb_dec", ret, 0);
	}
	if (chk_mem(dec, pt, sizeof(pt), e, "aes_ecb_dec_cmp") != 0) {
		return -1;
	}
	return 0;
}

static int aes_kat_xts(int vec_idx, struct cc_err *e)
{
	static const struct {
		const char *key, *du, *pt, *ct;
	} vec[3] = {
		{ MT_AES128XTS1_KEY, MT_AES128XTS1_DU,
		  MT_AES128XTS1_PT, MT_AES128XTS1_CT },
		{ MT_AES128XTS2_KEY, MT_AES128XTS2_DU,
		  MT_AES128XTS2_PT, MT_AES128XTS2_CT },
		{ MT_AES128XTS3_KEY, MT_AES128XTS3_DU,
		  MT_AES128XTS3_PT, MT_AES128XTS3_CT },
	};
	mbedtls_aes_xts_context xts;
	unsigned char key[32], du[16], pt[32], exp[32], ct[32], dec[32];
	int ret;

	if (vec_idx < 0 || vec_idx >= 3) {
		CC_FAIL(e, "aes_xts_idx", -EINVAL, vec_idx);
	}
	if (cc_unhexify(key, vec[vec_idx].key) != 32 ||
	    cc_unhexify(du, vec[vec_idx].du) != 16 ||
	    cc_unhexify(pt, vec[vec_idx].pt) != 32 ||
	    cc_unhexify(exp, vec[vec_idx].ct) != 32) {
		CC_FAIL(e, "aes_xts_vector", -EINVAL, vec_idx);
	}

	mbedtls_aes_xts_init(&xts);
	ret = mbedtls_aes_xts_setkey_enc(&xts, key, 256);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_xts(&xts, MBEDTLS_AES_ENCRYPT, 32,
					    du, pt, ct);
	}
	mbedtls_aes_xts_free(&xts);
	if (ret != 0) {
		CC_FAIL(e, "aes_xts_enc", ret, vec_idx);
	}
	if (chk_mem(ct, exp, sizeof(pt), e, "aes_xts_kat") != 0) {
		return -1;
	}

	mbedtls_aes_xts_init(&xts);
	ret = mbedtls_aes_xts_setkey_dec(&xts, key, 256);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_xts(&xts, MBEDTLS_AES_DECRYPT, 32,
					    du, exp, dec);
	}
	mbedtls_aes_xts_free(&xts);
	if (ret != 0) {
		CC_FAIL(e, "aes_xts_dec", ret, vec_idx);
	}
	if (chk_mem(dec, pt, sizeof(pt), e, "aes_xts_dec_cmp") != 0) {
		return -1;
	}
	return 0;
}

int cc_aes_kat(int alg, int vec_idx, struct cc_err *e)
{
	switch (alg) {
	case CC_AES_CBC:
		return aes_kat_cbc(e);
	case CC_AES_CTR:
		return aes_kat_ctr(e);
	case CC_AES_GCM:
		return aes_kat_gcm(e);
	case CC_AES_ECB:
		return aes_kat_ecb(e);
	case CC_AES_XTS:
		return aes_kat_xts(vec_idx, e);
	default:
		CC_FAIL(e, "aes_bad_alg", -EINVAL, alg);
	}
}

int cc_aes_xts_steal(struct cc_err *e)
{
	mbedtls_aes_xts_context xts;
	unsigned char key[32], du[16], pt[55], ct[55], dec[55];
	int ret;

	if (cc_unhexify(key, MT_AES128XTS2_KEY) != 32 ||
	    cc_unhexify(du, MT_AES128XTS2_DU) != 16) {
		CC_FAIL(e, "aes_xts_steal_vector", -EINVAL, 0);
	}
	for (int i = 0; i < 55; i++) {
		pt[i] = (unsigned char)(i * 7 + 3);
	}

	mbedtls_aes_xts_init(&xts);
	ret = mbedtls_aes_xts_setkey_enc(&xts, key, 256);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_xts(&xts, MBEDTLS_AES_ENCRYPT, 55,
					    du, pt, ct);
	}
	mbedtls_aes_xts_free(&xts);
	if (ret != 0) {
		CC_FAIL(e, "aes_xts_steal_enc", ret, 0);
	}
	mbedtls_aes_xts_init(&xts);
	ret = mbedtls_aes_xts_setkey_dec(&xts, key, 256);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_xts(&xts, MBEDTLS_AES_DECRYPT, 55,
					    du, ct, dec);
	}
	mbedtls_aes_xts_free(&xts);
	if (ret != 0) {
		CC_FAIL(e, "aes_xts_steal_dec", ret, 0);
	}
	if (chk_mem(dec, pt, 55, e, "aes_xts_steal_cmp") != 0) {
		return -1;
	}
	if (chk_mem(ct, pt, 55, e, "aes_xts_steal_identity") == 0) {
		CC_FAIL(e, "aes_xts_steal_identity", -EIO, 0);
	}
	return 0;
}

static int aes_random_cbc(uint32_t *rng, struct cc_err *e)
{
	mbedtls_aes_context aes;
	uint8_t key[16], iv0[16], iv[16], pt[64], enc[64], dec[64];
	size_t len = 16U * (1U + cc_rand_below(rng, 4));
	int ret;

	cc_rand_bytes(rng, key, sizeof(key));
	cc_rand_bytes(rng, iv0, sizeof(iv0));
	cc_rand_bytes(rng, pt, len);

	mbedtls_aes_init(&aes);
	memcpy(iv, iv0, sizeof(iv));
	ret = mbedtls_aes_setkey_enc(&aes, key, 128);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT, len,
					    iv, pt, enc);
	}
	if (ret != 0) {
		mbedtls_aes_free(&aes);
		CC_FAIL(e, "aes_rand_cbc_enc", ret, 0);
	}
	memcpy(iv, iv0, sizeof(iv));
	ret = mbedtls_aes_setkey_dec(&aes, key, 128);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_DECRYPT, len,
					    iv, enc, dec);
	}
	mbedtls_aes_free(&aes);
	if (ret != 0) {
		CC_FAIL(e, "aes_rand_cbc_dec", ret, 0);
	}
	if (chk_mem(dec, pt, len, e, "aes_rand_cbc_cmp") != 0) {
		return -1;
	}
	return 0;
}

static int aes_random_ctr(uint32_t *rng, struct cc_err *e)
{
	mbedtls_aes_context aes;
	uint8_t key[16], iv0[16], iv[16], pt[80], enc[80], dec[80], sb[16];
	size_t len = 1U + cc_rand_below(rng, 80);
	size_t off = 0;
	int ret;

	cc_rand_bytes(rng, key, sizeof(key));
	cc_rand_bytes(rng, iv0, sizeof(iv0));
	cc_rand_bytes(rng, pt, len);

	mbedtls_aes_init(&aes);
	memcpy(iv, iv0, sizeof(iv));
	memset(sb, 0, sizeof(sb));
	ret = mbedtls_aes_setkey_enc(&aes, key, 128);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_ctr(&aes, len, &off, iv, sb, pt, enc);
	}
	if (ret != 0) {
		mbedtls_aes_free(&aes);
		CC_FAIL(e, "aes_rand_ctr_enc", ret, 0);
	}
	memcpy(iv, iv0, sizeof(iv));
	memset(sb, 0, sizeof(sb));
	off = 0;
	ret = mbedtls_aes_setkey_enc(&aes, key, 128);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_ctr(&aes, len, &off, iv, sb, enc, dec);
	}
	mbedtls_aes_free(&aes);
	if (ret != 0) {
		CC_FAIL(e, "aes_rand_ctr_dec", ret, 0);
	}
	if (chk_mem(dec, pt, len, e, "aes_rand_ctr_cmp") != 0) {
		return -1;
	}
	return 0;
}

static int aes_random_gcm(uint32_t *rng, struct cc_err *e)
{
	mbedtls_gcm_context gcm;
	uint8_t key[16], iv[12], aad[32], pt[80], ct[80], dec[80], tag[16];
	size_t len = cc_rand_below(rng, 81);
	size_t aad_len = cc_rand_below(rng, 33);
	int ret;

	cc_rand_bytes(rng, key, sizeof(key));
	cc_rand_bytes(rng, iv, sizeof(iv));
	cc_rand_bytes(rng, aad, aad_len);
	cc_rand_bytes(rng, pt, len);

	mbedtls_gcm_init(&gcm);
	ret = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 128);
	if (ret == 0) {
		ret = mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT,
						len, iv, sizeof(iv),
						aad_len ? aad : NULL, aad_len,
						pt, ct, sizeof(tag), tag);
	}
	if (ret != 0) {
		mbedtls_gcm_free(&gcm);
		CC_FAIL(e, "aes_rand_gcm_enc", ret, 0);
	}
	ret = mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_DECRYPT,
					len, iv, sizeof(iv),
					aad_len ? aad : NULL, aad_len,
					ct, dec, sizeof(tag), tag);
	mbedtls_gcm_free(&gcm);
	if (ret != 0) {
		CC_FAIL(e, "aes_rand_gcm_dec", ret, 0);
	}
	if (chk_mem(dec, pt, len, e, "aes_rand_gcm_cmp") != 0) {
		return -1;
	}
	return 0;
}

static int aes_random_ecb(uint32_t *rng, struct cc_err *e)
{
	mbedtls_aes_context aes;
	uint8_t key[16], pt[16], ct[16], dec[16];
	int ret;

	cc_rand_bytes(rng, key, sizeof(key));
	cc_rand_bytes(rng, pt, sizeof(pt));

	mbedtls_aes_init(&aes);
	ret = mbedtls_aes_setkey_enc(&aes, key, 128);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, pt, ct);
	}
	if (ret != 0) {
		mbedtls_aes_free(&aes);
		CC_FAIL(e, "aes_rand_ecb_enc", ret, 0);
	}
	ret = mbedtls_aes_setkey_dec(&aes, key, 128);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_DECRYPT, ct, dec);
	}
	mbedtls_aes_free(&aes);
	if (ret != 0) {
		CC_FAIL(e, "aes_rand_ecb_dec", ret, 0);
	}
	if (chk_mem(dec, pt, sizeof(pt), e, "aes_rand_ecb_cmp") != 0) {
		return -1;
	}
	return 0;
}

static int aes_random_xts(uint32_t *rng, struct cc_err *e)
{
	mbedtls_aes_xts_context xts;
	uint8_t key[32], du[16], pt[80], ct[80], dec[80];
	size_t len = 16U + cc_rand_below(rng, 65);
	int ret;

	cc_rand_bytes(rng, key, sizeof(key));
	cc_rand_bytes(rng, du, sizeof(du));
	cc_rand_bytes(rng, pt, len);

	mbedtls_aes_xts_init(&xts);
	ret = mbedtls_aes_xts_setkey_enc(&xts, key, 256);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_xts(&xts, MBEDTLS_AES_ENCRYPT, len,
					    du, pt, ct);
	}
	mbedtls_aes_xts_free(&xts);
	if (ret != 0) {
		CC_FAIL(e, "aes_rand_xts_enc", ret, (int)len);
	}
	mbedtls_aes_xts_init(&xts);
	ret = mbedtls_aes_xts_setkey_dec(&xts, key, 256);
	if (ret == 0) {
		ret = mbedtls_aes_crypt_xts(&xts, MBEDTLS_AES_DECRYPT, len,
					    du, ct, dec);
	}
	mbedtls_aes_xts_free(&xts);
	if (ret != 0) {
		CC_FAIL(e, "aes_rand_xts_dec", ret, (int)len);
	}
	if (chk_mem(dec, pt, len, e, "aes_rand_xts_cmp") != 0) {
		return -1;
	}
	return 0;
}

int cc_aes_random(int alg, uint32_t *rng, struct cc_err *e)
{
	switch (alg) {
	case CC_AES_CBC:
		return aes_random_cbc(rng, e);
	case CC_AES_CTR:
		return aes_random_ctr(rng, e);
	case CC_AES_GCM:
		return aes_random_gcm(rng, e);
	case CC_AES_ECB:
		return aes_random_ecb(rng, e);
	case CC_AES_XTS:
		return aes_random_xts(rng, e);
	default:
		CC_FAIL(e, "aes_rand_bad_alg", -EINVAL, alg);
	}
}

#else /* !CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI */

int cc_aes_vec_count(int alg)
{
	ARG_UNUSED(alg);
	return 0;
}

int cc_aes_kat(int alg, int vec_idx, struct cc_err *e)
{
	ARG_UNUSED(alg);
	ARG_UNUSED(vec_idx);
	CC_FAIL(e, "aes_unavailable", -ENOTSUP, 0);
}

int cc_aes_random(int alg, uint32_t *rng, struct cc_err *e)
{
	ARG_UNUSED(alg);
	ARG_UNUSED(rng);
	CC_FAIL(e, "aes_unavailable", -ENOTSUP, 0);
}

int cc_aes_xts_steal(struct cc_err *e)
{
	CC_FAIL(e, "aes_unavailable", -ENOTSUP, 0);
}

#endif /* CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI */

/* ======================================================================
 * SM4 (hardware ALT only)
 * ====================================================================== */

#ifdef CC_HAVE_SM4

struct sm4_gcm_vec {
	const char *key, *iv, *aad, *pt, *ct, *tag;
	size_t ptlen, aadlen, taglen;
};

static const struct sm4_gcm_vec sm4_gcm_vecs[] = {
	{ MT_SM4GCM_RFC_KEY, MT_SM4GCM_RFC_IV, MT_SM4GCM_RFC_AAD,
	  MT_SM4GCM_RFC_PT, MT_SM4GCM_RFC_CT, MT_SM4GCM_RFC_TAG,
	  64, 20, MT_SM4GCM_RFC_TAGLEN },
	{ MT_SM4GCM_V1_KEY, MT_SM4GCM_V1_IV, MT_SM4GCM_V1_AAD,
	  MT_SM4GCM_V1_PT, MT_SM4GCM_V1_CT, MT_SM4GCM_V1_TAG,
	  MT_SM4GCM_V1_PTLEN, MT_SM4GCM_V1_AADLEN, MT_SM4GCM_V1_TAGLEN },
	{ MT_SM4GCM_V2_KEY, MT_SM4GCM_V2_IV, MT_SM4GCM_V2_AAD,
	  MT_SM4GCM_V2_PT, MT_SM4GCM_V2_CT, MT_SM4GCM_V2_TAG,
	  MT_SM4GCM_V2_PTLEN, MT_SM4GCM_V2_AADLEN, MT_SM4GCM_V2_TAGLEN },
	{ MT_SM4GCM_V3_KEY, MT_SM4GCM_V3_IV, MT_SM4GCM_V3_AAD,
	  MT_SM4GCM_V3_PT, MT_SM4GCM_V3_CT, MT_SM4GCM_V3_TAG,
	  MT_SM4GCM_V3_PTLEN, MT_SM4GCM_V3_AADLEN, MT_SM4GCM_V3_TAGLEN },
	{ MT_SM4GCM_V4_KEY, MT_SM4GCM_V4_IV, MT_SM4GCM_V4_AAD,
	  MT_SM4GCM_V4_PT, MT_SM4GCM_V4_CT, MT_SM4GCM_V4_TAG,
	  MT_SM4GCM_V4_PTLEN, MT_SM4GCM_V4_AADLEN, MT_SM4GCM_V4_TAGLEN },
};

static int sm4_gcm_kat_one(const struct sm4_gcm_vec *v, struct cc_err *e)
{
	mbedtls_sm4_gcm_context gcm;
	unsigned char key[16], iv[12], aad[32], pt[64], exp[64], exp_tag[16];
	unsigned char out[64], back[64], tag[16];
	int ret;

	if (cc_unhexify(key, v->key) != 16 ||
	    cc_unhexify(iv, v->iv) != 12 ||
	    cc_unhexify(aad, v->aad) != (int)v->aadlen ||
	    cc_unhexify(pt, v->pt) != (int)v->ptlen ||
	    cc_unhexify(exp, v->ct) != (int)v->ptlen ||
	    cc_unhexify(exp_tag, v->tag) != (int)v->taglen) {
		CC_FAIL(e, "sm4_gcm_vector", -EINVAL, 0);
	}

	mbedtls_sm4_gcm_init(&gcm);
	if (mbedtls_sm4_gcm_setkey(&gcm, key) != 0) {
		mbedtls_sm4_gcm_free(&gcm);
		CC_FAIL(e, "sm4_gcm_setkey", -EIO, 0);
	}

	memset(out, 0, sizeof(out));
	memset(tag, 0, sizeof(tag));
	ret = mbedtls_sm4_gcm_crypt_and_tag(&gcm, MBEDTLS_SM4_GCM_ENCRYPT,
					    v->ptlen, iv, sizeof(iv),
					    v->aadlen ? aad : NULL, v->aadlen,
					    pt, out, v->taglen, tag);
	if (ret != 0) {
		mbedtls_sm4_gcm_free(&gcm);
		CC_FAIL(e, "sm4_gcm_enc", ret, 0);
	}
	if (chk_mem(out, exp, v->ptlen, e, "sm4_gcm_ct") != 0 ||
	    chk_mem(tag, exp_tag, v->taglen, e, "sm4_gcm_tag") != 0) {
		mbedtls_sm4_gcm_free(&gcm);
		return -1;
	}

	memset(back, 0, sizeof(back));
	ret = mbedtls_sm4_gcm_auth_decrypt(&gcm, v->ptlen, iv, sizeof(iv),
					   v->aadlen ? aad : NULL, v->aadlen,
					   exp_tag, v->taglen, exp, back);
	mbedtls_sm4_gcm_free(&gcm);
	if (ret != 0) {
		CC_FAIL(e, "sm4_gcm_dec", ret, 0);
	}
	if (chk_mem(back, pt, v->ptlen, e, "sm4_gcm_dec_cmp") != 0) {
		return -1;
	}

	/* Tampered tag must be rejected and the output zeroized. */
	mbedtls_sm4_gcm_init(&gcm);
	(void)mbedtls_sm4_gcm_setkey(&gcm, key);
	memset(back, 0xA5, sizeof(back));
	tag[0] ^= 0x01;
	ret = mbedtls_sm4_gcm_auth_decrypt(&gcm, v->ptlen, iv, sizeof(iv),
					   v->aadlen ? aad : NULL, v->aadlen,
					   tag, v->taglen, exp, back);
	mbedtls_sm4_gcm_free(&gcm);
	if (ret == 0) {
		CC_FAIL(e, "sm4_gcm_reject", -EIO, 0);
	}
	for (size_t i = 0; i < v->ptlen; i++) {
		if (back[i] != 0) {
			CC_FAIL(e, "sm4_gcm_zeroize", -EIO, (int)i);
		}
	}
	return 0;
}

int cc_sm4_vec_count(int alg)
{
	if (alg == CC_SM4_GCM) {
		return (int)ARRAY_SIZE(sm4_gcm_vecs);
	}
	return (alg == CC_SM4_ECB || alg == CC_SM4_CTR) ? 1 : 0;
}

int cc_sm4_kat(int alg, int vec_idx, struct cc_err *e)
{
	if (alg == CC_SM4_ECB) {
		mbedtls_sm4_context sm4;
		unsigned char key[16] __attribute__((aligned(4)));
		unsigned char pt[32] __attribute__((aligned(4)));
		unsigned char enc[32] __attribute__((aligned(4)));
		unsigned char dec[32] __attribute__((aligned(4)));
		unsigned char exp[32];
		int ret;

		if (cc_unhexify(key, MT_SM4_KEY) != 16 ||
		    cc_unhexify(pt, MT_SM4_PT) != 32 ||
		    cc_unhexify(exp, MT_SM4_ECB_CT) != 32) {
			CC_FAIL(e, "sm4_ecb_vector", -EINVAL, 0);
		}
		mbedtls_sm4_init(&sm4);
		ret = mbedtls_sm4_setkey_enc(&sm4, key);
		if (ret == 0) {
			ret = mbedtls_sm4_crypt_ecb(&sm4, MBEDTLS_SM4_ENCRYPT,
						    32, pt, enc);
		}
		if (ret != 0) {
			mbedtls_sm4_free(&sm4);
			CC_FAIL(e, "sm4_ecb_enc", ret, 0);
		}
		if (chk_mem(enc, exp, 32, e, "sm4_ecb_kat") != 0) {
			mbedtls_sm4_free(&sm4);
			return -1;
		}
		ret = mbedtls_sm4_crypt_ecb(&sm4, MBEDTLS_SM4_DECRYPT,
					    32, enc, dec);
		mbedtls_sm4_free(&sm4);
		if (ret != 0) {
			CC_FAIL(e, "sm4_ecb_dec", ret, 0);
		}
		if (chk_mem(dec, pt, 32, e, "sm4_ecb_dec_cmp") != 0) {
			return -1;
		}
		return 0;
	}

	if (alg == CC_SM4_CTR) {
		mbedtls_sm4_context sm4;
		unsigned char key[16] __attribute__((aligned(4)));
		unsigned char iv[16] __attribute__((aligned(4)));
		unsigned char nonce[16] __attribute__((aligned(4)));
		unsigned char sb[16] __attribute__((aligned(4)));
		unsigned char pt[32] __attribute__((aligned(4)));
		unsigned char enc[32] __attribute__((aligned(4)));
		unsigned char dec[32] __attribute__((aligned(4)));
		unsigned char exp[32];
		size_t off;
		int ret;

		if (cc_unhexify(key, MT_SM4CTR_KEY) != 16 ||
		    cc_unhexify(iv, MT_SM4CTR_IV) != 16 ||
		    cc_unhexify(pt, MT_SM4CTR_PT) != 32 ||
		    cc_unhexify(exp, MT_SM4CTR_CT) != 32) {
			CC_FAIL(e, "sm4_ctr_vector", -EINVAL, 0);
		}
		mbedtls_sm4_init(&sm4);
		ret = mbedtls_sm4_setkey_enc(&sm4, key);
		if (ret == 0) {
			memcpy(nonce, iv, sizeof(nonce));
			memset(sb, 0, sizeof(sb));
			off = 0;
			ret = mbedtls_sm4_crypt_ctr(&sm4, sizeof(pt), &off,
						    nonce, sb, pt, enc);
		}
		if (ret != 0) {
			mbedtls_sm4_free(&sm4);
			CC_FAIL(e, "sm4_ctr_enc", ret, 0);
		}
		if (chk_mem(enc, exp, sizeof(pt), e, "sm4_ctr_kat") != 0) {
			mbedtls_sm4_free(&sm4);
			return -1;
		}
		memcpy(nonce, iv, sizeof(nonce));
		memset(sb, 0, sizeof(sb));
		off = 0;
		ret = mbedtls_sm4_crypt_ctr(&sm4, sizeof(enc), &off, nonce, sb,
					    enc, dec);
		mbedtls_sm4_free(&sm4);
		if (ret != 0) {
			CC_FAIL(e, "sm4_ctr_dec", ret, 0);
		}
		if (chk_mem(dec, pt, sizeof(pt), e, "sm4_ctr_dec_cmp") != 0) {
			return -1;
		}
		return 0;
	}

	if (alg == CC_SM4_GCM) {
		if (vec_idx < 0 || (size_t)vec_idx >= ARRAY_SIZE(sm4_gcm_vecs)) {
			CC_FAIL(e, "sm4_gcm_idx", -EINVAL, vec_idx);
		}
		return sm4_gcm_kat_one(&sm4_gcm_vecs[vec_idx], e);
	}

	CC_FAIL(e, "sm4_bad_alg", -EINVAL, alg);
}

int cc_sm4_random(int alg, uint32_t *rng, struct cc_err *e)
{
	if (alg == CC_SM4_ECB) {
		mbedtls_sm4_context sm4;
		unsigned char key[16] __attribute__((aligned(4)));
		unsigned char pt[64] __attribute__((aligned(4)));
		unsigned char enc[64] __attribute__((aligned(4)));
		unsigned char dec[64] __attribute__((aligned(4)));
		size_t len = 16U * (1U + cc_rand_below(rng, 4));
		int ret;

		cc_rand_bytes(rng, key, sizeof(key));
		cc_rand_bytes(rng, pt, len);
		mbedtls_sm4_init(&sm4);
		ret = mbedtls_sm4_setkey_enc(&sm4, key);
		if (ret == 0) {
			ret = mbedtls_sm4_crypt_ecb(&sm4, MBEDTLS_SM4_ENCRYPT,
						    len, pt, enc);
		}
		if (ret == 0) {
			ret = mbedtls_sm4_crypt_ecb(&sm4, MBEDTLS_SM4_DECRYPT,
						    len, enc, dec);
		}
		mbedtls_sm4_free(&sm4);
		if (ret != 0) {
			CC_FAIL(e, "sm4_rand_ecb", ret, (int)len);
		}
		if (chk_mem(dec, pt, len, e, "sm4_rand_ecb_cmp") != 0) {
			return -1;
		}
		return 0;
	}

	if (alg == CC_SM4_CTR) {
		mbedtls_sm4_context sm4;
		unsigned char key[16] __attribute__((aligned(4)));
		unsigned char iv[16] __attribute__((aligned(4)));
		unsigned char nonce[16] __attribute__((aligned(4)));
		unsigned char sb[16] __attribute__((aligned(4)));
		unsigned char pt[80] __attribute__((aligned(4)));
		unsigned char enc[80] __attribute__((aligned(4)));
		unsigned char dec[80] __attribute__((aligned(4)));
		size_t len = 1U + cc_rand_below(rng, 80);
		size_t off;
		int ret;

		cc_rand_bytes(rng, key, sizeof(key));
		cc_rand_bytes(rng, iv, sizeof(iv));
		cc_rand_bytes(rng, pt, len);
		mbedtls_sm4_init(&sm4);
		ret = mbedtls_sm4_setkey_enc(&sm4, key);
		if (ret == 0) {
			memcpy(nonce, iv, sizeof(nonce));
			memset(sb, 0, sizeof(sb));
			off = 0;
			ret = mbedtls_sm4_crypt_ctr(&sm4, len, &off, nonce, sb,
						    pt, enc);
		}
		if (ret == 0) {
			memcpy(nonce, iv, sizeof(nonce));
			memset(sb, 0, sizeof(sb));
			off = 0;
			ret = mbedtls_sm4_crypt_ctr(&sm4, len, &off, nonce, sb,
						    enc, dec);
		}
		mbedtls_sm4_free(&sm4);
		if (ret != 0) {
			CC_FAIL(e, "sm4_rand_ctr", ret, (int)len);
		}
		if (chk_mem(dec, pt, len, e, "sm4_rand_ctr_cmp") != 0) {
			return -1;
		}
		return 0;
	}

	if (alg == CC_SM4_GCM) {
		mbedtls_sm4_gcm_context gcm;
		unsigned char key[16], iv[12], aad[32];
		unsigned char pt[80], ct[80], dec[80], tag[16];
		size_t len = cc_rand_below(rng, 81);
		size_t aad_len = cc_rand_below(rng, 33);
		int ret;

		cc_rand_bytes(rng, key, sizeof(key));
		cc_rand_bytes(rng, iv, sizeof(iv));
		cc_rand_bytes(rng, aad, aad_len);
		cc_rand_bytes(rng, pt, len);
		mbedtls_sm4_gcm_init(&gcm);
		ret = mbedtls_sm4_gcm_setkey(&gcm, key);
		if (ret == 0) {
			ret = mbedtls_sm4_gcm_crypt_and_tag(
				&gcm, MBEDTLS_SM4_GCM_ENCRYPT, len,
				iv, sizeof(iv), aad_len ? aad : NULL, aad_len,
				pt, ct, sizeof(tag), tag);
		}
		if (ret == 0) {
			ret = mbedtls_sm4_gcm_auth_decrypt(
				&gcm, len, iv, sizeof(iv),
				aad_len ? aad : NULL, aad_len,
				tag, sizeof(tag), ct, dec);
		}
		mbedtls_sm4_gcm_free(&gcm);
		if (ret != 0) {
			CC_FAIL(e, "sm4_rand_gcm", ret, (int)len);
		}
		if (chk_mem(dec, pt, len, e, "sm4_rand_gcm_cmp") != 0) {
			return -1;
		}
		return 0;
	}

	CC_FAIL(e, "sm4_rand_bad_alg", -EINVAL, alg);
}

#else /* !CC_HAVE_SM4 */

int cc_sm4_vec_count(int alg)
{
	ARG_UNUSED(alg);
	return 0;
}

int cc_sm4_kat(int alg, int vec_idx, struct cc_err *e)
{
	ARG_UNUSED(alg);
	ARG_UNUSED(vec_idx);
	CC_FAIL(e, "sm4_unavailable", -ENOTSUP, 0);
}

int cc_sm4_random(int alg, uint32_t *rng, struct cc_err *e)
{
	ARG_UNUSED(alg);
	ARG_UNUSED(rng);
	CC_FAIL(e, "sm4_unavailable", -ENOTSUP, 0);
}

#endif /* CC_HAVE_SM4 */

/* ======================================================================
 * ECC / OTBN
 * ====================================================================== */

#if defined(CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT)
#define CC_HAVE_ECDSA_ALT 1
#endif

#ifdef CC_HAVE_ECDSA_ALT
static const char *const curve_names[CC_CURVE_COUNT] = {
	"p256", "p384", "sm2"
};

static mbedtls_ecp_group_id curve_gid(int curve)
{
	switch (curve) {
	case CC_CURVE_P256:
		return MBEDTLS_ECP_DP_SECP256R1;
	case CC_CURVE_P384:
		return MBEDTLS_ECP_DP_SECP384R1;
	default:
		return MBEDTLS_ECP_DP_SM2;
	}
}

static int curve_available(int curve)
{
	if (curve < 0 || curve >= CC_CURVE_COUNT) {
		return 0;
	}
#if !defined(CONFIG_MBEDTLS_ECP_DP_SM2_ENABLED)
	if (curve == CC_CURVE_SM2) {
		return 0;
	}
#endif
	return 1;
}

static const struct alt_vec *find_main_vec(const char *curve, uint32_t scheme)
{
	for (size_t i = 0; i < ALT_VEC_COUNT; i++) {
		const struct alt_vec *v = &alt_vecs[i];

		if (strcmp(v->curve, curve) != 0 || v->scheme != scheme) {
			continue;
		}
		if (strstr(v->name, "main") == NULL) {
			continue;
		}
		if (v->blen != v->len) {
			continue;
		}
		return v;
	}
	return NULL;
}

static int ecdsa_kat_one(int curve, struct cc_err *e)
{
	const struct alt_vec *v;
	mbedtls_ecp_group grp;
	mbedtls_ecp_point Q;
	mbedtls_mpi d, r, s;
	uint8_t rb[48], sb[48];
	struct cc_fixed_rng krng;
	int ret;
	uint32_t scheme = (curve == CC_CURVE_SM2) ? 1U : 0U;

	v = find_main_vec(curve_names[curve], scheme);
	if (v == NULL) {
		CC_FAIL(e, "ecdsa_vector_missing", -ENOENT, curve);
	}
	krng.data = v->k;
	krng.len = v->len;

	mbedtls_ecp_group_init(&grp);
	mbedtls_ecp_point_init(&Q);
	mbedtls_mpi_init(&d);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);

	ret = mbedtls_ecp_group_load(&grp, curve_gid(curve));
	if (ret == 0) {
		ret = mbedtls_mpi_read_binary(&Q.X, v->qx, v->len);
	}
	if (ret == 0) {
		ret = mbedtls_mpi_read_binary(&Q.Y, v->qy, v->len);
	}
	if (ret == 0) {
		ret = mbedtls_mpi_lset(&Q.Z, 1);
	}
	if (ret == 0) {
		ret = mbedtls_mpi_read_binary(&d, v->d, v->len);
	}
	if (ret != 0) {
		goto out_fail_ret;
	}

	ret = mbedtls_ecdsa_sign(&grp, &r, &s, &d, v->buf, v->blen,
				 cc_rng_fixed, &krng);
	if (ret != 0) {
		goto out_fail_ret;
	}
	ret = mbedtls_mpi_write_binary(&r, rb, v->len);
	if (ret == 0) {
		ret = mbedtls_mpi_write_binary(&s, sb, v->len);
	}
	if (ret != 0) {
		goto out_fail_ret;
	}
	if (cc_mem_diff(rb, v->r, v->len) >= 0) {
		e->stage = "ecdsa_sign_r";
		e->detail = curve;
		goto out_fail;
	}
	if (cc_mem_diff(sb, v->s, v->len) >= 0) {
		e->stage = "ecdsa_sign_s";
		e->detail = curve;
		goto out_fail;
	}

	ret = mbedtls_ecdsa_verify(&grp, v->buf, v->blen, &Q, &r, &s);
	if (ret != 0) {
		goto out_fail_ret;
	}

	mbedtls_ecp_group_free(&grp);
	mbedtls_ecp_point_free(&Q);
	mbedtls_mpi_free(&d);
	mbedtls_mpi_free(&r);
	mbedtls_mpi_free(&s);
	return 0;

out_fail_ret:
	e->stage = "ecdsa_sign_verify";
	e->detail = ret;
out_fail:
	mbedtls_ecp_group_free(&grp);
	mbedtls_ecp_point_free(&Q);
	mbedtls_mpi_free(&d);
	mbedtls_mpi_free(&r);
	mbedtls_mpi_free(&s);
	return -1;
}

int cc_ecdsa_kat(int curve, struct cc_err *e)
{
	if (!curve_available(curve)) {
		CC_FAIL(e, "ecdsa_bad_curve", -EINVAL, curve);
	}
	return ecdsa_kat_one(curve, e);
}

int cc_ec_keygen(int curve, struct cc_err *e)
{
	mbedtls_ecp_group grp;
	mbedtls_ecp_point Q;
	mbedtls_mpi d, r, s;
	uint8_t hash[32];
	int ret;

	if (!curve_available(curve)) {
		CC_FAIL(e, "ec_keygen_bad_curve", -EINVAL, curve);
	}
	memset(hash, 0x3c, sizeof(hash));
	mbedtls_ecp_group_init(&grp);
	mbedtls_ecp_point_init(&Q);
	mbedtls_mpi_init(&d);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);

	ret = mbedtls_ecp_group_load(&grp, curve_gid(curve));
	if (ret == 0) {
		ret = mbedtls_ecp_gen_keypair(&grp, &d, &Q, cc_rng_trng, NULL);
	}
	if (ret != 0) {
		e->stage = "ec_keygen_gen";
		e->detail = ret;
		goto out;
	}
	ret = mbedtls_ecdsa_sign(&grp, &r, &s, &d, hash, sizeof(hash),
				 cc_rng_fixed, NULL);
	if (ret != 0) {
		e->stage = "ec_keygen_sign";
		e->detail = ret;
		goto out;
	}
	ret = mbedtls_ecdsa_verify(&grp, hash, sizeof(hash), &Q, &r, &s);
	if (ret != 0) {
		e->stage = "ec_keygen_verify";
		e->detail = ret;
	}
out:
	mbedtls_ecp_group_free(&grp);
	mbedtls_ecp_point_free(&Q);
	mbedtls_mpi_free(&d);
	mbedtls_mpi_free(&r);
	mbedtls_mpi_free(&s);
	return ret == 0 ? 0 : -1;
}
#else
int cc_ecdsa_kat(int curve, struct cc_err *e)
{
	ARG_UNUSED(curve);
	CC_FAIL(e, "ecdsa_alt_unavailable", -ENOTSUP, 0);
}

int cc_ec_keygen(int curve, struct cc_err *e)
{
	ARG_UNUSED(curve);
	CC_FAIL(e, "ecdsa_alt_unavailable", -ENOTSUP, 0);
}
#endif /* CC_HAVE_ECDSA_ALT */

#ifdef CC_HAVE_OTBN
struct cc_pointops_vec {
	enum ls_otbn_pointops_curve curve;
	const char *name;
	size_t n;
	const uint8_t *k;
	const uint8_t *px, *py;
	const uint8_t *gx, *gy;
	const uint8_t *bm_x, *bm_y;
	const uint8_t *sm_x, *sm_y;
	const uint8_t *pa_x, *pa_y;
};

static const struct cc_pointops_vec pointops_vecs[3] = {
	{
		.curve = LS_OTBN_POINTOPS_CURVE_P256,
		.name = "P-256", .n = 32,
		.k = p256_k, .px = p256_px, .py = p256_py,
		.gx = p256_gx, .gy = p256_gy,
		.bm_x = p256_bm_x, .bm_y = p256_bm_y,
		.sm_x = p256_sm_x, .sm_y = p256_sm_y,
		.pa_x = p256_pa_x, .pa_y = p256_pa_y,
	},
	{
		.curve = LS_OTBN_POINTOPS_CURVE_P384,
		.name = "P-384", .n = 48,
		.k = p384_k, .px = p384_px, .py = p384_py,
		.gx = p384_gx, .gy = p384_gy,
		.bm_x = p384_bm_x, .bm_y = p384_bm_y,
		.sm_x = p384_sm_x, .sm_y = p384_sm_y,
		.pa_x = p384_pa_x, .pa_y = p384_pa_y,
	},
	{
		.curve = LS_OTBN_POINTOPS_CURVE_P521,
		.name = "P-521", .n = 66,
		.k = p521_k, .px = p521_px, .py = p521_py,
		.gx = p521_gx, .gy = p521_gy,
		.bm_x = p521_bm_x, .bm_y = p521_bm_y,
		.sm_x = p521_sm_x, .sm_y = p521_sm_y,
		.pa_x = p521_pa_x, .pa_y = p521_pa_y,
	},
};

int cc_pointops(int op, int curve, struct cc_err *e)
{
	const struct cc_pointops_vec *v;
	uint8_t rx[66], ry[66];
	const uint8_t *ex, *ey;
	const char *opname = "pointops";
	int ret;

	if (curve < 0 || curve >= 3) {
		CC_FAIL(e, "pointops_curve", -EINVAL, curve);
	}
	v = &pointops_vecs[curve];

	switch (op) {
	case CC_PO_BASE:
		opname = "pointops_base_mult";
		ret = ls_otbn_pointops_base_mult(v->curve, v->k, rx, ry);
		ex = v->bm_x;
		ey = v->bm_y;
		break;
	case CC_PO_SCALAR:
		opname = "pointops_scalar_mult";
		ret = ls_otbn_pointops_scalar_mult(v->curve, v->k, v->px, v->py,
						   rx, ry);
		ex = v->sm_x;
		ey = v->sm_y;
		break;
	case CC_PO_ADD:
		opname = "pointops_point_add";
		ret = ls_otbn_pointops_point_add(v->curve, v->gx, v->gy,
						 v->px, v->py, rx, ry);
		ex = v->pa_x;
		ey = v->pa_y;
		break;
	default:
		CC_FAIL(e, "pointops_bad_op", -EINVAL, op);
	}
	if (ret != 0) {
		CC_FAIL(e, opname, ret, curve);
	}
	if (cc_mem_diff(rx, ex, v->n) >= 0) {
		CC_FAIL(e, opname, -1, curve * 2);
	}
	if (cc_mem_diff(ry, ey, v->n) >= 0) {
		CC_FAIL(e, opname, -1, curve * 2 + 1);
	}
	return 0;
}

static const struct alt_vec *scheme_vec_at(int idx)
{
	int n = 0;

	for (size_t i = 0; i < ALT_VEC_COUNT; i++) {
		const struct alt_vec *v = &alt_vecs[i];

		if (v->blen != v->len || strstr(v->name, "main") == NULL) {
			continue;
		}
		if (n == idx) {
			return v;
		}
		n++;
	}
	return NULL;
}

int cc_scheme_count(void)
{
	int n = 0;

	while (scheme_vec_at(n) != NULL) {
		n++;
	}
	return n;
}

static int scheme_curve(const char *name)
{
	if (strcmp(name, "p256") == 0) {
		return LS_OTBN_POINTOPS_CURVE_P256;
	}
	if (strcmp(name, "p384") == 0) {
		return LS_OTBN_POINTOPS_CURVE_P384;
	}
	return LS_OTBN_POINTOPS_CURVE_SM2;
}

int cc_scheme_kat(int idx, struct cc_err *e)
{
	const struct alt_vec *v = scheme_vec_at(idx);
	enum ls_otbn_ecc_scheme scheme;
	enum ls_otbn_pointops_curve curve;
	enum ls_otbn_ecc_hash hash;
	uint8_t r[48], s[48], et[48];
	bool valid;
	int rc;

	if (v == NULL) {
		CC_FAIL(e, "scheme_idx", -EINVAL, idx);
	}
	curve = (enum ls_otbn_pointops_curve)scheme_curve(v->curve);
	scheme = (enum ls_otbn_ecc_scheme)v->scheme;
	hash = (v->len == 48) ? LS_OTBN_ECC_HASH_SHA384 :
			       LS_OTBN_ECC_HASH_SHA256;

	rc = ls_otbn_ecc_scheme_sign_ex(curve, scheme, hash,
					v->d, v->buf, v->k, v->len, r, s);
	if (rc != 0) {
		CC_FAIL(e, "scheme_sign", rc, idx);
	}
	if (cc_mem_diff(r, v->r, v->len) >= 0) {
		CC_FAIL(e, "scheme_sign_r", -1, idx);
	}
	if (cc_mem_diff(s, v->s, v->len) >= 0) {
		CC_FAIL(e, "scheme_sign_s", -1, idx);
	}

	valid = false;
	rc = ls_otbn_ecc_scheme_verify_ex(curve, scheme, hash,
					  v->qx, v->qy, v->buf, r, s,
					  v->len, &valid);
	if (rc != 0 || !valid) {
		CC_FAIL(e, "scheme_verify", rc != 0 ? rc : -EIO, idx);
	}

	memcpy(et, v->buf, v->len);
	et[v->len - 1] ^= 1U;
	valid = true;
	rc = ls_otbn_ecc_scheme_verify_ex(curve, scheme, hash,
					  v->qx, v->qy, et, r, s,
					  v->len, &valid);
	if (rc != 0 || valid) {
		CC_FAIL(e, "scheme_tamper", rc != 0 ? rc : -EIO, idx);
	}
	return 0;
}
#else /* !CC_HAVE_OTBN */
int cc_pointops(int op, int curve, struct cc_err *e)
{
	ARG_UNUSED(op);
	ARG_UNUSED(curve);
	CC_FAIL(e, "otbn_unavailable", -ENOTSUP, 0);
}

int cc_scheme_count(void)
{
	return 0;
}

int cc_scheme_kat(int idx, struct cc_err *e)
{
	ARG_UNUSED(idx);
	CC_FAIL(e, "otbn_unavailable", -ENOTSUP, 0);
}
#endif /* CC_HAVE_OTBN */

/* ======================================================================
 * RSA (modexp only: no key generation)
 * ====================================================================== */

#if defined(CONFIG_MBEDTLS_RSA_LINKEDSEMI_OTBN_ALT)

static const unsigned char cc_rsa_msg[] = "hello rsa otbn test";

static int rsa_load_key(int bits, mbedtls_rsa_context *rsa)
{
	const unsigned char *n, *d, *e, *p, *q;
	size_t nl, dl, el, pl, ql;
	int ret;

	if (bits == 0) {
		n = rsa2048_n; nl = sizeof(rsa2048_n);
		d = rsa2048_d; dl = sizeof(rsa2048_d);
		e = rsa2048_e; el = sizeof(rsa2048_e);
		p = rsa2048_p; pl = sizeof(rsa2048_p);
		q = rsa2048_q; ql = sizeof(rsa2048_q);
	} else if (bits == 1) {
		n = rsa3072_n; nl = sizeof(rsa3072_n);
		d = rsa3072_d; dl = sizeof(rsa3072_d);
		e = rsa3072_e; el = sizeof(rsa3072_e);
		p = rsa3072_p; pl = sizeof(rsa3072_p);
		q = rsa3072_q; ql = sizeof(rsa3072_q);
	} else if (bits == 2) {
		n = rsa4096_n; nl = sizeof(rsa4096_n);
		d = rsa4096_d; dl = sizeof(rsa4096_d);
		e = rsa4096_e; el = sizeof(rsa4096_e);
		p = rsa4096_p; pl = sizeof(rsa4096_p);
		q = rsa4096_q; ql = sizeof(rsa4096_q);
	} else {
		return -EINVAL;
	}

	mbedtls_rsa_init(rsa);
	ret = mbedtls_rsa_import_raw(rsa, n, nl, p, pl, q, ql, d, dl, e, el);
	if (ret == 0) {
		ret = mbedtls_rsa_complete(rsa);
	}
	return ret;
}

int cc_rsa_kat(int bits, int which, uint32_t *rng, struct cc_err *e)
{
	mbedtls_rsa_context rsa;
	const unsigned char *ct;
	const unsigned char *sig_exp;
	size_t keylen;
	uint8_t dec[512], sig[512], hash[32];
	size_t dec_len = 0;
	uint32_t lcg = (rng != NULL) ? (cc_rand(rng) | 1U) : 0x12345678U;
	const size_t msg_len = sizeof(cc_rsa_msg) - 1;
	int ret;

	if (bits == 0) {
		ct = rsa2048_ciphertext;
		sig_exp = rsa2048_signature;
		keylen = sizeof(rsa2048_n);
	} else if (bits == 1) {
		ct = rsa3072_ciphertext;
		sig_exp = rsa3072_signature;
		keylen = sizeof(rsa3072_n);
	} else if (bits == 2) {
		ct = rsa4096_ciphertext;
		sig_exp = rsa4096_signature;
		keylen = sizeof(rsa4096_n);
	} else {
		CC_FAIL(e, "rsa_bad_bits", -EINVAL, bits);
	}

	ret = rsa_load_key(bits, &rsa);
	if (ret != 0) {
		CC_FAIL(e, "rsa_load", ret, bits);
	}

	if (which == 0) {
		ret = mbedtls_rsa_pkcs1_decrypt(&rsa, cc_rng_lcg, &lcg,
						&dec_len, ct, dec,
						sizeof(dec));
		if (ret != 0) {
			mbedtls_rsa_free(&rsa);
			CC_FAIL(e, "rsa_dec", ret, bits);
		}
		if (dec_len != msg_len ||
		    cc_mem_diff(dec, cc_rsa_msg, msg_len) >= 0) {
			mbedtls_rsa_free(&rsa);
			CC_FAIL(e, "rsa_dec_cmp", -1, bits);
		}
		mbedtls_rsa_free(&rsa);
		return 0;
	}

	/* which == 1: sign golden check + verify. */
	{
		mbedtls_sha256_context sha;

		mbedtls_sha256_init(&sha);
		ret = mbedtls_sha256_starts(&sha, 0);
		if (ret == 0) {
			ret = mbedtls_sha256_update(&sha, cc_rsa_msg, msg_len);
		}
		if (ret == 0) {
			ret = mbedtls_sha256_finish(&sha, hash);
		}
		mbedtls_sha256_free(&sha);
		if (ret != 0) {
			mbedtls_rsa_free(&rsa);
			CC_FAIL(e, "rsa_sha256", ret, bits);
		}
	}

	ret = mbedtls_rsa_pkcs1_sign(&rsa, cc_rng_lcg, &lcg,
				     MBEDTLS_MD_SHA256, 32, hash, sig);
	if (ret != 0) {
		mbedtls_rsa_free(&rsa);
		CC_FAIL(e, "rsa_sign", ret, bits);
	}
	if (cc_mem_diff(sig, sig_exp, keylen) >= 0) {
		mbedtls_rsa_free(&rsa);
		CC_FAIL(e, "rsa_sign_kat", -1, bits);
	}
	ret = mbedtls_rsa_pkcs1_verify(&rsa, MBEDTLS_MD_SHA256, 32, hash, sig);
	mbedtls_rsa_free(&rsa);
	if (ret != 0) {
		CC_FAIL(e, "rsa_verify", ret, bits);
	}
	return 0;
}

int cc_rsa_roundtrip(int bits, uint32_t *rng, struct cc_err *e)
{
	mbedtls_rsa_context rsa;
	uint8_t in[512], mid[512], back[512];
	size_t keylen;
	uint32_t lcg = cc_rand(rng) | 1U;
	int ret;

	keylen = (bits == 0) ? 256U : (bits == 1) ? 384U : 512U;
	ret = rsa_load_key(bits, &rsa);
	if (ret != 0) {
		CC_FAIL(e, "rsa_rt_load", ret, bits);
	}
	cc_rand_bytes(rng, in, keylen);
	in[0] = 0x01; /* guaranteed smaller than any test modulus */

	ret = mbedtls_rsa_public(&rsa, in, mid);
	if (ret == 0) {
		ret = mbedtls_rsa_private(&rsa, cc_rng_lcg, &lcg, mid, back);
	}
	mbedtls_rsa_free(&rsa);
	if (ret != 0) {
		CC_FAIL(e, "rsa_rt_modexp", ret, bits);
	}
	if (cc_mem_diff(back, in, keylen) >= 0) {
		CC_FAIL(e, "rsa_rt_cmp", -1, bits);
	}
	return 0;
}
#else
int cc_rsa_kat(int bits, int which, uint32_t *rng, struct cc_err *e)
{
	ARG_UNUSED(bits);
	ARG_UNUSED(which);
	ARG_UNUSED(rng);
	CC_FAIL(e, "rsa_otbn_unavailable", -ENOTSUP, 0);
}

int cc_rsa_roundtrip(int bits, uint32_t *rng, struct cc_err *e)
{
	ARG_UNUSED(bits);
	ARG_UNUSED(rng);
	CC_FAIL(e, "rsa_otbn_unavailable", -ENOTSUP, 0);
}
#endif /* CONFIG_MBEDTLS_RSA_LINKEDSEMI_OTBN_ALT */

/* ======================================================================
 * Mixed multi-engine operation
 * ====================================================================== */

int cc_mixed_once(uint32_t *rng, struct cc_err *e)
{
	int ret;

	ret = cc_aes_random(cc_rand_below(rng, CC_AES_COUNT), rng, e);
	if (ret != 0) {
		return ret;
	}
#ifdef CC_HAVE_SM4
	ret = cc_sm4_random(cc_rand_below(rng, CC_SM4_COUNT), rng, e);
	if (ret != 0) {
		return ret;
	}
#endif
	ret = cc_hash_random(cc_rand_below(rng, CC_HASH_COUNT), rng, e);
	if (ret != 0) {
		return ret;
	}
	ret = cc_ecdsa_kat(cc_rand_below(rng, CC_CURVE_COUNT), e);
	if (ret != 0) {
		return ret;
	}
	ret = cc_pointops(cc_rand_below(rng, CC_PO_COUNT),
			  cc_rand_below(rng, 3), e);
	if (ret != 0) {
		return ret;
	}
#ifdef CC_HAVE_OTBN
	ret = cc_rsa_kat(0, cc_rand_below(rng, 2), rng, e);
	if (ret != 0) {
		return ret;
	}
#endif
	return 0;
}
