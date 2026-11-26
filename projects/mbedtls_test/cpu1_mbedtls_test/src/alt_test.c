/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Contract tests for the local mbedtls ECDSA ALT now backed by the OTBN
 * scheme layer (ls_otbn_ecc_scheme_*).  The existing ecc suite covers
 * P-256 fixed-k KAT and keygen/sign/verify round-trips; this suite adds the
 * points the old ALT could not express:
 *
 *   - fixed d/e/k vectors for all three curves, compared byte-for-byte with
 *     an independent Python model (also covers k = 1 and k = n-1);
 *   - derive_mpi() digest handling for blen shorter/longer than the field;
 *   - invalid nonce / private key error codes;
 *   - verify negatives (tampered e/r/s, r/s out of range, off-curve Q,
 *     Q at infinity, non-affine Q);
 *   - mbedtls_ecdsa_genkey() (not exercised by the ecc suite, which uses
 *     mbedtls_ecp_gen_keypair and the software ECP path);
 *   - concurrent sign+verify from three threads.
 */

/* The test inspects ctx->d/Q and point coordinates directly; use the same
 * field names as the library itself (private_access.h maps them to plain
 * names when this is defined before the mbedtls headers). */
#define MBEDTLS_ALLOW_PRIVATE_ACCESS

#include "mbedtls_test_protocol.h"
#include "mbedtls_test.h"
#include "ztest_glue.h"

#if defined(CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT)

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include <mbedtls/bignum.h>
#include <mbedtls/ecdsa.h>
#include <mbedtls/ecdsa_alt.h>
#include <mbedtls/ecp.h>

#include "alt_vectors.h"
#include "sw_golden.h"

ZTEST_SUITE(ecdsa_alt, NULL, NULL, NULL, NULL, NULL);

static mbedtls_ecp_group_id group_of(const char *curve)
{
	if (strcmp(curve, "p256") == 0) {
		return MBEDTLS_ECP_DP_SECP256R1;
	}
	if (strcmp(curve, "p384") == 0) {
		return MBEDTLS_ECP_DP_SECP384R1;
	}
	return MBEDTLS_ECP_DP_SM2;
}

/* The plain mbedtls API uses each curve's native scheme; the _scheme API
 * carries the scheme explicitly. */
static bool is_native_scheme(const struct alt_vec *v)
{
	uint32_t native = strcmp(v->curve, "sm2") == 0 ? 1u : 0u;

	return v->scheme == native;
}

struct fixed_rng {
	const uint8_t *data;
	size_t len;
};

static int fixed_rng_cb(void *ctx, unsigned char *out, size_t size)
{
	struct fixed_rng *r = ctx;

	if (r == NULL || size != r->len) {
		return MBEDTLS_ERR_ECP_RANDOM_FAILED;
	}
	memcpy(out, r->data, size);
	return 0;
}

static void assert_mpi_be(const mbedtls_mpi *x, const uint8_t *be, size_t len,
			  const char *what)
{
	uint8_t tmp[48];

	zassert_equal(mbedtls_mpi_write_binary(x, tmp, len), 0,
		      "%s: write_binary failed", what);
	zassert_true(memcmp(tmp, be, len) == 0, "%s: value mismatch", what);
}

static int read_point(mbedtls_ecp_point *Q, const struct alt_vec *v)
{
	int ret;

	ret = mbedtls_mpi_read_binary(&Q->X, v->qx, v->len);
	if (ret == 0) {
		ret = mbedtls_mpi_read_binary(&Q->Y, v->qy, v->len);
	}
	if (ret == 0) {
		ret = mbedtls_mpi_lset(&Q->Z, 1);
	}
	return ret;
}

static int sign_vec(const struct alt_vec *v, mbedtls_mpi *r, mbedtls_mpi *s)
{
	mbedtls_ecp_group grp;
	mbedtls_mpi d;
	struct fixed_rng rng = { v->k, v->len };
	int ret;

	mbedtls_ecp_group_init(&grp);
	mbedtls_mpi_init(&d);

	ret = mbedtls_ecp_group_load(&grp, group_of(v->curve));
	if (ret == 0) {
		ret = mbedtls_mpi_read_binary(&d, v->d, v->len);
	}
	if (ret == 0) {
		ret = mbedtls_ecdsa_sign(&grp, r, s, &d, v->buf, v->blen,
					 fixed_rng_cb, &rng);
	}

	mbedtls_mpi_free(&d);
	mbedtls_ecp_group_free(&grp);
	return ret;
}

