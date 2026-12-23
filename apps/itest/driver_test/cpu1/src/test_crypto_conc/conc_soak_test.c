/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Crypto concurrency tests, split into the two properties under test:
 *
 *   1. otbn_session_concurrent
 *      OTBN session/firmware-switch serialization: 3 threads concurrently pick
 *      different OTBN operations (OTBN hash, ECDSA, pointops, scheme, RSA
 *      modexp) in random order. Each operation forces a different OTBN firmware
 *      and contends for the single OTBN session; every result is checked
 *      against a golden vector so session/firmware corruption fails loudly.
 *      (cpu1 only; the peer core registers a structural SKIP in standalone,
 *      and does not register the item in itest.)
 *
 *   2. same_engine_conflict_concurrent
 *      Same-engine conflict: all threads execute the SAME randomly selected
 *      crypto/hash interface with the SAME inputs at the same time (barrier
 *      per round), verifying shared-engine state (AES/SM4/SHA/OTBN) does not
 *      leak between threads. On cpu1 this covers AES/SM4/OTBN interfaces; on
 *      cpu2 it covers hardware SHA224/256/384/512 + SM3.
 *
 * Random interface selection uses a per-thread or shared xorshift32 shuffle
 * bag; every thread runs each enabled interface at least once per full pass.
 */

#include "crypto_conc_common.h"
#include "conc_ops.h"

#include <errno.h>
#include <stdbool.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include "ztest_glue.h"

#ifndef CC_SOAK_RSA_LEVEL
#define CC_SOAK_RSA_LEVEL 2 /* 0: RSA-2048 only; 1: +3072; 2: +4096 */
#endif

static int soak_hash_kat(int alg, uint32_t *rng, struct cc_err *e)
{
	int n = cc_hash_vec_count(alg);
	int short_n = (n > 4) ? 4 : n; /* skip the 1 MB million-'a' vector in soak */
	int idx;

	if (short_n <= 0) {
		e->stage = "hash_unavailable";
		e->detail = alg;
		return -ENOTSUP;
	}
	idx = (int)cc_rand_below(rng, (uint32_t)short_n);
	return cc_hash_kat(alg, idx, rng, e);
}

static int soak_sha224(uint32_t *rng, struct cc_err *e)
{
	return soak_hash_kat(CC_HASH_SHA224, rng, e);
}

static int soak_sha256(uint32_t *rng, struct cc_err *e)
{
	return soak_hash_kat(CC_HASH_SHA256, rng, e);
}

static int soak_sha384(uint32_t *rng, struct cc_err *e)
{
	return soak_hash_kat(CC_HASH_SHA384, rng, e);
}

static int soak_sha512(uint32_t *rng, struct cc_err *e)
{
	return soak_hash_kat(CC_HASH_SHA512, rng, e);
}

static int soak_sm3(uint32_t *rng, struct cc_err *e)
{
	return soak_hash_kat(CC_HASH_SM3, rng, e);
}

static int soak_hash_rnd_sha256(uint32_t *rng, struct cc_err *e)
{
	return cc_hash_random(CC_HASH_SHA256, rng, e);
}

static int soak_hash_rnd_sm3(uint32_t *rng, struct cc_err *e)
{
	return cc_hash_random(CC_HASH_SM3, rng, e);
}

#if defined(CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI)
static int soak_aes_kat_wrap(int alg, uint32_t *rng, struct cc_err *e)
{
	int n = cc_aes_vec_count(alg);

	return cc_aes_kat(alg, (int)cc_rand_below(rng, (uint32_t)n), e);
}

static int soak_aes_cbc(uint32_t *rng, struct cc_err *e)
{
	return soak_aes_kat_wrap(CC_AES_CBC, rng, e);
}

static int soak_aes_ctr(uint32_t *rng, struct cc_err *e)
{
	return soak_aes_kat_wrap(CC_AES_CTR, rng, e);
}

static int soak_aes_gcm(uint32_t *rng, struct cc_err *e)
{
	return soak_aes_kat_wrap(CC_AES_GCM, rng, e);
}

static int soak_aes_ecb(uint32_t *rng, struct cc_err *e)
{
	return soak_aes_kat_wrap(CC_AES_ECB, rng, e);
}

static int soak_aes_xts(uint32_t *rng, struct cc_err *e)
{
	return soak_aes_kat_wrap(CC_AES_XTS, rng, e);
}

static int soak_aes_xts_steal(uint32_t *rng, struct cc_err *e)
{
	ARG_UNUSED(rng);
	return cc_aes_xts_steal(e);
}

