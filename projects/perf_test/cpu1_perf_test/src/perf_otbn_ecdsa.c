/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * OTBN ECDSA/SM2 hardware throughput on cpu1, through the mbedtls API only.
 *
 * CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT routes
 * mbedtls_ecdsa_genkey/sign/verify to the native OTBN unified firmware.  The
 * same d/e/k/Q/r/s vector is used for both curves; fixed RNG callbacks return
 * the vector's d (genkey) and k (sign), and each item asserts Q, r||s and the
 * verify verdict before reporting any timing.
 *
 * This project does not include, compile or call the HAL: the crypto entry
 * points are mbedtls only.  The cross combinations (P-256/SM2, SM2/ECDSA) are
 * not expressible through the mbedtls interface and stay in the functional
 * suite of projects/otbn_scheme_test; they are not part of perf_test.
 *
 * Timing: one warm-up call then 10 timed iterations (k_cycle_get_32).  The
 * group is loaded once outside the sign/verify loops and the MPIs are built
 * once; mbedtls_ecdsa_genkey() loads the group itself, so its number includes
 * that load.  Rates are informational; the zasserts keep the contract.
 */
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define MBEDTLS_ALLOW_PRIVATE_ACCESS

#include "mbedtls/bignum.h"
#include "mbedtls/ecp.h"
#include "mbedtls/ecdsa.h"

#include "perf_common.h"

/* Fixed nonce / private-key test vectors (validated on hardware by
 * projects/otbn_scheme_test). */
struct perf_sigvec {
	enum { PERF_CURVE_P256, PERF_CURVE_SM2 } curve;
	uint8_t d[32], e[32], k[32], r[32], s[32], qx[32], qy[32];
};