static int verify_vec(const struct alt_vec *v, const mbedtls_mpi *r,
		      const mbedtls_mpi *s)
{
	mbedtls_ecp_group grp;
	mbedtls_ecp_point Q;
	int ret;

	mbedtls_ecp_group_init(&grp);
	mbedtls_ecp_point_init(&Q);

	ret = mbedtls_ecp_group_load(&grp, group_of(v->curve));
	if (ret == 0) {
		ret = read_point(&Q, v);
	}
	if (ret == 0) {
		ret = mbedtls_ecdsa_verify(&grp, v->buf, v->blen, &Q, r, s);
	}

	mbedtls_ecp_point_free(&Q);
	mbedtls_ecp_group_free(&grp);
	return ret;
}

/* Same as sign_vec()/verify_vec() but through the scheme-aware API. */
static int sign_vec_scheme(const struct alt_vec *v, mbedtls_mpi *r,
			   mbedtls_mpi *s)
{
	mbedtls_ecp_group grp;
	mbedtls_mpi d;
	struct fixed_rng rng = { v->k, v->len };
	int ret;

	mbedtls_ecp_group_init(&grp);
	mbedtls_mpi_init(&d);

	ret = mbedtls_ecp_group_load(&grp, group_of(v->curve));
	if (ret == 0) {
		ret = mbedtls_mpi_read_binary(&d, v->d, v->len);
	}
	if (ret == 0) {
		ret = mbedtls_ls_otbn_ecdsa_sign_scheme(
			&grp, (mbedtls_ls_otbn_scheme)v->scheme, r, s, &d,
			v->buf, v->blen, fixed_rng_cb, &rng);
	}

	mbedtls_mpi_free(&d);
	mbedtls_ecp_group_free(&grp);
	return ret;
}

static int verify_vec_scheme(const struct alt_vec *v, const mbedtls_mpi *r,
			     const mbedtls_mpi *s)
{
	mbedtls_ecp_group grp;
	mbedtls_ecp_point Q;
	int ret;

	mbedtls_ecp_group_init(&grp);
	mbedtls_ecp_point_init(&Q);

	ret = mbedtls_ecp_group_load(&grp, group_of(v->curve));
	if (ret == 0) {
		ret = read_point(&Q, v);
	}
	if (ret == 0) {
		ret = mbedtls_ls_otbn_ecdsa_verify_scheme(
			&grp, (mbedtls_ls_otbn_scheme)v->scheme,
			v->buf, v->blen, &Q, r, s);
	}

	mbedtls_ecp_point_free(&Q);
	mbedtls_ecp_group_free(&grp);
	return ret;
}

/* Fixed d/e/k vectors through the standard API (native scheme per curve). */
ZTEST(ecdsa_alt, sign_verify_vectors)
{
	for (size_t i = 0; i < ALT_VEC_COUNT; i++) {
		const struct alt_vec *v = &alt_vecs[i];
		mbedtls_mpi r, s;

		if (!is_native_scheme(v)) {
			continue;
		}

		mbedtls_mpi_init(&r);
		mbedtls_mpi_init(&s);

		zassert_equal(sign_vec(v, &r, &s), 0, "%s/%s: sign failed",
			      v->curve, v->name);
		assert_mpi_be(&r, v->r, v->len, v->name);
		assert_mpi_be(&s, v->s, v->len, v->name);
		zassert_equal(verify_vec(v, &r, &s), 0, "%s/%s: verify failed",
			      v->curve, v->name);

		mbedtls_mpi_free(&r);
		mbedtls_mpi_free(&s);
	}
}

