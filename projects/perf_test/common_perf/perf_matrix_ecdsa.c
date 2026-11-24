/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 0915 throughput matrix: ECDSA P-256 / P-384 and SM2 keygen/sign/verify.
 *
 * OTBN-only (compiled for PERF_MATRIX_OTBN).  All operations go through the
 * standard mbedtls ECDSA API; the OTBN ALT is the backend selected in the
 * case conf.  A deterministic RNG feeds genkey/sign so every round runs the
 * same work.  One test per operation so the report gets one row per rate;
 * each item times 5 rounds and reports ops/s.
 */
#define MBEDTLS_ALLOW_PRIVATE_ACCESS

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <string.h>

#include "mbedtls/ecp.h"
#include "mbedtls/ecdsa.h"

#include "perf_common.h"

#define ROUNDS 5

enum ec_op { EC_KEYGEN, EC_SIGN, EC_VERIFY };

static int det_rng(void *ctx, unsigned char *buf, size_t len)
{
	uint8_t seed = (uint8_t)(uintptr_t)ctx;

	for (size_t i = 0; i < len; i++) {
		buf[i] = (uint8_t)(seed + 3u * i + 1u);
	}
	return 0;
}

static void measure_op(const char *tag, mbedtls_ecp_group_id gid,
		       size_t hash_len, enum ec_op op)
{
	mbedtls_ecp_group grp;
	mbedtls_ecdsa_context ctx;
	mbedtls_mpi r, s;
	uint8_t hash[48];
	uint64_t sum = 0;
	int rc;

	memset(hash, 0x12, sizeof(hash));

	mbedtls_ecp_group_init(&grp);
	mbedtls_ecdsa_init(&ctx);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);

	mbedtls_ecp_group_load(&grp, gid);

	/* Functional gate before any timing. */
	rc = mbedtls_ecdsa_genkey(&ctx, gid, det_rng, (void *)0x11);
	zassert_equal(rc, 0, "%s keygen failed: %d", tag, rc);
	rc = mbedtls_ecdsa_sign(&grp, &r, &s, &ctx.MBEDTLS_PRIVATE(d),
				hash, hash_len, det_rng, (void *)0x22);
	zassert_equal(rc, 0, "%s sign failed: %d", tag, rc);
	rc = mbedtls_ecdsa_verify(&grp, hash, hash_len,
				  &ctx.MBEDTLS_PRIVATE(Q), &r, &s);
	zassert_equal(rc, 0, "%s verify failed: %d", tag, rc);

	for (int i = 0; i < ROUNDS; i++) {
		uint64_t t0 = k_cycle_get_64();

		switch (op) {
		case EC_KEYGEN:
			rc = mbedtls_ecdsa_genkey(&ctx, gid, det_rng,
						  (void *)0x11);
			break;
		case EC_SIGN:
			rc = mbedtls_ecdsa_sign(&grp, &r, &s,
						&ctx.MBEDTLS_PRIVATE(d), hash,
						hash_len, det_rng,
						(void *)0x22);
			break;
		default:
			rc = mbedtls_ecdsa_verify(&grp, hash, hash_len,
						  &ctx.MBEDTLS_PRIVATE(Q),
						  &r, &s);
			break;
		}
		sum += k_cycle_get_64() - t0;
		zassert_equal(rc, 0, "%s run %d failed: %d", tag, i, rc);
	}
	perf_ops("crypto", tag, 1, k_cyc_to_us_floor64(sum / ROUNDS));

	mbedtls_mpi_free(&s);
	mbedtls_mpi_free(&r);
	mbedtls_ecdsa_free(&ctx);
	mbedtls_ecp_group_free(&grp);
}

ZTEST(perf_matrix_ecdsa, p256_keygen)
{
	measure_op("p256_keygen", MBEDTLS_ECP_DP_SECP256R1, 32, EC_KEYGEN);
}

ZTEST(perf_matrix_ecdsa, p256_sign)
{
	measure_op("p256_sign", MBEDTLS_ECP_DP_SECP256R1, 32, EC_SIGN);
}

ZTEST(perf_matrix_ecdsa, p256_verify)
{
	measure_op("p256_verify", MBEDTLS_ECP_DP_SECP256R1, 32, EC_VERIFY);
}

ZTEST(perf_matrix_ecdsa, p384_keygen)
{
	measure_op("p384_keygen", MBEDTLS_ECP_DP_SECP384R1, 48, EC_KEYGEN);
}

ZTEST(perf_matrix_ecdsa, p384_sign)
{
	measure_op("p384_sign", MBEDTLS_ECP_DP_SECP384R1, 48, EC_SIGN);
}

ZTEST(perf_matrix_ecdsa, p384_verify)
{
	measure_op("p384_verify", MBEDTLS_ECP_DP_SECP384R1, 48, EC_VERIFY);
}

ZTEST(perf_matrix_ecdsa, sm2_keygen)
{
	measure_op("sm2_keygen", MBEDTLS_ECP_DP_SM2, 32, EC_KEYGEN);
}

ZTEST(perf_matrix_ecdsa, sm2_sign)
{
	measure_op("sm2_sign", MBEDTLS_ECP_DP_SM2, 32, EC_SIGN);
}

ZTEST(perf_matrix_ecdsa, sm2_verify)
{
	measure_op("sm2_verify", MBEDTLS_ECP_DP_SM2, 32, EC_VERIFY);
}

ZTEST_SUITE(perf_matrix_ecdsa, NULL, NULL, NULL, NULL, NULL);