static const struct perf_sigvec sigvecs[] = {
	{ PERF_CURVE_P256, {0xd2, 0x3f, 0x08, 0x24, 0x12, 0x8b, 0x2f, 0x33, 0x0c, 0x5c, 0x7f, 0xd0, 0xa6, 0xa3, 0xa4, 0x50, 0x65, 0x13, 0x27, 0x0e, 0x26, 0x9e, 0x0d, 0x37, 0xf2, 0xa7, 0x4d, 0xe4, 0x52, 0xe6, 0xb4, 0x3a}, {0x66, 0x68, 0x7a, 0xad, 0xf8, 0x62, 0xbd, 0x77, 0x6c, 0x8f, 0xc1, 0x8b, 0x8e, 0x9f, 0x8e, 0x20, 0x08, 0x97, 0x14, 0x85, 0x6e, 0xe2, 0x33, 0xb3, 0x90, 0x2a, 0x59, 0x1d, 0x0d, 0x5f, 0x29, 0x25}, {0x36, 0xf6, 0x75, 0xcc, 0x81, 0xe7, 0x4e, 0xf5, 0xe8, 0xe2, 0x5d, 0x94, 0x0e, 0xd9, 0x04, 0x75, 0x95, 0x31, 0x98, 0x5d, 0x5d, 0x9d, 0xc9, 0xf8, 0x18, 0x18, 0xe8, 0x11, 0x89, 0x2f, 0x90, 0x2d}, {0x5b, 0x66, 0x36, 0xd2, 0x9d, 0xe1, 0x32, 0x70, 0xc0, 0xd6, 0xaa, 0x7f, 0x78, 0xc3, 0x8a, 0x8d, 0xec, 0x51, 0x7c, 0xc4, 0xfc, 0x2b, 0x0a, 0xc9, 0x3d, 0xc4, 0x46, 0xf2, 0xd4, 0x80, 0x9c, 0x8a}, {0xe7, 0xc1, 0x87, 0x49, 0x54, 0x70, 0x9a, 0x53, 0x94, 0xad, 0x36, 0x72, 0x5d, 0x7a, 0xda, 0x1d, 0xbe, 0x55, 0x93, 0x4f, 0x3b, 0x02, 0xc3, 0xc5, 0x2e, 0x35, 0xe8, 0x91, 0x4d, 0x60, 0x44, 0x0c}, {0xb1, 0x46, 0xda, 0x25, 0x8d, 0x04, 0x58, 0xde, 0xe9, 0x4a, 0xcb, 0xd9, 0x8d, 0x81, 0xca, 0x80, 0xa6, 0xdd, 0x5b, 0xbc, 0x3b, 0x50, 0x5e, 0x4d, 0xe7, 0xd2, 0x4e, 0xc6, 0x12, 0x95, 0xb4, 0x6e}, {0x4c, 0xd8, 0x44, 0xe8, 0x04, 0xa7, 0x6f, 0xa5, 0x52, 0xf0, 0x18, 0x8f, 0x05, 0x2e, 0x55, 0x7d, 0x86, 0x50, 0xcd, 0xd3, 0x60, 0xba, 0x19, 0xd1, 0x7b, 0x73, 0x21, 0x0f, 0x5a, 0x2c, 0xf4, 0x31} },
	{ PERF_CURVE_SM2, {0xae, 0x97, 0xba, 0x94, 0xd0, 0xed, 0xa8, 0x2f, 0x8f, 0x6d, 0x05, 0x58, 0x4e, 0xf8, 0xaa, 0x38, 0x92, 0x27, 0x66, 0x58, 0x1e, 0x27, 0xa1, 0xc0, 0x8a, 0x6a, 0x63, 0xec, 0x24, 0xed, 0xe6, 0xa6}, {0x66, 0x68, 0x7a, 0xad, 0xf8, 0x62, 0xbd, 0x77, 0x6c, 0x8f, 0xc1, 0x8b, 0x8e, 0x9f, 0x8e, 0x20, 0x08, 0x97, 0x14, 0x85, 0x6e, 0xe2, 0x33, 0xb3, 0x90, 0x2a, 0x59, 0x1d, 0x0d, 0x5f, 0x29, 0x25}, {0x18, 0xf1, 0x35, 0xd2, 0x5f, 0x55, 0x72, 0x03, 0x30, 0x18, 0x50, 0xc5, 0xa3, 0x8f, 0xd5, 0x47, 0x92, 0x3a, 0x73, 0x69, 0x94, 0xe3, 0xbf, 0x91, 0x1a, 0x61, 0xdb, 0xe2, 0x2e, 0x44, 0x15, 0x8d}, {0x7a, 0x8b, 0x42, 0x20, 0x95, 0xe7, 0xba, 0x7a, 0x52, 0x6c, 0x9b, 0x8f, 0xee, 0xe9, 0x92, 0x0e, 0x56, 0x3c, 0xb1, 0x5d, 0x48, 0x41, 0x8e, 0xeb, 0x7a, 0xd4, 0xd1, 0x1c, 0x52, 0xd6, 0x9b, 0x19}, {0xd7, 0x3e, 0x2a, 0x5d, 0x74, 0xd1, 0x7f, 0xb7, 0xc7, 0x61, 0x1e, 0xc0, 0x48, 0xe5, 0x93, 0x76, 0xc0, 0x1b, 0x61, 0x5a, 0x15, 0x1d, 0x4e, 0x1d, 0xa9, 0x68, 0x1a, 0x66, 0x9a, 0x00, 0x06, 0xdb}, {0x97, 0x52, 0x98, 0x58, 0x81, 0x9c, 0x63, 0xf9, 0x0c, 0x65, 0x06, 0x37, 0x6c, 0x98, 0xa7, 0xb7, 0x8e, 0x91, 0xde, 0x99, 0x18, 0xe6, 0xdd, 0xbb, 0xe7, 0x72, 0x2c, 0x45, 0x9d, 0xe7, 0xcd, 0x6a}, {0xa3, 0xe7, 0x3e, 0xef, 0xe4, 0xb2, 0x7f, 0x63, 0xd9, 0x6f, 0x6c, 0x1c, 0x17, 0xd6, 0x83, 0x8d, 0xa7, 0x71, 0x49, 0x20, 0xea, 0xe2, 0x14, 0x8a, 0x4a, 0xb0, 0x97, 0x1e, 0xd6, 0xb4, 0x4b, 0x64} },
};