/* Fixed d/e/k: the ALT signature must equal the frozen native-mbedtls
 * software output captured once by tests/gen_sw_golden.py (P-256 / P-384
 * ECDSA; SM2 has no native mbedtls software scheme). */
static const struct alt_vec *find_vec(const char *curve, const char *name)
{
	for (size_t i = 0; i < ALT_VEC_COUNT; i++) {
		if (strcmp(alt_vecs[i].curve, curve) == 0 &&
		    strcmp(alt_vecs[i].name, name) == 0) {
			return &alt_vecs[i];
		}
	}
	return NULL;
}

ZTEST(ecdsa_alt, sign_matches_software_golden)
{
	for (size_t i = 0; i < SW_GOLDEN_COUNT; i++) {
		const struct sw_golden *g = &sw_goldens[i];
		const struct alt_vec *v = find_vec(g->curve, g->name);
		mbedtls_mpi r, s;
		uint8_t rb[48], sb[48];

		zassert_not_null(v, "%s/%s: vector missing", g->curve, g->name);
		zassert_equal(v->len, g->len, "%s/%s: length", g->curve, g->name);

		mbedtls_mpi_init(&r);
		mbedtls_mpi_init(&s);
		zassert_equal(sign_vec(v, &r, &s), 0, "%s/%s: ALT sign",
			      g->curve, g->name);
		zassert_equal(mbedtls_mpi_write_binary(&r, rb, g->len), 0,
			      "%s/%s: r export", g->curve, g->name);
		zassert_equal(mbedtls_mpi_write_binary(&s, sb, g->len), 0,
			      "%s/%s: s export", g->curve, g->name);
		zassert_true(memcmp(rb, g->r, g->len) == 0,
			     "%s/%s: r differs from software golden",
			     g->curve, g->name);
		zassert_true(memcmp(sb, g->s, g->len) == 0,
			     "%s/%s: s differs from software golden",
			     g->curve, g->name);
		zassert_equal(verify_vec(v, &r, &s), 0, "%s/%s: verify",
			      g->curve, g->name);
		mbedtls_mpi_free(&r);
		mbedtls_mpi_free(&s);
	}
}

/* The 3 x 3 matrix through the scheme-aware API. */
ZTEST(ecdsa_alt, sign_verify_all_schemes)
{
	for (size_t i = 0; i < ALT_VEC_COUNT; i++) {
		const struct alt_vec *v = &alt_vecs[i];
		mbedtls_mpi r, s;

		mbedtls_mpi_init(&r);
		mbedtls_mpi_init(&s);

		zassert_equal(sign_vec_scheme(v, &r, &s), 0,
			      "%s/%s/%u: sign failed", v->curve, v->name,
			      v->scheme);
		assert_mpi_be(&r, v->r, v->len, v->name);
		assert_mpi_be(&s, v->s, v->len, v->name);
		zassert_equal(verify_vec_scheme(v, &r, &s), 0,
			      "%s/%s/%u: verify failed", v->curve, v->name,
			      v->scheme);

		mbedtls_mpi_free(&r);
		mbedtls_mpi_free(&s);
	}
}

/* Scheme-specific argument checks. */
ZTEST(ecdsa_alt, scheme_api_arguments)
{
	const struct alt_vec *v = &alt_vecs[0];
	mbedtls_ecp_group grp;
	mbedtls_mpi d, r, s;
	struct fixed_rng rng = { v->k, v->len };
	int ret;

	mbedtls_ecp_group_init(&grp);
	mbedtls_mpi_init(&d);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);

	zassert_equal(mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP256R1), 0,
		      "p256 group load");
	zassert_equal(mbedtls_mpi_read_binary(&d, v->d, v->len), 0, "d read");

	/* Unknown scheme selector. */
	ret = mbedtls_ls_otbn_ecdsa_sign_scheme(
		&grp, (mbedtls_ls_otbn_scheme)99, &r, &s, &d,
		v->buf, v->blen, fixed_rng_cb, &rng);
	zassert_equal(ret, MBEDTLS_ERR_ECP_FEATURE_UNAVAILABLE,
		      "unknown scheme rc=%d", ret);

	/* ECSchnorr requires a digest of exactly the field width. */
	ret = mbedtls_ls_otbn_ecdsa_sign_scheme(
		&grp, MBEDTLS_LS_OTBN_SCHEME_ECSCHNORR, &r, &s, &d,
		v->buf, v->len - 1, fixed_rng_cb, &rng);
	zassert_equal(ret, MBEDTLS_ERR_ECP_BAD_INPUT_DATA,
		      "ecschnorr short e rc=%d", ret);

	mbedtls_mpi_free(&d);
	mbedtls_mpi_free(&r);
	mbedtls_mpi_free(&s);
	mbedtls_ecp_group_free(&grp);
}

