/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * OTBN crypto throughput on cpu1 (Zephyr/mbedtls interface only).
 *
 * SHA256/SHA512/SM3 use the mbedtls OTBN alternatives; RSA modexp uses the
 * mbedtls-ls OTBN backend.  Each hash is measured at 1/4/16/32 KB, aligned
 * and unaligned, and the unaligned digest is compared with the aligned one so
 * a fast-but-wrong path cannot pass as throughput.  Rates are informational;
 * the zasserts below keep the functional contract.
 *
 * cpu1 runs these because the OTBN accelerator (and the TRNG it depends on)
 * belongs to this core in the 2os split.
 */
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <string.h>

#include "mbedtls/sha256.h"
#include "mbedtls/sha512.h"
#include "mbedtls/sm3_alt.h"
#include "mbedtls_otbn_rsa_mbox.h"
#include "rsa_test_key.h"

#include "perf_common.h"

#define CRYPTO_BUF_SIZE (KB(32) + 32)
static uint8_t crypto_buf[CRYPTO_BUF_SIZE] __aligned(32);
static const size_t crypto_sizes[] = { KB(1), KB(4), KB(16), KB(32) };

static bool digest_sha256(const uint8_t *in, size_t len, uint8_t out[32])
{
	mbedtls_sha256_context c;
	int rc;

	mbedtls_sha256_init(&c);
	rc = mbedtls_sha256_starts(&c, 0);
	rc |= mbedtls_sha256_update(&c, in, len);
	rc |= mbedtls_sha256_finish(&c, out);
	mbedtls_sha256_free(&c);
	return rc == 0;
}

static bool digest_sha512(const uint8_t *in, size_t len, uint8_t out[64])
{
	mbedtls_sha512_context c;
	int rc;

	mbedtls_sha512_init(&c);
	rc = mbedtls_sha512_starts(&c, 0);
	rc |= mbedtls_sha512_update(&c, in, len);
	rc |= mbedtls_sha512_finish(&c, out);
	mbedtls_sha512_free(&c);
	return rc == 0;
}

static bool digest_sm3(const uint8_t *in, size_t len, uint8_t out[32])
{
	mbedtls_sm3_context c;
	int rc;

	mbedtls_sm3_init(&c);
	rc = mbedtls_sm3_starts(&c);
	rc |= mbedtls_sm3_update(&c, in, len);
	rc |= mbedtls_sm3_finish(&c, out);
	mbedtls_sm3_free(&c);
	return rc == 0;
}

static void hash_measure_sha256(bool unaligned)
{
	uint8_t ref[32], out[32];
	const char *name = unaligned ? "sha256_otbn_unaligned" : "sha256_otbn";

	memset(crypto_buf, 0x5A, sizeof(crypto_buf));
	for (size_t s = 0; s < ARRAY_SIZE(crypto_sizes); s++) {
		size_t size = crypto_sizes[s];
		const uint8_t *in = unaligned ? crypto_buf + 1 : crypto_buf;
		mbedtls_sha256_context c;
		uint64_t t0, t1;
		int rc;

		zassert_true(digest_sha256(crypto_buf, size, ref),
			     "%s reference digest failed", name);
		mbedtls_sha256_init(&c);
		rc = mbedtls_sha256_starts(&c, 0);
		t0 = k_cycle_get_64();
		rc |= mbedtls_sha256_update(&c, in, size);
		rc |= mbedtls_sha256_finish(&c, out);
		t1 = k_cycle_get_64();
		mbedtls_sha256_free(&c);
		zassert_equal(rc, 0, "%s size %u failed", name, (unsigned)size);
		zassert_mem_equal(ref, out, sizeof(out),
				  "%s size %u digest mismatch",
				  name, (unsigned)size);
		perf_bytes("crypto", name, size, k_cyc_to_us_floor64(t1 - t0));
	}
}