#define ITERS 10
#define PERF_BYTES 32

static int fixed_rng(void *ctx, unsigned char *buf, size_t size)
{
	if (size > PERF_BYTES) {
		return MBEDTLS_ERR_ECP_RANDOM_FAILED;
	}
	memcpy(buf, ctx, size);
	return 0;
}

static mbedtls_ecp_group_id group_of(const struct perf_sigvec *v)
{
	return v->curve == PERF_CURVE_P256 ? MBEDTLS_ECP_DP_SECP256R1
					   : MBEDTLS_ECP_DP_SM2;
}

static int mpi_to_be32(const mbedtls_mpi *x, uint8_t out[32])
{
	if (x->n == 0 || mbedtls_mpi_bitlen(x) > 256) {
		return -1;
	}
	return mbedtls_mpi_write_binary(x, out, 32) == 0 ? 0 : -1;
}

static uint32_t time_once_genkey(mbedtls_ecdsa_context *ctx,
				 const struct perf_sigvec *v)
{
	uint32_t t0 = k_cycle_get_32();

	(void)mbedtls_ecdsa_genkey(ctx, group_of(v), fixed_rng, (void *)v->d);
	return k_cycle_get_32() - t0;
}

static void measure_curve(const char *tag, const struct perf_sigvec *v)
{
	mbedtls_ecp_group grp;
	mbedtls_ecp_point Q;
	mbedtls_mpi d, r, s;
	mbedtls_ecdsa_context ctx;
	uint8_t qx[32], qy[32], rb[32], sb[32];
	uint32_t sum, t0;
	int rc;

	mbedtls_ecp_group_init(&grp);
	mbedtls_ecp_point_init(&Q);
	mbedtls_mpi_init(&d);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);
	mbedtls_ecdsa_init(&ctx);

	rc = mbedtls_ecp_group_load(&grp, group_of(v));
	rc |= mbedtls_mpi_read_binary(&d, v->d, 32);
	rc |= mbedtls_mpi_read_binary(&Q.X, v->qx, 32);
	rc |= mbedtls_mpi_read_binary(&Q.Y, v->qy, 32);
	rc |= mbedtls_mpi_lset(&Q.Z, 1);
	zassert_equal(rc, 0, "%s setup failed: %d", tag, rc);

	/* Functional assertions before any timing. */
	rc = mbedtls_ecdsa_genkey(&ctx, group_of(v), fixed_rng, (void *)v->d);
	zassert_equal(rc, 0, "%s genkey failed: %d", tag, rc);
	zassert_equal(mpi_to_be32(&ctx.Q.X, qx), 0, "%s genkey Q.x export", tag);
	zassert_equal(mpi_to_be32(&ctx.Q.Y, qy), 0, "%s genkey Q.y export", tag);
	zassert_mem_equal(qx, v->qx, 32, "%s genkey Q.x mismatch", tag);
	zassert_mem_equal(qy, v->qy, 32, "%s genkey Q.y mismatch", tag);

	rc = mbedtls_ecdsa_sign(&grp, &r, &s, &d, v->e, 32, fixed_rng,
				(void *)v->k);
	zassert_equal(rc, 0, "%s sign failed: %d", tag, rc);
	zassert_equal(mpi_to_be32(&r, rb), 0, "%s sign r export", tag);
	zassert_equal(mpi_to_be32(&s, sb), 0, "%s sign s export", tag);
	zassert_mem_equal(rb, v->r, 32, "%s sign r mismatch", tag);
	zassert_mem_equal(sb, v->s, 32, "%s sign s mismatch", tag);

	rc = mbedtls_ecdsa_verify(&grp, v->e, 32, &Q, &r, &s);
	zassert_equal(rc, 0, "%s verify failed: %d", tag, rc);

	/* genkey: the call loads the group itself. */
	(void)time_once_genkey(&ctx, v);        /* warm-up */
	sum = 0;
	for (int i = 0; i < ITERS; i++) {
		sum += time_once_genkey(&ctx, v);
	}
	perf_ops("crypto", tag, 1, k_cyc_to_us_floor64(sum / ITERS));

	/* sign */
	(void)mbedtls_ecdsa_sign(&grp, &r, &s, &d, v->e, 32, fixed_rng,
				 (void *)v->k);
	sum = 0;
	for (int i = 0; i < ITERS; i++) {
		t0 = k_cycle_get_32();
		(void)mbedtls_ecdsa_sign(&grp, &r, &s, &d, v->e, 32, fixed_rng,
					 (void *)v->k);
		sum += k_cycle_get_32() - t0;
	}

	mbedtls_ecdsa_free(&ctx);
	mbedtls_mpi_free(&s);
	mbedtls_mpi_free(&r);
	mbedtls_mpi_free(&d);
	mbedtls_ecp_point_free(&Q);
	mbedtls_ecp_group_free(&grp);
}