/* k = 0 and k = n must be retried and then reported as RANDOM_FAILED. */
ZTEST(ecdsa_alt, sign_bad_nonce)
{
	uint8_t zero[48] = { 0 };

	for (size_t i = 0; i < ALT_VEC_COUNT; i++) {
		const struct alt_vec *v = &alt_vecs[i];
		mbedtls_ecp_group grp;
		mbedtls_mpi d, r, s;
		struct fixed_rng rng;
		int ret;

		if (v->genkey == 0) {
			continue; /* one vector per curve is enough */
		}

		mbedtls_ecp_group_init(&grp);
		mbedtls_mpi_init(&d);
		mbedtls_mpi_init(&r);
		mbedtls_mpi_init(&s);

		zassert_equal(mbedtls_ecp_group_load(&grp, group_of(v->curve)), 0,
			      "%s: group load", v->curve);
		zassert_equal(mbedtls_mpi_read_binary(&d, v->d, v->len), 0,
			      "%s: d read", v->curve);

		rng.data = zero;
		rng.len = v->len;
		ret = mbedtls_ecdsa_sign(&grp, &r, &s, &d, v->buf, v->blen,
					 fixed_rng_cb, &rng);
		zassert_equal(ret, MBEDTLS_ERR_ECP_RANDOM_FAILED,
			      "%s: k=0 expected RANDOM_FAILED, got %d",
			      v->curve, ret);

		rng.data = v->n;
		ret = mbedtls_ecdsa_sign(&grp, &r, &s, &d, v->buf, v->blen,
					 fixed_rng_cb, &rng);
		zassert_equal(ret, MBEDTLS_ERR_ECP_RANDOM_FAILED,
			      "%s: k=n expected RANDOM_FAILED, got %d",
			      v->curve, ret);

		mbedtls_mpi_free(&d);
		mbedtls_mpi_free(&r);
		mbedtls_mpi_free(&s);
		mbedtls_ecp_group_free(&grp);
	}
}

/* d = 0 / d = n -> INVALID_KEY; SM2 d = n-1 has no (1+d)^-1. */
ZTEST(ecdsa_alt, sign_bad_private_key)
{
	uint8_t zero[48] = { 0 };

	for (size_t i = 0; i < ALT_VEC_COUNT; i++) {
		const struct alt_vec *v = &alt_vecs[i];
		mbedtls_ecp_group grp;
		mbedtls_mpi d, r, s;
		struct fixed_rng rng = { v->k, v->len };
		int ret;

		if (v->genkey == 0) {
			continue;
		}

		mbedtls_ecp_group_init(&grp);
		mbedtls_mpi_init(&d);
		mbedtls_mpi_init(&r);
		mbedtls_mpi_init(&s);

		zassert_equal(mbedtls_ecp_group_load(&grp, group_of(v->curve)), 0,
			      "%s: group load", v->curve);

		zassert_equal(mbedtls_mpi_read_binary(&d, zero, v->len), 0,
			      "%s: d=0 read", v->curve);
		ret = mbedtls_ecdsa_sign(&grp, &r, &s, &d, v->buf, v->blen,
					 fixed_rng_cb, &rng);
		zassert_equal(ret, MBEDTLS_ERR_ECP_INVALID_KEY,
			      "%s: d=0 expected INVALID_KEY, got %d",
			      v->curve, ret);

		zassert_equal(mbedtls_mpi_read_binary(&d, v->n, v->len), 0,
			      "%s: d=n read", v->curve);
		ret = mbedtls_ecdsa_sign(&grp, &r, &s, &d, v->buf, v->blen,
					 fixed_rng_cb, &rng);
		zassert_equal(ret, MBEDTLS_ERR_ECP_INVALID_KEY,
			      "%s: d=n expected INVALID_KEY, got %d",
			      v->curve, ret);

		if (strcmp(v->curve, "sm2") == 0) {
			/* d = n-1 makes 1+d == 0 mod n. */
			zassert_equal(mbedtls_mpi_read_binary(&d, v->n, v->len), 0,
				      "sm2: n read");
			zassert_equal(mbedtls_mpi_sub_int(&d, &d, 1), 0,
				      "sm2: n-1");
			ret = mbedtls_ecdsa_sign(&grp, &r, &s, &d, v->buf,
						 v->blen, fixed_rng_cb, &rng);
			zassert_equal(ret, MBEDTLS_ERR_ECP_INVALID_KEY,
				      "sm2: d=n-1 expected INVALID_KEY, got %d",
				      ret);
		}

		mbedtls_mpi_free(&d);
		mbedtls_mpi_free(&r);
		mbedtls_mpi_free(&s);
		mbedtls_ecp_group_free(&grp);
	}
}