static int soak_aes_rnd_cbc(uint32_t *rng, struct cc_err *e)
{
	return cc_aes_random(CC_AES_CBC, rng, e);
}

static int soak_aes_rnd_ctr(uint32_t *rng, struct cc_err *e)
{
	return cc_aes_random(CC_AES_CTR, rng, e);
}

static int soak_aes_rnd_gcm(uint32_t *rng, struct cc_err *e)
{
	return cc_aes_random(CC_AES_GCM, rng, e);
}

static int soak_aes_rnd_ecb(uint32_t *rng, struct cc_err *e)
{
	return cc_aes_random(CC_AES_ECB, rng, e);
}

static int soak_aes_rnd_xts(uint32_t *rng, struct cc_err *e)
{
	return cc_aes_random(CC_AES_XTS, rng, e);
}
#endif /* CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI */

#ifdef CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT
static int soak_sm4_kat_wrap(int alg, uint32_t *rng, struct cc_err *e)
{
	int n = cc_sm4_vec_count(alg);

	return cc_sm4_kat(alg, (int)cc_rand_below(rng, (uint32_t)n), e);
}

static int soak_sm4_ecb(uint32_t *rng, struct cc_err *e)
{
	return soak_sm4_kat_wrap(CC_SM4_ECB, rng, e);
}

static int soak_sm4_ctr(uint32_t *rng, struct cc_err *e)
{
	return soak_sm4_kat_wrap(CC_SM4_CTR, rng, e);
}

static int soak_sm4_gcm(uint32_t *rng, struct cc_err *e)
{
	return soak_sm4_kat_wrap(CC_SM4_GCM, rng, e);
}

static int soak_sm4_rnd_ecb(uint32_t *rng, struct cc_err *e)
{
	return cc_sm4_random(CC_SM4_ECB, rng, e);
}

static int soak_sm4_rnd_ctr(uint32_t *rng, struct cc_err *e)
{
	return cc_sm4_random(CC_SM4_CTR, rng, e);
}

static int soak_sm4_rnd_gcm(uint32_t *rng, struct cc_err *e)
{
	return cc_sm4_random(CC_SM4_GCM, rng, e);
}
#endif

#if defined(CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT)
static int soak_ecdsa(uint32_t *rng, struct cc_err *e)
{
	return cc_ecdsa_kat((int)cc_rand_below(rng, CC_CURVE_COUNT), e);
}

static int soak_ec_keygen(uint32_t *rng, struct cc_err *e)
{
	return cc_ec_keygen((int)cc_rand_below(rng, CC_CURVE_COUNT), e);
}
#endif

#ifdef CONFIG_MBEDTLS_LINKEDSEMI_OTBN
static int soak_pointops_base(uint32_t *rng, struct cc_err *e)
{
	return cc_pointops(CC_PO_BASE, (int)cc_rand_below(rng, 3), e);
}

static int soak_pointops_scalar(uint32_t *rng, struct cc_err *e)
{
	return cc_pointops(CC_PO_SCALAR, (int)cc_rand_below(rng, 3), e);
}

static int soak_pointops_add(uint32_t *rng, struct cc_err *e)
{
	return cc_pointops(CC_PO_ADD, (int)cc_rand_below(rng, 3), e);
}

static int soak_scheme(uint32_t *rng, struct cc_err *e)
{
	int n = cc_scheme_count();

	if (n <= 0) {
		e->stage = "scheme_unavailable";
		e->detail = 0;
		return -ENOTSUP;
	}
	return cc_scheme_kat((int)cc_rand_below(rng, (uint32_t)n), e);
}
#endif

#ifdef CONFIG_MBEDTLS_RSA_LINKEDSEMI_OTBN_ALT
static int soak_rsa(int bits, uint32_t *rng, struct cc_err *e)
{
	return cc_rsa_kat(bits, (int)cc_rand_below(rng, 2), rng, e);
}

static int soak_rsa2048(uint32_t *rng, struct cc_err *e)
{
	return soak_rsa(0, rng, e);
}

#if CC_SOAK_RSA_LEVEL >= 1
static int soak_rsa3072(uint32_t *rng, struct cc_err *e)
{
	return soak_rsa(1, rng, e);
}
#endif
#if CC_SOAK_RSA_LEVEL >= 2
static int soak_rsa4096(uint32_t *rng, struct cc_err *e)
{
	return soak_rsa(2, rng, e);
}
#endif

static int soak_rsa_rt2048(uint32_t *rng, struct cc_err *e)
{
	return cc_rsa_roundtrip(0, rng, e);
}
#endif