/* ECDSA sign and verify are measured with the same tag prefix; the report
 * distinguishes them by the PERF op order.  To keep one PERF line per
 * operation, measure_curve emits genkey then sign, and the verify/gensecond
 * pass is emitted by the caller. */
static void measure_curve_verify(const char *tag, const struct perf_sigvec *v)
{
	mbedtls_ecp_group grp;
	mbedtls_ecp_point Q;
	mbedtls_mpi d, r, s;
	uint32_t sum, t0;
	int rc;

	mbedtls_ecp_group_init(&grp);
	mbedtls_ecp_point_init(&Q);
	mbedtls_mpi_init(&d);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);

	rc = mbedtls_ecp_group_load(&grp, group_of(v));
	rc |= mbedtls_mpi_read_binary(&d, v->d, 32);
	rc |= mbedtls_mpi_read_binary(&Q.X, v->qx, 32);
	rc |= mbedtls_mpi_read_binary(&Q.Y, v->qy, 32);
	rc |= mbedtls_mpi_lset(&Q.Z, 1);
	rc |= mbedtls_mpi_read_binary(&r, v->r, 32);
	rc |= mbedtls_mpi_read_binary(&s, v->s, 32);
	zassert_equal(rc, 0, "%s verify setup failed: %d", tag, rc);

	(void)mbedtls_ecdsa_verify(&grp, v->e, 32, &Q, &r, &s);
	sum = 0;
	for (int i = 0; i < ITERS; i++) {
		t0 = k_cycle_get_32();
		(void)mbedtls_ecdsa_verify(&grp, v->e, 32, &Q, &r, &s);
		sum += k_cycle_get_32() - t0;
	}
	perf_ops("crypto", tag, 1, k_cyc_to_us_floor64(sum / ITERS));

	mbedtls_mpi_free(&s);
	mbedtls_mpi_free(&r);
	mbedtls_mpi_free(&d);
	mbedtls_ecp_point_free(&Q);
	mbedtls_ecp_group_free(&grp);
}

ZTEST(perf_otbn_ecdsa, otbn_ecdsa_p256)
{
	printk("I: OTBN ECDSA P-256 (mbedtls OTBN ALT)\n");
	measure_curve("p256_ecdsa_genkey", &sigvecs[0]);
	measure_curve("p256_ecdsa_sign", &sigvecs[0]);
	measure_curve_verify("p256_ecdsa_verify", &sigvecs[0]);
}

ZTEST(perf_otbn_ecdsa, otbn_sm2)
{
	printk("I: OTBN SM2 (mbedtls OTBN ALT)\n");
	measure_curve("sm2_genkey", &sigvecs[1]);
	measure_curve("sm2_sign", &sigvecs[1]);
	measure_curve_verify("sm2_verify", &sigvecs[1]);
}

ZTEST_SUITE(perf_otbn_ecdsa, NULL, NULL, NULL, NULL, NULL);