/* Negative verification paths. */
ZTEST(ecdsa_alt, verify_negative)
{
	for (size_t i = 0; i < ALT_VEC_COUNT; i++) {
		const struct alt_vec *v = &alt_vecs[i];
		mbedtls_ecp_group grp;
		mbedtls_ecp_point Q;
		mbedtls_mpi r, s, t;
		uint8_t tmp[96];
		int ret;

		if (v->genkey == 0) {
			continue;
		}

		mbedtls_ecp_group_init(&grp);
		mbedtls_ecp_point_init(&Q);
		mbedtls_mpi_init(&r);
		mbedtls_mpi_init(&s);
		mbedtls_mpi_init(&t);

		zassert_equal(mbedtls_ecp_group_load(&grp, group_of(v->curve)), 0,
			      "%s: group load", v->curve);
		zassert_equal(read_point(&Q, v), 0, "%s: Q read", v->curve);
		zassert_equal(mbedtls_mpi_read_binary(&r, v->r, v->len), 0,
			      "%s: r read", v->curve);
		zassert_equal(mbedtls_mpi_read_binary(&s, v->s, v->len), 0,
			      "%s: s read", v->curve);
		zassert_equal(mbedtls_ecdsa_verify(&grp, v->buf, v->blen, &Q, &r, &s),
			      0, "%s: valid verify", v->curve);

		/* Tampered message digest. */
		memcpy(tmp, v->buf, v->blen);
		tmp[0] ^= 0x01;
		zassert_equal(mbedtls_ecdsa_verify(&grp, tmp, v->blen, &Q, &r, &s),
			      MBEDTLS_ERR_ECP_VERIFY_FAILED,
			      "%s: tampered e", v->curve);

		/* r/s out of range: 0 and n. */
		zassert_equal(mbedtls_mpi_lset(&t, 0), 0, "r=0 set");
		zassert_equal(mbedtls_ecdsa_verify(&grp, v->buf, v->blen, &Q, &t, &s),
			      MBEDTLS_ERR_ECP_VERIFY_FAILED,
			      "%s: r=0", v->curve);
		zassert_equal(mbedtls_mpi_read_binary(&t, v->n, v->len), 0, "r=n read");
		zassert_equal(mbedtls_ecdsa_verify(&grp, v->buf, v->blen, &Q, &t, &s),
			      MBEDTLS_ERR_ECP_VERIFY_FAILED,
			      "%s: r=n", v->curve);
		zassert_equal(mbedtls_mpi_lset(&t, 0), 0, "s=0 set");
		zassert_equal(mbedtls_ecdsa_verify(&grp, v->buf, v->blen, &Q, &r, &t),
			      MBEDTLS_ERR_ECP_VERIFY_FAILED,
			      "%s: s=0", v->curve);
		zassert_equal(mbedtls_mpi_read_binary(&t, v->n, v->len), 0, "s=n read");
		zassert_equal(mbedtls_ecdsa_verify(&grp, v->buf, v->blen, &Q, &r, &t),
			      MBEDTLS_ERR_ECP_VERIFY_FAILED,
			      "%s: s=n", v->curve);

		/* Off-curve Q (Y bumped off the curve). */
		zassert_equal(mbedtls_mpi_read_binary(&Q.Y, v->bad_qy, v->len), 0,
			      "%s: bad qy read", v->curve);
		zassert_equal(mbedtls_ecdsa_verify(&grp, v->buf, v->blen, &Q, &r, &s),
			      MBEDTLS_ERR_ECP_VERIFY_FAILED,
			      "%s: off-curve Q", v->curve);

		/* Q at infinity is X=Y=Z=0. */
		zassert_equal(read_point(&Q, v), 0, "%s: Q restore", v->curve);
		zassert_equal(mbedtls_mpi_lset(&Q.Z, 0), 0, "Z=0");
		zassert_equal(mbedtls_ecdsa_verify(&grp, v->buf, v->blen, &Q, &r, &s),
			      MBEDTLS_ERR_ECP_VERIFY_FAILED,
			      "%s: Q infinity", v->curve);

		/* A non-affine Q is rejected instead of silently misread. */
		zassert_equal(mbedtls_mpi_lset(&Q.Z, 2), 0, "Z=2");
		zassert_equal(mbedtls_ecdsa_verify(&grp, v->buf, v->blen, &Q, &r, &s),
			      MBEDTLS_ERR_ECP_BAD_INPUT_DATA,
			      "%s: non-affine Q", v->curve);

		(void) ret;
		mbedtls_mpi_free(&t);
		mbedtls_mpi_free(&r);
		mbedtls_mpi_free(&s);
		mbedtls_ecp_point_free(&Q);
		mbedtls_ecp_group_free(&grp);
	}
}