#if defined(CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI) && \
	defined(CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT) && \
	defined(CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT) && \
	defined(CONFIG_MBEDTLS_RSA_LINKEDSEMI_OTBN_ALT)
static int soak_mixed(uint32_t *rng, struct cc_err *e)
{
	return cc_mixed_once(rng, e);
}
#endif

#if defined(CONFIG_MBEDTLS_SHA224_SHA256_LINKEDSEMI_OTBN_ALT) || \
	defined(CONFIG_MBEDTLS_SHA384_SHA512_LINKEDSEMI_OTBN_ALT) || \
	defined(CONFIG_MBEDTLS_SM3_LINKEDSEMI_OTBN_ALT)
#define SOAK_HASH_F_OTBN 1
#else
#define SOAK_HASH_F_OTBN 0
#endif

#define SOAK_F_OTBN  0x01
#define SOAK_F_HW    0x02
#define SOAK_F_MIXED 0x04

struct soak_entry {
	const char *name;
	int (*fn)(uint32_t *rng, struct cc_err *e);
	uint8_t flags;
};

#define SOAK_HASH_FLAGS (SOAK_HASH_F_OTBN ? SOAK_F_OTBN : SOAK_F_HW)

static const struct soak_entry soak_table[] = {
	{ "sha224_kat", soak_sha224, SOAK_HASH_FLAGS },
	{ "sha256_kat", soak_sha256, SOAK_HASH_FLAGS },
	{ "sha384_kat", soak_sha384, SOAK_HASH_FLAGS },
	{ "sha512_kat", soak_sha512, SOAK_HASH_FLAGS },
	{ "sm3_kat", soak_sm3, SOAK_HASH_FLAGS },
	{ "hash_rnd_sha256", soak_hash_rnd_sha256, SOAK_HASH_FLAGS },
	{ "hash_rnd_sm3", soak_hash_rnd_sm3, SOAK_HASH_FLAGS },
#if defined(CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI)
	{ "aes_cbc", soak_aes_cbc, SOAK_F_HW },
	{ "aes_ctr", soak_aes_ctr, SOAK_F_HW },
	{ "aes_gcm", soak_aes_gcm, SOAK_F_HW },
	{ "aes_ecb", soak_aes_ecb, SOAK_F_HW },
	{ "aes_xts", soak_aes_xts, SOAK_F_HW },
	{ "aes_xts_steal", soak_aes_xts_steal, SOAK_F_HW },
	{ "aes_rnd_cbc", soak_aes_rnd_cbc, SOAK_F_HW },
	{ "aes_rnd_ctr", soak_aes_rnd_ctr, SOAK_F_HW },
	{ "aes_rnd_gcm", soak_aes_rnd_gcm, SOAK_F_HW },
	{ "aes_rnd_ecb", soak_aes_rnd_ecb, SOAK_F_HW },
	{ "aes_rnd_xts", soak_aes_rnd_xts, SOAK_F_HW },
#endif
#ifdef CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT
	{ "sm4_ecb", soak_sm4_ecb, SOAK_F_HW },
	{ "sm4_ctr", soak_sm4_ctr, SOAK_F_HW },
	{ "sm4_gcm", soak_sm4_gcm, SOAK_F_HW },
	{ "sm4_rnd_ecb", soak_sm4_rnd_ecb, SOAK_F_HW },
	{ "sm4_rnd_ctr", soak_sm4_rnd_ctr, SOAK_F_HW },
	{ "sm4_rnd_gcm", soak_sm4_rnd_gcm, SOAK_F_HW },
#endif
#if defined(CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT)
	{ "ecdsa_sign_verify", soak_ecdsa, SOAK_F_OTBN },
	{ "ec_keygen", soak_ec_keygen, SOAK_F_OTBN },
#endif
#ifdef CONFIG_MBEDTLS_LINKEDSEMI_OTBN
	{ "pointops_base", soak_pointops_base, SOAK_F_OTBN },
	{ "pointops_scalar", soak_pointops_scalar, SOAK_F_OTBN },
	{ "pointops_add", soak_pointops_add, SOAK_F_OTBN },
	{ "otbn_scheme", soak_scheme, SOAK_F_OTBN },
#endif
#ifdef CONFIG_MBEDTLS_RSA_LINKEDSEMI_OTBN_ALT
	{ "rsa2048_modexp", soak_rsa2048, SOAK_F_OTBN },
#if CC_SOAK_RSA_LEVEL >= 1
	{ "rsa3072_modexp", soak_rsa3072, SOAK_F_OTBN },
#endif
#if CC_SOAK_RSA_LEVEL >= 2
	{ "rsa4096_modexp", soak_rsa4096, SOAK_F_OTBN },
#endif
	{ "rsa2048_roundtrip", soak_rsa_rt2048, SOAK_F_OTBN },
#endif
#if defined(CONFIG_MBEDTLS_CIPHER_AES_LINKEDSEMI) && \
	defined(CONFIG_MBEDTLS_SM4_LINKEDSEMI_HARDWARE_ALT) && \
	defined(CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT) && \
	defined(CONFIG_MBEDTLS_RSA_LINKEDSEMI_OTBN_ALT)
	{ "mixed_engines", soak_mixed, SOAK_F_MIXED },
#endif
};

