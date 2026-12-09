/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 0915 throughput matrix: RSA-2048/3072/4096 encrypt, decrypt, sign, verify
 * and keygen, through the standard mbedtls RSA API (OTBN ALT backend).
 *
 * One test per operation so the report gets one row per rate; each item
 * times 5 rounds.  RSA keygen uses the TRNG for real primes; the other ops
 * only need PKCS#1 padding randomness.
 */
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <zephyr/device.h>
#include <zephyr/drivers/entropy.h>
#include <string.h>

#include "mbedtls/rsa.h"

#include "rsa_test_key.h"
#include "rsa_vectors_3072_4096.h"

#include "perf_common.h"

#define ROUNDS 5

static const struct device *trng_dev;

static int trng_rng(void *ctx, unsigned char *buf, size_t len)
{
	int rc;

	(void)ctx;

	if (trng_dev == NULL) {
		trng_dev = DEVICE_DT_GET(DT_NODELABEL(trng1));
		if (!device_is_ready(trng_dev)) {
			return -ENODEV;
		}
	}

	rc = entropy_get_entropy_isr(trng_dev, buf, len, ENTROPY_BUSYWAIT);
	if (rc < 0) {
		return rc;
	}
	/* PKCS#1 v1.5 padding requires non-zero random bytes. */
	for (size_t i = 0; i < len; i++) {
		buf[i] |= 0x01U;
	}
	return 0;
}

struct rsa_key {
	const uint8_t *n;
	size_t nlen;
	const uint8_t *d;
	const uint8_t *e;
};

static const struct rsa_key key2048 = {
	rsa2048_n, sizeof(rsa2048_n), rsa2048_d, rsa2048_e
};
static const struct rsa_key key3072 = {
	rsa3072_n, sizeof(rsa3072_n), rsa3072_d, rsa3072_e
};
static const struct rsa_key key4096 = {
	rsa4096_n, sizeof(rsa4096_n), rsa4096_d, rsa4096_e
};

enum rsa_op { RSA_ENCRYPT, RSA_DECRYPT, RSA_SIGN, RSA_VERIFY };

static void rsa_import(mbedtls_rsa_context *rsa, const struct rsa_key *k)
{
	int rc;

	mbedtls_rsa_init(rsa);
	rc = mbedtls_rsa_import_raw(rsa, k->n, k->nlen,
				    NULL, 0, NULL, 0,
				    k->d, k->nlen, k->e, 3);
	zassert_equal(rc, 0, "rsa import failed: %d", rc);
	rc = mbedtls_rsa_complete(rsa);
	zassert_equal(rc, 0, "rsa complete failed: %d", rc);
}

static int rsa_do(mbedtls_rsa_context *rsa, enum rsa_op op,
		  uint8_t *msg, uint8_t *sig, uint8_t *ct, size_t *olen)
{
	uint8_t hash[32];

	memset(hash, 0x12, sizeof(hash));

	switch (op) {
	case RSA_ENCRYPT:
		return mbedtls_rsa_pkcs1_encrypt(rsa, trng_rng, NULL,
						 sizeof(hash), msg, sig);
	case RSA_DECRYPT:
		/* `ct` already holds a valid ciphertext. */
		*olen = 0;
		return mbedtls_rsa_pkcs1_decrypt(rsa, trng_rng, NULL, olen,
						 ct, msg, 64);
	case RSA_SIGN:
		return mbedtls_rsa_pkcs1_sign(rsa, trng_rng, NULL,
					      MBEDTLS_MD_SHA256, sizeof(hash),
					      hash, sig);
	default:
		return mbedtls_rsa_pkcs1_verify(rsa, MBEDTLS_MD_SHA256,
						sizeof(hash), hash, sig);
	}
}

static void measure_rsa(const char *name, const struct rsa_key *k,
			enum rsa_op op)
{
	mbedtls_rsa_context rsa;
	uint8_t msg[64], sig[512], ct[512];
	size_t olen = 0;
	uint64_t sum = 0;
	int rc;

	memset(msg, 0x44, sizeof(msg));
	memset(sig, 0, sizeof(sig));
	memset(ct, 0, sizeof(ct));

	rsa_import(&rsa, k);