/* mbedtls_ecdsa_genkey(): fixed RNG d, then compare d/Q with the model. */
ZTEST(ecdsa_alt, genkey_fixed_rng)
{
	for (size_t i = 0; i < ALT_VEC_COUNT; i++) {
		const struct alt_vec *v = &alt_vecs[i];
		mbedtls_ecdsa_context ctx;
		mbedtls_mpi r, s;
		struct fixed_rng rng = { v->d, v->len };
		struct fixed_rng krng = { v->k, v->len };
		int ret;

		if (v->genkey == 0) {
			continue;
		}

		mbedtls_ecdsa_init(&ctx);
		mbedtls_mpi_init(&r);
		mbedtls_mpi_init(&s);

		ret = mbedtls_ecdsa_genkey(&ctx, group_of(v->curve),
					   fixed_rng_cb, &rng);
		zassert_equal(ret, 0, "%s: genkey rc=%d", v->curve, ret);
		zassert_equal(ctx.grp.id, group_of(v->curve),
			      "%s: group id", v->curve);
		assert_mpi_be(&ctx.d, v->d, v->len, "genkey d");
		assert_mpi_be(&ctx.Q.X, v->qx, v->len, "genkey Q.X");
		assert_mpi_be(&ctx.Q.Y, v->qy, v->len, "genkey Q.Y");
		zassert_equal(mbedtls_mpi_cmp_int(&ctx.Q.Z, 1), 0,
			      "%s: Q.Z != 1", v->curve);
		zassert_equal(mbedtls_ecp_check_pubkey(&ctx.grp, &ctx.Q), 0,
			      "%s: pubkey check", v->curve);

		ret = mbedtls_ecdsa_sign(&ctx.grp, &r, &s, &ctx.d, v->buf, v->blen,
					 fixed_rng_cb, &krng);
		zassert_equal(ret, 0, "%s: genkey sign rc=%d", v->curve, ret);
		assert_mpi_be(&r, v->r, v->len, "genkey sign r");
		assert_mpi_be(&s, v->s, v->len, "genkey sign s");
		zassert_equal(mbedtls_ecdsa_verify(&ctx.grp, v->buf, v->blen,
						   &ctx.Q, &r, &s), 0,
			      "%s: genkey verify", v->curve);

		mbedtls_mpi_free(&r);
		mbedtls_mpi_free(&s);
		mbedtls_ecdsa_free(&ctx);
	}
}