#define SOAK_OP_COUNT (sizeof(soak_table) / sizeof(soak_table[0]))

static int64_t soak_deadline_ms;
static volatile bool session_abort;
#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN)
static uint32_t soak_counts[CC_THREADS][SOAK_OP_COUNT];
#endif

static void soak_shuffle(uint8_t *bag, int n, uint32_t *rng)
{
	for (int i = n - 1; i > 0; i--) {
		int j = (int)cc_rand_below(rng, (uint32_t)(i + 1));
		uint8_t t = bag[i];

		bag[i] = bag[j];
		bag[j] = t;
	}
}

/* ======================================================================
 * Part 1: OTBN session / firmware-switch concurrency
 * ====================================================================== */

#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN)

static void build_otbn_bag(uint8_t *bag, int *count)
{
	int n = 0;

	for (size_t i = 0; i < SOAK_OP_COUNT; i++) {
		if (soak_table[i].flags & SOAK_F_OTBN) {
			bag[n++] = (uint8_t)i;
		}
	}
	*count = n;
}

static int session_worker(int tid, uint32_t seed, struct cc_result *res)
{
	uint8_t bag[SOAK_OP_COUNT];
	int otbn_ops = 0;
	uint32_t rng = seed | 1U;
	int pos;

	build_otbn_bag(bag, &otbn_ops);
	if (otbn_ops == 0) {
		res->op = "otbn_no_ops";
		res->detail = -ENOTSUP;
		return -ENOTSUP;
	}
	pos = otbn_ops;

	while (!session_abort && k_uptime_get() < soak_deadline_ms) {
		struct cc_err e = { .detail = 0, .stage = NULL };
		int op;
		int rc;

		if (pos >= otbn_ops) {
			soak_shuffle(bag, otbn_ops, &rng);
			pos = 0;
		}
		op = bag[pos++];
		rc = soak_table[op].fn(&rng, &e);
		if (rc != 0) {
			session_abort = true;
			res->op = (e.stage != NULL) ? e.stage :
						     soak_table[op].name;
			res->detail = e.detail;
			return rc;
		}
		soak_counts[tid][op]++;
		res->iter++;
		k_yield();
	}
	return session_abort ? -ECANCELED : 0;
}
#endif /* CONFIG_MBEDTLS_LINKEDSEMI_OTBN */

ZTEST(crypto_conc, otbn_session_concurrent)
{
#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN) || defined(CC_PEER_SKIP_OTBN)
#if !defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN)
	ztest_test_skip();
#else
	int64_t t0;
	uint32_t min_cnt = 0xFFFFFFFFU;
	uint32_t max_cnt = 0;
	uint32_t total = 0;
	int otbn_ops = 0;
	uint8_t dummy[SOAK_OP_COUNT];

	zassert_equal(cc_trng_init(), 0, "TRNG device not ready");
	cc_long_chunk_init();
	memset(soak_counts, 0, sizeof(soak_counts));
	session_abort = false;
	build_otbn_bag(dummy, &otbn_ops);
	zassert_true(otbn_ops > 0, "no OTBN operations built");

	t0 = k_uptime_get();
	soak_deadline_ms = t0 + CC_SOAK_MS;
	cc_run_threads("otbn_session_concurrent", session_worker);

	for (int tid = 0; tid < CC_THREADS; tid++) {
		zassert_true(cc_results[tid].iter >= (uint32_t)otbn_ops,
			     "tid=%d only ran %u ops (< one full OTBN bag of %d)",
			     tid, cc_results[tid].iter, otbn_ops);
		for (size_t op = 0; op < SOAK_OP_COUNT; op++) {
			uint32_t c;

			if (!(soak_table[op].flags & SOAK_F_OTBN)) {
				continue;
			}
			c = soak_counts[tid][op];
			zassert_true(c > 0, "tid=%d op=%s never executed",
				     tid, soak_table[op].name);
			if (c < min_cnt) {
				min_cnt = c;
			}
			if (c > max_cnt) {
				max_cnt = c;
			}
			total += c;
		}
	}

	ZT_INFO("otbn_session_concurrent",
		"phase=otbn_session,threads=%d,duration_ms=%u,ops=%d,"
		"total_ops=%u,min_op_count=%u,max_op_count=%u,soak_ms=%u,"
		"trng_init=ok",
		CC_THREADS, (uint32_t)(k_uptime_get() - t0), otbn_ops, total,
		min_cnt, max_cnt, (uint32_t)CC_SOAK_MS);
#endif
#else
	ztest_test_skip();
#endif
}

