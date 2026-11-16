/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * OTBN throughput report: SHA256/SHA512/SM3 (aligned + unaligned) and RSA
 * modexp 1024/2048/4096 plus RSA-2048 keygen/sign.  One ztest keeps the
 * output compact; every line is a single "[cpu1] PERF otbn | ..." record.
 */
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <string.h>

#include "mbedtls/sha256.h"
#include "mbedtls/sha512.h"
#include "mbedtls/sm3_alt.h"
#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_RSA_MBOX)
#include "mbedtls_otbn_rsa_mbox.h"
#endif

#include "perf_common.h"
#include "perf_buf.h"

static const size_t crypto_sizes[] = { KB(1), KB(4), KB(16), KB(32) };

/* ---------------------------------------------------------------- hashes */

static void meas_sha256(bool unaligned)
{
	const char *name = unaligned ? "sha256_unaligned" : "sha256";

	for (size_t s = 0; s < ARRAY_SIZE(crypto_sizes); s++) {
		size_t size = crypto_sizes[s];
		const uint8_t *in = unaligned ? perf_buf + 1 : perf_buf;
		mbedtls_sha256_context ctx;
		uint8_t digest[32];
		uint64_t t0, t1;

		mbedtls_sha256_init(&ctx);
		zassert_equal(mbedtls_sha256_starts(&ctx, 0), 0, "sha256 starts");
		t0 = k_cycle_get_64();
		zassert_equal(mbedtls_sha256_update(&ctx, in, size), 0,
			      "sha256 update %u", (unsigned)size);
		zassert_equal(mbedtls_sha256_finish(&ctx, digest), 0,
			      "sha256 finish");
		t1 = k_cycle_get_64();
		mbedtls_sha256_free(&ctx);
		perf_bytes("otbn", name, size, k_cyc_to_us_floor64(t1 - t0));
	}
}

static void meas_sha512(bool unaligned)
{
	const char *name = unaligned ? "sha512_unaligned" : "sha512";

	for (size_t s = 0; s < ARRAY_SIZE(crypto_sizes); s++) {
		size_t size = crypto_sizes[s];
		const uint8_t *in = unaligned ? perf_buf + 1 : perf_buf;
		mbedtls_sha512_context ctx;
		uint8_t digest[64];
		uint64_t t0, t1;

		mbedtls_sha512_init(&ctx);
		zassert_equal(mbedtls_sha512_starts(&ctx, 0), 0, "sha512 starts");
		t0 = k_cycle_get_64();
		zassert_equal(mbedtls_sha512_update(&ctx, in, size), 0,
			      "sha512 update %u", (unsigned)size);
		zassert_equal(mbedtls_sha512_finish(&ctx, digest), 0,
			      "sha512 finish");
		t1 = k_cycle_get_64();
		mbedtls_sha512_free(&ctx);
		perf_bytes("otbn", name, size, k_cyc_to_us_floor64(t1 - t0));
	}
}

static void meas_sm3(bool unaligned)
{
	const char *name = unaligned ? "sm3_unaligned" : "sm3";

	for (size_t s = 0; s < ARRAY_SIZE(crypto_sizes); s++) {
		size_t size = crypto_sizes[s];
		const uint8_t *in = unaligned ? perf_buf + 1 : perf_buf;
		mbedtls_sm3_context ctx;
		uint8_t digest[32];
		uint64_t t0, t1;

		mbedtls_sm3_init(&ctx);
		zassert_equal(mbedtls_sm3_starts(&ctx), 0, "sm3 starts");
		t0 = k_cycle_get_64();
		zassert_equal(mbedtls_sm3_update(&ctx, in, size), 0,
			      "sm3 update %u", (unsigned)size);
		zassert_equal(mbedtls_sm3_finish(&ctx, digest), 0, "sm3 finish");
		t1 = k_cycle_get_64();
		mbedtls_sm3_free(&ctx);
		perf_bytes("otbn", name, size, k_cyc_to_us_floor64(t1 - t0));
	}
}

/* ------------------------------------------------------------------- RSA */

#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_RSA_MBOX)
static void meas_rsa_modexp(size_t num_bytes, const char *name)
{
	static uint8_t in[512], out[512], exp[512], n[512];
	const int loops = 3;
	uint32_t t0, us;
	int ret = 0;

	memset(in, 0x02, num_bytes);
	memset(exp, 0x03, num_bytes);
	memset(n, 0xff, num_bytes);
	t0 = k_cycle_get_32();
	for (int i = 0; i < loops; i++) {
		ret = mbedtls_ls_otbn_rsa_modexp(in, out, exp, n, num_bytes,
						 false);
		if (ret != 0) {
			break;
		}
	}
	us = k_cyc_to_us_floor64(k_cycle_get_32() - t0);
	perf_ops("otbn", name, loops, us);
	zassert_equal(ret, 0, "%s ret=%d", name, ret);
}
#endif /* CONFIG_MBEDTLS_LINKEDSEMI_OTBN_RSA_MBOX */

/* --------------------------------------------------------------- report */

ZTEST(perf_crypto, throughput)
{
	memset(perf_buf, 0x5A, PERF_BUF_SIZE + PERF_BUF_PAD);

	meas_sha256(false);
	meas_sha512(false);
	meas_sm3(false);
	meas_sha256(true);
	meas_sha512(true);
	meas_sm3(true);

#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_RSA_MBOX)
	meas_rsa_modexp(128, "rsa1024_modexp");
	meas_rsa_modexp(256, "rsa2048_modexp");
	meas_rsa_modexp(512, "rsa4096_modexp");
#endif
}

ZTEST_SUITE(perf_crypto, NULL, NULL, NULL, NULL, NULL);