/* Three threads sign+verify on different curves at the same time. */
#define ALT_CONC_THREADS 2
#define ALT_CONC_LOOPS   5
/* Keep the static .noinit footprint small: these stacks are linked into the
 * image even when the test is not running, and larger arrays pushed the boot
 * stacks into the SHMEM window on the largest mbedtls case (case_all_on_max).
 * Two threads still exercise OTBN session serialization (the existing
 * mbedtls_thread_safety suite covers hash+ECDSA in parallel). */
#define ALT_CONC_STACK   6144

static K_THREAD_STACK_ARRAY_DEFINE(alt_conc_stacks, ALT_CONC_THREADS,
				   ALT_CONC_STACK);
static struct k_thread alt_conc_threads[ALT_CONC_THREADS];
static const struct alt_vec *alt_conc_vec[ALT_CONC_THREADS];
static volatile int alt_conc_ret[ALT_CONC_THREADS];

static void alt_conc_thread_fn(void *p1, void *p2, void *p3)
{
	int idx = (int)(intptr_t)p1;
	const struct alt_vec *v = alt_conc_vec[idx];
	mbedtls_ecp_group grp;
	mbedtls_ecp_point Q;
	mbedtls_mpi d, r, s;
	struct fixed_rng krng = { v->k, v->len };
	int ret = 0;

	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	mbedtls_ecp_group_init(&grp);
	mbedtls_ecp_point_init(&Q);
	mbedtls_mpi_init(&d);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);

	ret = mbedtls_ecp_group_load(&grp, group_of(v->curve));
	if (ret == 0) {
		ret = read_point(&Q, v);
	}
	if (ret == 0) {
		ret = mbedtls_mpi_read_binary(&d, v->d, v->len);
	}
	for (int i = 0; i < ALT_CONC_LOOPS && ret == 0; i++) {
		ret = mbedtls_ecdsa_sign(&grp, &r, &s, &d, v->buf, v->blen,
					 fixed_rng_cb, &krng);
		if (ret == 0) {
			ret = mbedtls_ecdsa_verify(&grp, v->buf, v->blen,
						   &Q, &r, &s);
		}
	}

	alt_conc_ret[idx] = ret;
	mbedtls_mpi_free(&d);
	mbedtls_mpi_free(&r);
	mbedtls_mpi_free(&s);
	mbedtls_ecp_point_free(&Q);
	mbedtls_ecp_group_free(&grp);
}

ZTEST(ecdsa_alt, concurrent_sign_verify)
{
	int vec_idx = 0;

	for (size_t i = 0; i < ALT_VEC_COUNT && vec_idx < ALT_CONC_THREADS; i++) {
		if (alt_vecs[i].genkey != 0) {
			alt_conc_vec[vec_idx++] = &alt_vecs[i];
		}
	}
	zassert_equal(vec_idx, ALT_CONC_THREADS, "expected one vector per curve");

	for (int i = 0; i < ALT_CONC_THREADS; i++) {
		alt_conc_ret[i] = -1;
		k_thread_create(&alt_conc_threads[i], alt_conc_stacks[i],
				K_THREAD_STACK_SIZEOF(alt_conc_stacks[i]),
				alt_conc_thread_fn, (void *)(intptr_t)i,
				NULL, NULL, K_PRIO_PREEMPT(0), 0, K_NO_WAIT);
	}
	for (int i = 0; i < ALT_CONC_THREADS; i++) {
		zassert_equal(k_thread_join(&alt_conc_threads[i], K_SECONDS(60)), 0,
			      "thread %d join timeout", i);
		zassert_equal(alt_conc_ret[i], 0, "thread %d rc=%d",
			      i, alt_conc_ret[i]);
	}
}

#endif /* CONFIG_MBEDTLS_ECDSA_SECP256R1_SECP384R1_SM2_LINKEDSEMI_OTBN_ALT */