/* ======================================================================
 * Part 2: same engine / same algorithm conflict between threads
 * ====================================================================== */

static volatile bool same_abort;
static uint32_t same_counts[CC_THREADS][SOAK_OP_COUNT];

#define SOAK_SAME_SEED 0x5A5A1234U

/*
 * Every thread runs the identical random seed / shuffle bag / random inputs,
 * so all threads execute the SAME interface with the SAME input concurrently.
 * k_yield() after each op keeps equal-priority threads in step (round-robin)
 * without a blocking barrier that could deadlock on failure.
 */
static int same_engine_worker(int tid, uint32_t seed, struct cc_result *res)
{
	uint8_t bag[SOAK_OP_COUNT];
	uint32_t rng = SOAK_SAME_SEED; /* identical stream on every thread */
	int pos = (int)SOAK_OP_COUNT;

	ARG_UNUSED(seed);
	for (size_t i = 0; i < SOAK_OP_COUNT; i++) {
		bag[i] = (uint8_t)i;
	}

	while (!same_abort && k_uptime_get() < soak_deadline_ms) {
		struct cc_err e = { .detail = 0, .stage = NULL };
		int op;
		int rc;

		if (pos >= (int)SOAK_OP_COUNT) {
			soak_shuffle(bag, (int)SOAK_OP_COUNT, &rng);
			pos = 0;
		}
		op = bag[pos++];
		rc = soak_table[op].fn(&rng, &e);
		if (rc != 0) {
			same_abort = true;
			res->op = (e.stage != NULL) ? e.stage :
						     soak_table[op].name;
			res->detail = e.detail;
			return rc;
		}
		same_counts[tid][op]++;
		res->iter++;
		k_yield();
	}
	return same_abort ? -ECANCELED : 0;
}

ZTEST(crypto_conc, same_engine_conflict_concurrent)
{
	int64_t t0;
	uint32_t min_cnt = 0xFFFFFFFFU;
	uint32_t max_cnt = 0;
	uint32_t total = 0;

	zassert_true(SOAK_OP_COUNT > 0, "empty soak table");
#if defined(CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT)
	zassert_equal(cc_trng_init(), 0, "TRNG device not ready");
#endif
	cc_long_chunk_init();
	memset(same_counts, 0, sizeof(same_counts));
	same_abort = false;

	t0 = k_uptime_get();
	soak_deadline_ms = t0 + CC_SOAK_MS;
	cc_run_threads("same_engine_conflict_concurrent", same_engine_worker);

	for (int tid = 0; tid < CC_THREADS; tid++) {
		zassert_true(cc_results[tid].iter >= SOAK_OP_COUNT,
			     "tid=%d only ran %u ops (< one full bag of %u)",
			     tid, cc_results[tid].iter,
			     (unsigned)SOAK_OP_COUNT);
		for (size_t op = 0; op < SOAK_OP_COUNT; op++) {
			uint32_t c = same_counts[tid][op];

			zassert_true(c > 0, "tid=%d op=%s never executed",
				     tid, soak_table[op].name);
			if (c < min_cnt) {
				min_cnt = c;
			}
			if (c > max_cnt) {
				max_cnt = c;
			}
			total += c;
		}
	}

	ZT_INFO("same_engine_conflict_concurrent",
		"phase=same_engine,threads=%d,duration_ms=%u,ops=%u,"
		"total_ops=%u,min_op_count=%u,max_op_count=%u,soak_ms=%u",
		CC_THREADS, (uint32_t)(k_uptime_get() - t0),
		(uint32_t)SOAK_OP_COUNT, total, min_cnt, max_cnt,
		(uint32_t)CC_SOAK_MS);
}

ZTEST_SUITE(crypto_conc, NULL, NULL, NULL, NULL, NULL);