static void hash_measure_sha512(bool unaligned)
{
	uint8_t ref[64], out[64];
	const char *name = unaligned ? "sha512_otbn_unaligned" : "sha512_otbn";

	memset(crypto_buf, 0x5A, sizeof(crypto_buf));
	for (size_t s = 0; s < ARRAY_SIZE(crypto_sizes); s++) {
		size_t size = crypto_sizes[s];
		const uint8_t *in = unaligned ? crypto_buf + 1 : crypto_buf;
		mbedtls_sha512_context c;
		uint64_t t0, t1;
		int rc;

		zassert_true(digest_sha512(crypto_buf, size, ref),
			     "%s reference digest failed", name);
		mbedtls_sha512_init(&c);
		rc = mbedtls_sha512_starts(&c, 0);
		t0 = k_cycle_get_64();
		rc |= mbedtls_sha512_update(&c, in, size);
		rc |= mbedtls_sha512_finish(&c, out);
		t1 = k_cycle_get_64();
		mbedtls_sha512_free(&c);
		zassert_equal(rc, 0, "%s size %u failed", name, (unsigned)size);
		zassert_mem_equal(ref, out, sizeof(out),
				  "%s size %u digest mismatch",
				  name, (unsigned)size);
		perf_bytes("crypto", name, size, k_cyc_to_us_floor64(t1 - t0));
	}
}

static void hash_measure_sm3(bool unaligned)
{
	uint8_t ref[32], out[32];
	const char *name = unaligned ? "sm3_otbn_unaligned" : "sm3_otbn";

	memset(crypto_buf, 0x5A, sizeof(crypto_buf));
	for (size_t s = 0; s < ARRAY_SIZE(crypto_sizes); s++) {
		size_t size = crypto_sizes[s];
		const uint8_t *in = unaligned ? crypto_buf + 1 : crypto_buf;
		mbedtls_sm3_context c;
		uint64_t t0, t1;
		int rc;

		zassert_true(digest_sm3(crypto_buf, size, ref),
			     "%s reference digest failed", name);
		mbedtls_sm3_init(&c);
		rc = mbedtls_sm3_starts(&c);
		t0 = k_cycle_get_64();
		rc |= mbedtls_sm3_update(&c, in, size);
		rc |= mbedtls_sm3_finish(&c, out);
		t1 = k_cycle_get_64();
		mbedtls_sm3_free(&c);
		zassert_equal(rc, 0, "%s size %u failed", name, (unsigned)size);
		zassert_mem_equal(ref, out, sizeof(out),
				  "%s size %u digest mismatch",
				  name, (unsigned)size);
		perf_bytes("crypto", name, size, k_cyc_to_us_floor64(t1 - t0));
	}
}

ZTEST(perf_otbn_crypto, sha256_otbn)
{
	hash_measure_sha256(false);
}

ZTEST(perf_otbn_crypto, sha256_otbn_unaligned)
{
	hash_measure_sha256(true);
}

ZTEST(perf_otbn_crypto, sha512_otbn)
{
	hash_measure_sha512(false);
}

ZTEST(perf_otbn_crypto, sha512_otbn_unaligned)
{
	hash_measure_sha512(true);
}

ZTEST(perf_otbn_crypto, sm3_otbn)
{
	hash_measure_sm3(false);
}

ZTEST(perf_otbn_crypto, sm3_otbn_unaligned)
{
	hash_measure_sm3(true);
}

ZTEST(perf_otbn_crypto, rsa2048_modexp)
{
	static uint8_t out[256];
	uint64_t t0, t1;
	int rc;

	t0 = k_cycle_get_64();
	rc = mbedtls_ls_otbn_rsa_modexp(rsa2048_ciphertext, out,
					rsa2048_d, rsa2048_n, 256, false);
	t1 = k_cycle_get_64();
	zassert_equal(rc, 0, "rsa2048_modexp failed: %d", rc);
	perf_ops("crypto", "rsa2048_modexp", 1, k_cyc_to_us_floor64(t1 - t0));
}

ZTEST_SUITE(perf_otbn_crypto, NULL, NULL, NULL, NULL, NULL);