	/* Prepare the input the measured op consumes. */
	if (op == RSA_VERIFY) {
		rc = rsa_do(&rsa, RSA_SIGN, msg, sig, ct, &olen);
		zassert_equal(rc, 0, "%s sign-prep failed: %d", name, rc);
	} else if (op == RSA_DECRYPT) {
		rc = rsa_do(&rsa, RSA_ENCRYPT, msg, sig, ct, &olen);
		zassert_equal(rc, 0, "%s enc-prep failed: %d", name, rc);
		memcpy(ct, sig, k->nlen);
	}

	for (int i = 0; i < ROUNDS; i++) {
		uint64_t t0 = k_cycle_get_64();

		rc = rsa_do(&rsa, op, msg, sig, ct, &olen);
		sum += k_cycle_get_64() - t0;
		zassert_equal(rc, 0, "%s run %d failed: %d", name, i, rc);
	}

	perf_ops("crypto", name, 1, k_cyc_to_us_floor64(sum / ROUNDS));
	mbedtls_rsa_free(&rsa);
}

static void measure_keygen(const char *name, unsigned int bits)
{
	mbedtls_rsa_context rsa;
	int rc;

	/* Report every round separately: RSA keygen time is geometrically
	 * distributed, so an average hides the actual spread. */
	for (int i = 0; i < ROUNDS; i++) {
		mbedtls_rsa_init(&rsa);
		uint64_t t0 = k_cycle_get_64();

		rc = mbedtls_rsa_gen_key(&rsa, trng_rng, NULL, bits, 65537);
		uint64_t us = k_cyc_to_us_floor64(k_cycle_get_64() - t0);

		zassert_equal(rc, 0, "%s run %d failed: %d", name, i, rc);
		printk("PERF crypto | %s | round=%d | us=%llu\n",
		       name, i + 1, (unsigned long long)us);
		mbedtls_rsa_free(&rsa);
	}
}

ZTEST(perf_matrix_rsa, rsa2048_encrypt)
{
	measure_rsa("rsa2048_encrypt", &key2048, RSA_ENCRYPT);
}

ZTEST(perf_matrix_rsa, rsa2048_decrypt)
{
	measure_rsa("rsa2048_decrypt", &key2048, RSA_DECRYPT);
}

ZTEST(perf_matrix_rsa, rsa2048_sign)
{
	measure_rsa("rsa2048_sign", &key2048, RSA_SIGN);
}

ZTEST(perf_matrix_rsa, rsa2048_verify)
{
	measure_rsa("rsa2048_verify", &key2048, RSA_VERIFY);
}

ZTEST(perf_matrix_rsa, rsa2048_keygen)
{
	measure_keygen("rsa2048_keygen", 2048);
}

ZTEST(perf_matrix_rsa, rsa3072_encrypt)
{
	measure_rsa("rsa3072_encrypt", &key3072, RSA_ENCRYPT);
}

ZTEST(perf_matrix_rsa, rsa3072_decrypt)
{
	measure_rsa("rsa3072_decrypt", &key3072, RSA_DECRYPT);
}

ZTEST(perf_matrix_rsa, rsa3072_sign)
{
	measure_rsa("rsa3072_sign", &key3072, RSA_SIGN);
}

ZTEST(perf_matrix_rsa, rsa3072_verify)
{
	measure_rsa("rsa3072_verify", &key3072, RSA_VERIFY);
}

ZTEST(perf_matrix_rsa, rsa3072_keygen)
{
	measure_keygen("rsa3072_keygen", 3072);
}

ZTEST(perf_matrix_rsa, rsa4096_encrypt)
{
	measure_rsa("rsa4096_encrypt", &key4096, RSA_ENCRYPT);
}

ZTEST(perf_matrix_rsa, rsa4096_decrypt)
{
	measure_rsa("rsa4096_decrypt", &key4096, RSA_DECRYPT);
}

ZTEST(perf_matrix_rsa, rsa4096_sign)
{
	measure_rsa("rsa4096_sign", &key4096, RSA_SIGN);
}

ZTEST(perf_matrix_rsa, rsa4096_verify)
{
	measure_rsa("rsa4096_verify", &key4096, RSA_VERIFY);
}

ZTEST(perf_matrix_rsa, rsa4096_keygen)
{
	measure_keygen("rsa4096_keygen", 4096);
}

ZTEST_SUITE(perf_matrix_rsa, NULL, NULL, NULL, NULL, NULL);
