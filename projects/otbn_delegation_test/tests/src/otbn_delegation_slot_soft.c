/*
 * Copyright (c) 2026 LinkedSemi
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * OTBN ECDSA delegation -- OTBN thread lock and slot/ECDSA callback takeover
 * (case_slot_soft_fallback).
 *
 * Covers two pieces added for the delegation server:
 *   p01_thread_lock_nesting (server): ls_otbn_thread_lock() takes one extra
 *       level of the recursive otbn_lock; a multi-acquire local OTBN sign and
 *       explicit inner session acquire/release pairs run on top of it without
 *       contending, and unlock still restores the plain contract (reentrant
 *       session acquire outside the thread lock is rejected).
 *   p02_thread_lock_waits (server): while the thread lock is held, another
 *       thread's ls_otbn_session_acquire() keeps waiting on the mutex with its
 *       own timeout (not refused immediately); it gets the session after the
 *       thread lock is released.
 *   p03_slot_soft_fallback (both): the server registers the shared sign
 *       callback with ls_otbn_deleg_server_ecdsa_key_slot_sign_cb_register().
 *       While a local thread holds the OTBN, cpu2's slot signing requests run
 *       the callback directly (no OTBN thread lock wait) with the
 *       mbedtls_ecdsa_sign arguments. The client asserts the exact marker
 *       signature for both the plain (SIGN_SLOT) and client-nonce
 *       (SIGN_SLOT_RNG) ops and that each response is immediate; the server
 *       asserts the callback was called for both ops on slot 0.
 *   p05_ecdsa_soft_callbacks (both): the server registers the shared
 *       genkey/sign/verify callbacks with ls_otbn_deleg_server_ecdsa_{genkey,
 *       sign,verify}_cb_register(); while it holds the local OTBN the client
 *       exercises plain and RNG variants of genkey and sign plus
 *       valid/invalid verify and asserts the marker results.
 *   p06_callback_takeover_and_hw_path (server): with callbacks registered and
 *       the OTBN free, every ECDSA/slot handler calls its callback directly
 *       (all 7 ops, no hardware); after unregistering all callbacks the same
 *       7 ops run the hardware path with no callback calls, and a held OTBN
 *       returns LS_OTBN_ERR_TIMEOUT at the default timeout (client SKIPs).
 *
 * The callbacks are scoped to this case's server image: only the server TU
 * registers them.
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include "mbedtls/bignum.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/ecp.h"

#include "ls_otbn_err.h"
#include "mbedtls_otbn_ecdsa_mbox.h"
#include "mbedtls_otbn_ecdsa_slot_mbox.h"
#include "ztest_glue.h"

#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT)
#include "ls_otbn_delegation.h"
#include "otbn_delegation.h"
#define PT_IS_CLIENT 1
#else
#include "ls_otbn_config.h"
#include "ls_otbn_delegation.h"
#include "otbn_delegation.h"
#define PT_IS_CLIENT 0
#endif

#define PT_SLOT_P256 0u
#define PT_CURVE_LEN 32u
#define PT_HOLD_MS 8000
#define PT_SLOT_SEARCH_MS 12000
#define PT_EC_SEARCH_MS 15000
/* Upper bound for a single callback-served slot round trip while the server
 * holds the OTBN. Well below the server default lock timeout (1000 ms in
 * target.conf), so exceeding it would mean the handler waited for the lock. */
#define PT_CALLBACK_MAX_MS 500u

/* Marker bytes the callbacks write into outputs; distinct from any real
 * signature/key the OTBN path would produce. */
#define PT_MARKER_R_BASE 0xA1u
#define PT_MARKER_S_BASE 0x5Cu
#define PT_EC_GEN_PRIV_BASE 0x31u
#define PT_EC_PUBX_BASE 0x41u
#define PT_EC_PUBY_BASE 0x51u
#define PT_EC_SIGN_R_BASE 0x61u
#define PT_EC_SIGN_S_BASE 0x71u
#define PT_EC_FIXED_RNG_BASE 0x81u
#define PT_EC_QX_BASE 0x11u
#define PT_EC_QY_BASE 0x21u
#define PT_EC_ERR_CUSTOM_BASE 0xB1u
#define PT_EC_ERR_BACKEND_BASE 0xC1u

static const uint8_t pt_hash[32] = {
	0xBA, 0x78, 0x16, 0xBF, 0x8F, 0x01, 0xCF, 0xEA,
	0x41, 0x41, 0x40, 0xDE, 0x5D, 0xAE, 0x22, 0x23,
	0xB0, 0x03, 0x61, 0xA3, 0x96, 0x17, 0x7A, 0x9C,
	0xB4, 0x10, 0xFF, 0x61, 0xF2, 0x00, 0x15, 0xAD,
};

static int __maybe_unused pt_rng(void *ctx, unsigned char *out, size_t len)
{
	static uint32_t s = 0x2468ACE1u;

	(void)ctx;
	for (size_t i = 0; i < len; i++) {
		s = s * 1103515245u + 12345u;
		out[i] = (uint8_t)(s >> 16);
	}
	return 0;
}

#if PT_IS_CLIENT

static bool pt_is_marker(const uint8_t *buf, size_t len, uint8_t base)
{
	for (size_t i = 0; i < len; i++) {
		if (buf[i] != (uint8_t)(base + i)) {
			return false;
		}
	}
	return true;
}

static int pt_fixed_rng(void *ctx, unsigned char *out, size_t len)
{
	(void)ctx;
	for (size_t i = 0; i < len; i++) {
		out[i] = (uint8_t)(PT_EC_FIXED_RNG_BASE + i);
	}
	return 0;
}

static void pt_ec_ctx_init(mbedtls_ecdsa_context *ctx)
{
	mbedtls_ecp_group_init(&ctx->private_grp);
	mbedtls_ecp_point_init(&ctx->private_Q);
	mbedtls_mpi_init(&ctx->private_d);
}

static void pt_ec_ctx_free(mbedtls_ecdsa_context *ctx)
{
	mbedtls_ecp_group_free(&ctx->private_grp);
	mbedtls_ecp_point_free(&ctx->private_Q);
	mbedtls_mpi_free(&ctx->private_d);
}

static bool pt_ec_check_genkey(bool with_rng)
{
	mbedtls_ecdsa_context ctx;
	uint8_t priv[PT_CURVE_LEN];
	uint8_t pubx[PT_CURVE_LEN];
	uint8_t puby[PT_CURVE_LEN];
	int rc;

	pt_ec_ctx_init(&ctx);
	rc = mbedtls_ls_otbn_ecdsa_genkey(&ctx, MBEDTLS_ECP_DP_SECP256R1,
					  with_rng ? pt_fixed_rng : NULL, NULL);
	if (rc == 0) {
		rc = mbedtls_mpi_write_binary_le(&ctx.private_d, priv, sizeof(priv));
	}
	if (rc == 0) {
		rc = mbedtls_mpi_write_binary_le(&ctx.private_Q.private_X,
						 pubx, sizeof(pubx));
	}
	if (rc == 0) {
		rc = mbedtls_mpi_write_binary_le(&ctx.private_Q.private_Y,
						 puby, sizeof(puby));
	}
	pt_ec_ctx_free(&ctx);

	return rc == 0 &&
	       pt_is_marker(priv, sizeof(priv), PT_EC_GEN_PRIV_BASE) &&
	       pt_is_marker(pubx, sizeof(pubx), PT_EC_PUBX_BASE) &&
	       pt_is_marker(puby, sizeof(puby), PT_EC_PUBY_BASE);
}

static bool pt_ec_check_sign(bool with_rng)
{
	mbedtls_ecp_group grp;
	mbedtls_mpi d, r, s;
	uint8_t r_raw[PT_CURVE_LEN];
	uint8_t s_raw[PT_CURVE_LEN];
	int rc;

	mbedtls_ecp_group_init(&grp);
	mbedtls_mpi_init(&d);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);

	rc = mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP256R1);
	if (rc == 0) {
		rc = mbedtls_mpi_lset(&d, 1);
	}
	if (rc == 0) {
		rc = mbedtls_ls_otbn_ecdsa_sign(&grp, &r, &s, &d,
						pt_hash, sizeof(pt_hash),
						with_rng ? pt_fixed_rng : NULL,
						NULL);
	}
	if (rc == 0) {
		rc = mbedtls_mpi_write_binary_le(&r, r_raw, sizeof(r_raw));
	}
	if (rc == 0) {
		rc = mbedtls_mpi_write_binary_le(&s, s_raw, sizeof(s_raw));
	}

	mbedtls_mpi_free(&s);
	mbedtls_mpi_free(&r);
	mbedtls_mpi_free(&d);
	mbedtls_ecp_group_free(&grp);

	return rc == 0 &&
	       pt_is_marker(r_raw, sizeof(r_raw), PT_EC_SIGN_R_BASE) &&
	       pt_is_marker(s_raw, sizeof(s_raw), PT_EC_SIGN_S_BASE);
}

/* mode: 0 = invalid (r=0), 1 = valid marker, 2 = custom LS_OTBN_ERR_RNG,
 * 3 = backend MBEDTLS_ERR_ECP_INVALID_KEY. */
static bool pt_ec_check_verify(int mode)
{
	mbedtls_ecp_group grp;
	mbedtls_ecp_point Q;
	mbedtls_mpi r, s;
	uint8_t qx_raw[PT_CURVE_LEN];
	uint8_t qy_raw[PT_CURVE_LEN];
	uint8_t r_raw[PT_CURVE_LEN];
	uint8_t s_raw[PT_CURVE_LEN];
	int expect;
	int rc;

	for (size_t i = 0; i < PT_CURVE_LEN; i++) {
		qx_raw[i] = (uint8_t)(PT_EC_QX_BASE + i);
		qy_raw[i] = (uint8_t)(PT_EC_QY_BASE + i);
		s_raw[i] = (uint8_t)(PT_EC_SIGN_S_BASE + i);
		if (mode == 0) {
			r_raw[i] = 0;
		} else if (mode == 1) {
			r_raw[i] = (uint8_t)(PT_EC_SIGN_R_BASE + i);
		} else if (mode == 2) {
			r_raw[i] = (uint8_t)(PT_EC_ERR_CUSTOM_BASE + i);
		} else {
			r_raw[i] = (uint8_t)(PT_EC_ERR_BACKEND_BASE + i);
		}
	}
	if (mode == 0) {
		expect = MBEDTLS_ERR_ECP_VERIFY_FAILED;
	} else if (mode == 1) {
		expect = 0;
	} else if (mode == 2) {
		expect = MBEDTLS_ERR_ECP_RANDOM_FAILED;
	} else {
		expect = MBEDTLS_ERR_ECP_INVALID_KEY;
	}

	mbedtls_ecp_group_init(&grp);
	mbedtls_ecp_point_init(&Q);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);

	rc = mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP256R1);
	if (rc == 0) {
		rc = mbedtls_mpi_read_binary_le(&Q.private_X, qx_raw, sizeof(qx_raw));
	}
	if (rc == 0) {
		rc = mbedtls_mpi_read_binary_le(&Q.private_Y, qy_raw, sizeof(qy_raw));
	}
	if (rc == 0) {
		rc = mbedtls_mpi_lset(&Q.private_Z, 1);
	}
	if (rc == 0) {
		rc = mbedtls_mpi_read_binary_le(&r, r_raw, sizeof(r_raw));
	}
	if (rc == 0) {
		rc = mbedtls_mpi_read_binary_le(&s, s_raw, sizeof(s_raw));
	}
	if (rc == 0) {
		rc = mbedtls_ls_otbn_ecdsa_verify(&grp, pt_hash, sizeof(pt_hash),
						  &Q, &r, &s);
	}

	mbedtls_mpi_free(&s);
	mbedtls_mpi_free(&r);
	mbedtls_ecp_point_free(&Q);
	mbedtls_ecp_group_free(&grp);

	return rc == expect;
}

static int pt_slot_sign(uint32_t slot, bool with_rng,
			uint8_t *r_out, uint8_t *s_out)
{
	mbedtls_ecp_group grp;
	mbedtls_mpi r, s;
	int rc;

	mbedtls_ecp_group_init(&grp);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);

	rc = mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP256R1);
	if (rc == 0) {
		rc = mbedtls_ls_otbn_ecdsa_sign_slot(&grp, &r, &s, slot,
						     pt_hash, sizeof(pt_hash),
						     with_rng ? pt_fixed_rng : NULL,
						     NULL);
	}
	if (rc == 0) {
		rc = mbedtls_mpi_write_binary_le(&r, r_out, PT_CURVE_LEN);
	}
	if (rc == 0) {
		rc = mbedtls_mpi_write_binary_le(&s, s_out, PT_CURVE_LEN);
	}

	mbedtls_mpi_free(&r);
	mbedtls_mpi_free(&s);
	mbedtls_ecp_group_free(&grp);
	return rc;
}

#else /* server */

static bool pt_is_marker(const uint8_t *buf, size_t len, uint8_t base)
{
	for (size_t i = 0; i < len; i++) {
		if (buf[i] != (uint8_t)(base + i)) {
			return false;
		}
	}
	return true;
}

static void pt_fill_marker(uint8_t *buf, size_t len, uint8_t base)
{
	for (size_t i = 0; i < len; i++) {
		buf[i] = (uint8_t)(base + i);
	}
}

static volatile bool pt_soft_hook_armed;
static volatile uint32_t pt_soft_hook_calls;
static volatile uint32_t pt_soft_hook_last_slot;

/*
 * Application sign callback (shared by all slots). It only answers when p03
 * arms it; otherwise it returns timeout (same as when the application does not
 * register a callback), so the server-side p01/p02 items do not accidentally
 * satisfy a slot request.
 */
static int pt_slot_soft_sign(
	mbedtls_ecp_group *grp,
	mbedtls_mpi *r, mbedtls_mpi *s,
	const mbedtls_mpi *d,
	const unsigned char *buf, size_t blen,
	int (*f_rng)(void *, unsigned char *, size_t), void *p_rng)
{
	mbedtls_ecp_group_id key_gid;
	const uint8_t *key_d;
	size_t key_len;
	mbedtls_mpi expected;
	uint8_t r_raw[PT_CURVE_LEN];
	uint8_t s_raw[PT_CURVE_LEN];
	int rc;

	if (!pt_soft_hook_armed) {
		return LS_OTBN_ERR_TIMEOUT;
	}
	if (grp == NULL || r == NULL || s == NULL || d == NULL ||
	    buf == NULL || blen != PT_CURVE_LEN ||
	    memcmp(buf, pt_hash, PT_CURVE_LEN) != 0 ||
	    grp->id != MBEDTLS_ECP_DP_SECP256R1 || f_rng == NULL) {
		return LS_OTBN_ERR_PROTO;
	}
	rc = ls_otbn_ecdsa_key_slot_get(PT_SLOT_P256, &key_gid, &key_d, &key_len);
	if (rc != 0 || key_d == NULL || key_gid != grp->id ||
	    key_len != PT_CURVE_LEN) {
		return LS_OTBN_ERR_PROTO;
	}
	mbedtls_mpi_init(&expected);
	rc = mbedtls_mpi_read_binary_le(&expected, key_d, key_len);
	if (rc == 0 && mbedtls_mpi_cmp_mpi(&expected, d) != 0) {
		rc = LS_OTBN_ERR_PROTO;
	}
	mbedtls_mpi_free(&expected);
	if (rc != 0) {
		return rc;
	}
	if (p_rng != NULL) {
		uint8_t nonce[PT_CURVE_LEN];

		rc = f_rng(p_rng, nonce, sizeof(nonce));
		if (rc != 0 ||
		    !pt_is_marker(nonce, sizeof(nonce), PT_EC_FIXED_RNG_BASE)) {
			return LS_OTBN_ERR_PROTO;
		}
	}

	pt_fill_marker(r_raw, sizeof(r_raw), PT_MARKER_R_BASE);
	pt_fill_marker(s_raw, sizeof(s_raw), PT_MARKER_S_BASE);
	rc = mbedtls_mpi_read_binary_le(r, r_raw, sizeof(r_raw));
	if (rc == 0) {
		rc = mbedtls_mpi_read_binary_le(s, s_raw, sizeof(s_raw));
	}
	if (rc != 0) {
		return rc;
	}

	pt_soft_hook_last_slot = PT_SLOT_P256;
	pt_soft_hook_calls++;
	return 0;
}

static int pt_sign_once(void)
{
	mbedtls_ecp_group grp;
	mbedtls_mpi r, s, d;
	int rc;

	mbedtls_ecp_group_init(&grp);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);
	mbedtls_mpi_init(&d);

	rc = mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP256R1);
	if (rc == 0) {
		rc = mbedtls_mpi_lset(&d, 1);
	}
	if (rc == 0) {
		rc = mbedtls_ecdsa_sign(&grp, &r, &s, &d,
					pt_hash, sizeof(pt_hash),
					pt_rng, NULL);
	}

	mbedtls_mpi_free(&d);
	mbedtls_mpi_free(&s);
	mbedtls_mpi_free(&r);
	mbedtls_ecp_group_free(&grp);
	return rc;
}

struct pt_wait_ctx {
	struct k_sem *done;
	otbn_timeout_ms timeout_ms;
	int rc;
	int64_t elapsed_ms;
};

static void pt_waiter_thread(void *p1, void *p2, void *p3)
{
	struct pt_wait_ctx *ctx = p1;
	int64_t t0;

	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	t0 = k_uptime_get();
	ctx->rc = ls_otbn_session_acquire(OTBN_FIRMWARE_ECC_P256_POINTOPS,
					  ctx->timeout_ms);
	ctx->elapsed_ms = k_uptime_get() - t0;
	if (ctx->rc == 0) {
		(void)ls_otbn_session_release();
	}
	k_sem_give(ctx->done);
}

static void pt_lock_waiter_thread(void *p1, void *p2, void *p3)
{
	struct pt_wait_ctx *ctx = p1;
	int64_t t0;

	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	t0 = k_uptime_get();
	ctx->rc = ls_otbn_thread_lock(ctx->timeout_ms);
	ctx->elapsed_ms = k_uptime_get() - t0;
	if (ctx->rc == 0) {
		(void)ls_otbn_thread_unlock();
	}
	k_sem_give(ctx->done);
}

#define PT_WAITERS 5
static struct k_sem pt_wait_sem[PT_WAITERS];
static struct k_thread pt_wait_thread[PT_WAITERS];
static K_THREAD_STACK_ARRAY_DEFINE(pt_wait_stk, PT_WAITERS, 4096);

static struct k_sem pt_soft_holder_done;
static int pt_soft_holder_rc;

static void pt_soft_hold_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	pt_soft_holder_rc = ls_otbn_session_acquire(
		OTBN_FIRMWARE_ECC_P256_POINTOPS, 5000);
	if (pt_soft_holder_rc == 0) {
		k_msleep(PT_HOLD_MS);
		int rel = ls_otbn_session_release();

		if (rel != 0) {
			pt_soft_holder_rc = rel;
		}
	}
	k_sem_give(&pt_soft_holder_done);
}

static volatile bool pt_ec_armed;
static volatile uint32_t pt_ec_bad_args;
static volatile uint32_t pt_ec_gen_plain_calls;
static volatile uint32_t pt_ec_gen_rng_calls;
static volatile uint32_t pt_ec_sign_plain_calls;
static volatile uint32_t pt_ec_sign_rng_calls;
static volatile uint32_t pt_ec_verify_ok_calls;
static volatile uint32_t pt_ec_verify_bad_calls;
static volatile uint32_t pt_ec_verify_custom_calls;
static volatile uint32_t pt_ec_verify_backend_calls;

static int pt_ec_genkey_cb(mbedtls_ecdsa_context *ctx,
			   mbedtls_ecp_group_id gid,
			   int (*f_rng)(void *, unsigned char *, size_t),
			   void *p_rng)
{
	uint8_t seed[PT_CURVE_LEN];
	uint8_t priv[PT_CURVE_LEN];
	uint8_t pubx[PT_CURVE_LEN];
	uint8_t puby[PT_CURVE_LEN];
	int rc;

	if (!pt_ec_armed) {
		return LS_OTBN_ERR_TIMEOUT;
	}
	if (ctx == NULL || gid != MBEDTLS_ECP_DP_SECP256R1 || f_rng == NULL) {
		pt_ec_bad_args++;
		return LS_OTBN_ERR_PROTO;
	}
	if (p_rng == NULL) {
		pt_ec_gen_plain_calls++;
	} else {
		rc = f_rng(p_rng, seed, sizeof(seed));
		if (rc != 0 ||
		    !pt_is_marker(seed, sizeof(seed), PT_EC_FIXED_RNG_BASE)) {
			pt_ec_bad_args++;
			return LS_OTBN_ERR_PROTO;
		}
		pt_ec_gen_rng_calls++;
	}

	pt_fill_marker(priv, sizeof(priv), PT_EC_GEN_PRIV_BASE);
	pt_fill_marker(pubx, sizeof(pubx), PT_EC_PUBX_BASE);
	pt_fill_marker(puby, sizeof(puby), PT_EC_PUBY_BASE);
	rc = mbedtls_mpi_read_binary_le(&ctx->private_d, priv, sizeof(priv));
	if (rc == 0) {
		rc = mbedtls_mpi_read_binary_le(&ctx->private_Q.private_X,
						pubx, sizeof(pubx));
	}
	if (rc == 0) {
		rc = mbedtls_mpi_read_binary_le(&ctx->private_Q.private_Y,
						puby, sizeof(puby));
	}
	if (rc != 0) {
		return rc;
	}
	(void)mbedtls_mpi_lset(&ctx->private_Q.private_Z, 1);
	return 0;
}

static int pt_ec_sign_cb(mbedtls_ecp_group *grp,
			 mbedtls_mpi *r, mbedtls_mpi *s,
			 const mbedtls_mpi *d,
			 const unsigned char *buf, size_t blen,
			 int (*f_rng)(void *, unsigned char *, size_t),
			 void *p_rng)
{
	uint8_t nonce[PT_CURVE_LEN];
	uint8_t r_raw[PT_CURVE_LEN];
	uint8_t s_raw[PT_CURVE_LEN];
	int rc;

	if (!pt_ec_armed) {
		return LS_OTBN_ERR_TIMEOUT;
	}
	if (grp == NULL || r == NULL || s == NULL || d == NULL ||
	    buf == NULL || blen != PT_CURVE_LEN ||
	    memcmp(buf, pt_hash, PT_CURVE_LEN) != 0 ||
	    grp->id != MBEDTLS_ECP_DP_SECP256R1 || f_rng == NULL ||
	    mbedtls_mpi_cmp_int(d, 1) != 0) {
		pt_ec_bad_args++;
		return LS_OTBN_ERR_PROTO;
	}
	if (p_rng == NULL) {
		pt_ec_sign_plain_calls++;
	} else {
		rc = f_rng(p_rng, nonce, sizeof(nonce));
		if (rc != 0 ||
		    !pt_is_marker(nonce, sizeof(nonce), PT_EC_FIXED_RNG_BASE)) {
			pt_ec_bad_args++;
			return LS_OTBN_ERR_PROTO;
		}
		pt_ec_sign_rng_calls++;
	}

	pt_fill_marker(r_raw, sizeof(r_raw), PT_EC_SIGN_R_BASE);
	pt_fill_marker(s_raw, sizeof(s_raw), PT_EC_SIGN_S_BASE);
	rc = mbedtls_mpi_read_binary_le(r, r_raw, sizeof(r_raw));
	if (rc == 0) {
		rc = mbedtls_mpi_read_binary_le(s, s_raw, sizeof(s_raw));
	}
	return rc;
}

static int pt_ec_verify_cb(mbedtls_ecp_group *grp,
			   const unsigned char *buf, size_t blen,
			   const mbedtls_ecp_point *Q,
			   const mbedtls_mpi *r, const mbedtls_mpi *s)
{
	uint8_t qx[PT_CURVE_LEN];
	uint8_t qy[PT_CURVE_LEN];
	uint8_t sr[PT_CURVE_LEN];
	uint8_t rr[PT_CURVE_LEN];
	bool r_zero = true;
	int rc;

	if (!pt_ec_armed) {
		return LS_OTBN_ERR_TIMEOUT;
	}
	if (grp == NULL || buf == NULL || blen != PT_CURVE_LEN ||
	    memcmp(buf, pt_hash, PT_CURVE_LEN) != 0 ||
	    Q == NULL || r == NULL || s == NULL ||
	    grp->id != MBEDTLS_ECP_DP_SECP256R1) {
		pt_ec_bad_args++;
		return LS_OTBN_ERR_PROTO;
	}
	rc = mbedtls_mpi_write_binary_le(&Q->private_X, qx, sizeof(qx));
	if (rc == 0) {
		rc = mbedtls_mpi_write_binary_le(&Q->private_Y, qy, sizeof(qy));
	}
	if (rc == 0) {
		rc = mbedtls_mpi_write_binary_le(s, sr, sizeof(sr));
	}
	if (rc == 0) {
		rc = mbedtls_mpi_write_binary_le(r, rr, sizeof(rr));
	}
	if (rc != 0) {
		pt_ec_bad_args++;
		return LS_OTBN_ERR_PROTO;
	}
	if (!pt_is_marker(qx, sizeof(qx), PT_EC_QX_BASE) ||
	    !pt_is_marker(qy, sizeof(qy), PT_EC_QY_BASE) ||
	    !pt_is_marker(sr, sizeof(sr), PT_EC_SIGN_S_BASE)) {
		pt_ec_bad_args++;
		return LS_OTBN_ERR_PROTO;
	}
	for (size_t i = 0; i < sizeof(rr); i++) {
		if (rr[i] != 0) {
			r_zero = false;
			break;
		}
	}
	if (r_zero) {
		pt_ec_verify_bad_calls++;
		return MBEDTLS_ERR_ECP_VERIFY_FAILED;
	}
	if (pt_is_marker(rr, sizeof(rr), PT_EC_SIGN_R_BASE)) {
		pt_ec_verify_ok_calls++;
		return 0;
	}
	if (pt_is_marker(rr, sizeof(rr), PT_EC_ERR_CUSTOM_BASE)) {
		pt_ec_verify_custom_calls++;
		return LS_OTBN_ERR_RNG;
	}
	if (pt_is_marker(rr, sizeof(rr), PT_EC_ERR_BACKEND_BASE)) {
		pt_ec_verify_backend_calls++;
		return MBEDTLS_ERR_ECP_INVALID_KEY;
	}
	pt_ec_bad_args++;
	return LS_OTBN_ERR_PROTO;
}

/* ---- p06 hardware-path helpers (server only) ---- */

#define PT_DISP_BUF_LEN 128

static uint8_t pt_priv_buf[PT_DISP_BUF_LEN] __aligned(CONFIG_DCACHE_LINE_SIZE);
static uint8_t pt_pub_buf[PT_DISP_BUF_LEN] __aligned(CONFIG_DCACHE_LINE_SIZE);
static uint8_t pt_seed_buf[PT_DISP_BUF_LEN] __aligned(CONFIG_DCACHE_LINE_SIZE);
static uint8_t pt_hash_buf[PT_DISP_BUF_LEN] __aligned(CONFIG_DCACHE_LINE_SIZE);
static uint8_t pt_r_buf[PT_DISP_BUF_LEN] __aligned(CONFIG_DCACHE_LINE_SIZE);
static uint8_t pt_s_buf[PT_DISP_BUF_LEN] __aligned(CONFIG_DCACHE_LINE_SIZE);
static uint8_t pt_slot_buf[PT_DISP_BUF_LEN] __aligned(CONFIG_DCACHE_LINE_SIZE);

static int pt_disp_genkey(bool with_seed)
{
	struct otbn_delegate_params req = {0};
	struct otbn_delegate_params reply = {0};
	int rc;

	memset(pt_priv_buf, 0, sizeof(pt_priv_buf));
	memset(pt_pub_buf, 0, sizeof(pt_pub_buf));
	memset(pt_seed_buf, 0, sizeof(pt_seed_buf));
	/* Seed bytes accepted by both the callback (expects the fixed marker)
	 * and the hardware path (any non-zero scalar-sized seed). */
	pt_fill_marker(pt_seed_buf, PT_CURVE_LEN, PT_EC_FIXED_RNG_BASE);
	otbn_deleg_cache_flush(pt_priv_buf, sizeof(pt_priv_buf));
	otbn_deleg_cache_flush(pt_pub_buf, sizeof(pt_pub_buf));
	otbn_deleg_cache_flush(pt_seed_buf, sizeof(pt_seed_buf));

	req.op = with_seed ? OTBN_DELEG_OP_MBEDTLS_ECDSA_GENKEY_RNG
			   : OTBN_DELEG_OP_MBEDTLS_ECDSA_GENKEY;
	req.arg[0] = (uint32_t)MBEDTLS_ECP_DP_SECP256R1;
	req.data[0] = pt_priv_buf;
	req.data[1] = pt_pub_buf;
	if (with_seed) {
		req.data[2] = pt_seed_buf;
	}
	rc = otbn_deleg_server_dispatch(&req, &reply);
	otbn_deleg_cache_invd(pt_priv_buf, sizeof(pt_priv_buf));
	otbn_deleg_cache_invd(pt_pub_buf, sizeof(pt_pub_buf));
	return rc;
}

static int pt_disp_sign(bool with_rng)
{
	struct otbn_delegate_params req = {0};
	struct otbn_delegate_params reply = {0};
	int rc;

	memset(pt_hash_buf, 0, sizeof(pt_hash_buf));
	memcpy(pt_hash_buf, pt_hash, sizeof(pt_hash));
	memset(pt_r_buf, 0, sizeof(pt_r_buf));
	memset(pt_s_buf, 0, sizeof(pt_s_buf));
	/* Nonce bytes accepted by both the callback (expects the fixed marker)
	 * and the hardware path (any non-zero scalar-sized nonce). */
	pt_fill_marker(pt_r_buf, PT_CURVE_LEN, PT_EC_FIXED_RNG_BASE);
	otbn_deleg_cache_flush(pt_priv_buf, sizeof(pt_priv_buf));
	otbn_deleg_cache_flush(pt_hash_buf, sizeof(pt_hash_buf));
	otbn_deleg_cache_flush(pt_r_buf, sizeof(pt_r_buf));
	otbn_deleg_cache_flush(pt_s_buf, sizeof(pt_s_buf));

	req.op = with_rng ? OTBN_DELEG_OP_MBEDTLS_ECDSA_SIGN_RNG
			  : OTBN_DELEG_OP_MBEDTLS_ECDSA_SIGN;
	req.arg[0] = (uint32_t)MBEDTLS_ECP_DP_SECP256R1;
	req.arg[1] = sizeof(pt_hash);
	req.data[0] = pt_priv_buf;
	req.data[1] = pt_hash_buf;
	req.data[2] = pt_r_buf;
	req.data[3] = pt_s_buf;
	rc = otbn_deleg_server_dispatch(&req, &reply);
	otbn_deleg_cache_invd(pt_r_buf, sizeof(pt_r_buf));
	otbn_deleg_cache_invd(pt_s_buf, sizeof(pt_s_buf));
	return rc;
}

static int pt_disp_verify(void)
{
	struct otbn_delegate_params req = {0};
	struct otbn_delegate_params reply = {0};

	otbn_deleg_cache_flush(pt_pub_buf, sizeof(pt_pub_buf));
	otbn_deleg_cache_flush(pt_hash_buf, sizeof(pt_hash_buf));
	otbn_deleg_cache_flush(pt_r_buf, sizeof(pt_r_buf));
	otbn_deleg_cache_flush(pt_s_buf, sizeof(pt_s_buf));

	req.op = OTBN_DELEG_OP_MBEDTLS_ECDSA_VERIFY;
	req.arg[0] = (uint32_t)MBEDTLS_ECP_DP_SECP256R1;
	req.arg[1] = sizeof(pt_hash);
	req.data[0] = pt_pub_buf;
	req.data[1] = pt_hash_buf;
	req.data[2] = pt_r_buf;
	req.data[3] = pt_s_buf;
	return otbn_deleg_server_dispatch(&req, &reply);
}

static int pt_disp_slot(bool with_rng)
{
	struct otbn_delegate_params req = {0};
	struct otbn_delegate_params reply = {0};
	uint32_t slot_id = PT_SLOT_P256;
	int rc;

	memset(pt_slot_buf, 0, sizeof(pt_slot_buf));
	memcpy(pt_slot_buf, &slot_id, sizeof(slot_id));
	memset(pt_hash_buf, 0, sizeof(pt_hash_buf));
	memcpy(pt_hash_buf, pt_hash, sizeof(pt_hash));
	memset(pt_r_buf, 0, sizeof(pt_r_buf));
	memset(pt_s_buf, 0, sizeof(pt_s_buf));
	/* Nonce accepted by the slot callback (fixed marker) and valid for the
	 * hardware path; also covers plain SIGN_SLOT where it becomes r output. */
	pt_fill_marker(pt_r_buf, PT_CURVE_LEN, PT_EC_FIXED_RNG_BASE);
	otbn_deleg_cache_flush(pt_slot_buf, sizeof(pt_slot_buf));
	otbn_deleg_cache_flush(pt_hash_buf, sizeof(pt_hash_buf));
	otbn_deleg_cache_flush(pt_r_buf, sizeof(pt_r_buf));
	otbn_deleg_cache_flush(pt_s_buf, sizeof(pt_s_buf));

	req.op = with_rng ? OTBN_DELEG_OP_MBEDTLS_ECDSA_SIGN_SLOT_RNG
			  : OTBN_DELEG_OP_MBEDTLS_ECDSA_SIGN_SLOT;
	req.arg[0] = (uint32_t)MBEDTLS_ECP_DP_SECP256R1;
	req.arg[1] = sizeof(pt_hash);
	req.data[0] = pt_slot_buf;
	req.data[1] = pt_hash_buf;
	req.data[2] = pt_r_buf;
	req.data[3] = pt_s_buf;
	rc = otbn_deleg_server_dispatch(&req, &reply);
	otbn_deleg_cache_invd(pt_r_buf, sizeof(pt_r_buf));
	otbn_deleg_cache_invd(pt_s_buf, sizeof(pt_s_buf));
	return rc;
}

static struct k_sem pt_unreg_hold_ready;
static struct k_sem pt_unreg_hold_release;
static struct k_sem pt_unreg_hold_done;
static int pt_unreg_hold_rc;

static void pt_unreg_holder_thread(void *p1, void *p2, void *p3)
{
	int rel;

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	pt_unreg_hold_rc = ls_otbn_session_acquire(
		OTBN_FIRMWARE_ECC_P256_POINTOPS, 5000);
	if (pt_unreg_hold_rc == 0) {
		k_sem_give(&pt_unreg_hold_ready);
		(void)k_sem_take(&pt_unreg_hold_release, K_FOREVER);
		rel = ls_otbn_session_release();
		if (rel != 0) {
			pt_unreg_hold_rc = rel;
		}
	} else {
		k_sem_give(&pt_unreg_hold_ready);
	}
	k_sem_give(&pt_unreg_hold_done);
}

#endif /* PT_IS_CLIENT */

ZTEST(otbn_deleg_soft, p01_thread_lock_nesting)
{
#if PT_IS_CLIENT
	ztest_test_skip();
#else
	int rc_unlock_no_lock;
	int rc_lock;
	int rc_relock = -1;
	int rc_sign1 = -1;
	int rc_nested_acq = -1;
	int rc_nested_rel = -1;
	int rc_sign2 = -1;
	int rc_unlock = -1;
	int rc_sess_lock = -1;
	int rc_plain_acq = -1;
	int rc_reent = -1;
	int rc_plain_rel = -1;
	int rc_sign3 = -1;

	rc_unlock_no_lock = ls_otbn_thread_unlock();
	rc_lock = ls_otbn_thread_lock(1000);
	if (rc_lock == 0) {
		rc_relock = ls_otbn_thread_lock(100);
		rc_sign1 = pt_sign_once();
		rc_nested_acq = ls_otbn_session_acquire(
			OTBN_FIRMWARE_ECC_P256_POINTOPS, 100);
		if (rc_nested_acq == 0) {
			rc_nested_rel = ls_otbn_session_release();
		}
		rc_sign2 = pt_sign_once();
		rc_unlock = ls_otbn_thread_unlock();
	}

	/* A thread that already owns a session must not take the thread lock. */
	rc_plain_acq = ls_otbn_session_acquire(
		OTBN_FIRMWARE_ECC_P256_POINTOPS, 1000);
	if (rc_plain_acq == 0) {
		rc_sess_lock = ls_otbn_thread_lock(100);
		rc_reent = ls_otbn_session_acquire(
			OTBN_FIRMWARE_ECC_P256_POINTOPS, 1000);
		rc_plain_rel = ls_otbn_session_release();
	}
	rc_sign3 = pt_sign_once();

	/* Assert only after every lock/session has been released. */
	zassert_equal(rc_unlock_no_lock, -EBUSY,
		      "unlock without lock returned %d", rc_unlock_no_lock);
	zassert_equal(rc_lock, 0, "thread lock failed rc=%d", rc_lock);
	zassert_equal(rc_relock, -EBUSY, "reentrant thread lock rc=%d",
		      rc_relock);
	zassert_equal(rc_sign1, 0, "local sign under thread lock rc=%d",
		      rc_sign1);
	zassert_equal(rc_nested_acq, 0, "nested session acquire rc=%d",
		      rc_nested_acq);
	zassert_equal(rc_nested_rel, 0, "nested session release rc=%d",
		      rc_nested_rel);
	zassert_equal(rc_sign2, 0, "second local sign under thread lock rc=%d",
		      rc_sign2);
	zassert_equal(rc_unlock, 0, "thread unlock rc=%d", rc_unlock);
	zassert_equal(rc_plain_acq, 0, "plain acquire rc=%d", rc_plain_acq);
	zassert_equal(rc_sess_lock, -EBUSY,
		      "thread lock while holding a session returned %d",
		      rc_sess_lock);
	zassert_equal(rc_reent, -EBUSY, "reentrant acquire returned %d",
		      rc_reent);
	zassert_equal(rc_plain_rel, 0, "plain release failed rc=%d",
		      rc_plain_rel);
	zassert_equal(rc_sign3, 0, "sign after unlock rc=%d", rc_sign3);

	ZT_INFO("thread_lock_nesting", "ok=1");
#endif
}

ZTEST(otbn_deleg_soft, p02_thread_lock_waits)
{
#if PT_IS_CLIENT
	ztest_test_skip();
#else
	struct pt_wait_ctx ctx[5] = {
		{ .done = &pt_wait_sem[0], .timeout_ms = 300,  .rc = -1, .elapsed_ms = -1 },
		{ .done = &pt_wait_sem[1], .timeout_ms = 0,    .rc = -1, .elapsed_ms = -1 },
		{ .done = &pt_wait_sem[2], .timeout_ms = 3000, .rc = -1, .elapsed_ms = -1 },
		{ .done = &pt_wait_sem[3], .timeout_ms = 300,  .rc = -1, .elapsed_ms = -1 },
		{ .done = &pt_wait_sem[4], .timeout_ms = 3000, .rc = -1, .elapsed_ms = -1 },
	};
	int take[5] = { -1, -1, -1, -1, -1 };
	int lock_rc;
	int unlock_rc = -1;
	int rc;

	for (int i = 0; i < 5; i++) {
		k_sem_init(&pt_wait_sem[i], 0, 1);
	}

	lock_rc = ls_otbn_thread_lock(1000);
	if (lock_rc == 0) {
		/* waiter 0: session acquire with 300 ms timeout must wait on the
		 * held mutex and then time out (not be refused immediately). */
		k_thread_create(&pt_wait_thread[0], pt_wait_stk[0],
				K_THREAD_STACK_SIZEOF(pt_wait_stk[0]),
				pt_waiter_thread, &ctx[0], NULL, NULL,
				K_PRIO_PREEMPT(6), 0, K_NO_WAIT);
		k_thread_name_set(&pt_wait_thread[0], "pt_wait0");
		take[0] = k_sem_take(&pt_wait_sem[0], K_MSEC(2000));

		/* waiter 1: non-blocking acquire fails immediately. */
		k_thread_create(&pt_wait_thread[1], pt_wait_stk[1],
				K_THREAD_STACK_SIZEOF(pt_wait_stk[1]),
				pt_waiter_thread, &ctx[1], NULL, NULL,
				K_PRIO_PREEMPT(6), 0, K_NO_WAIT);
		k_thread_name_set(&pt_wait_thread[1], "pt_wait1");
		take[1] = k_sem_take(&pt_wait_sem[1], K_MSEC(1000));

		/* waiter 3: another thread's thread_lock times out after its own
		 * timeout while this thread holds the lock. */
		k_thread_create(&pt_wait_thread[3], pt_wait_stk[3],
				K_THREAD_STACK_SIZEOF(pt_wait_stk[3]),
				pt_lock_waiter_thread, &ctx[3], NULL, NULL,
				K_PRIO_PREEMPT(6), 0, K_NO_WAIT);
		k_thread_name_set(&pt_wait_thread[3], "pt_wait3");
		take[3] = k_sem_take(&pt_wait_sem[3], K_MSEC(2000));

		/* waiter 2 (session acquire) and waiter 4 (thread lock) both use a
		 * long timeout: they block until the unlock below, then succeed. */
		k_thread_create(&pt_wait_thread[2], pt_wait_stk[2],
				K_THREAD_STACK_SIZEOF(pt_wait_stk[2]),
				pt_waiter_thread, &ctx[2], NULL, NULL,
				K_PRIO_PREEMPT(6), 0, K_NO_WAIT);
		k_thread_name_set(&pt_wait_thread[2], "pt_wait2");
		k_thread_create(&pt_wait_thread[4], pt_wait_stk[4],
				K_THREAD_STACK_SIZEOF(pt_wait_stk[4]),
				pt_lock_waiter_thread, &ctx[4], NULL, NULL,
				K_PRIO_PREEMPT(6), 0, K_NO_WAIT);
		k_thread_name_set(&pt_wait_thread[4], "pt_wait4");

		k_msleep(300);
		unlock_rc = ls_otbn_thread_unlock();
		take[2] = k_sem_take(&pt_wait_sem[2], K_MSEC(4000));
		take[4] = k_sem_take(&pt_wait_sem[4], K_MSEC(4000));
	}

	/* All assertions after the unlock so a failure cannot leak the lock. */
	zassert_equal(lock_rc, 0, "thread lock failed rc=%d", lock_rc);
	zassert_equal(unlock_rc, 0, "thread unlock rc=%d", unlock_rc);
	for (int i = 0; i < 5; i++) {
		zassert_equal(take[i], 0, "waiter %d did not finish rc=%d",
			      i, take[i]);
	}

	zassert_equal(ctx[0].rc, -EBUSY, "waiter0 acquire rc=%d", ctx[0].rc);
	zassert_true(ctx[0].elapsed_ms >= 200,
		     "waiter0 returned after only %lld ms (not waiting)",
		     (long long)ctx[0].elapsed_ms);
	zassert_true(ctx[0].elapsed_ms <= 1500,
		     "waiter0 took %lld ms (> 1500 ms)",
		     (long long)ctx[0].elapsed_ms);

	zassert_equal(ctx[1].rc, -EBUSY, "waiter1 acquire rc=%d", ctx[1].rc);
	zassert_true(ctx[1].elapsed_ms <= 200,
		     "non-blocking acquire took %lld ms",
		     (long long)ctx[1].elapsed_ms);

	zassert_equal(ctx[3].rc, -EBUSY, "waiter3 thread lock rc=%d", ctx[3].rc);
	zassert_true(ctx[3].elapsed_ms >= 200,
		     "waiter3 returned after only %lld ms (not waiting)",
		     (long long)ctx[3].elapsed_ms);
	zassert_true(ctx[3].elapsed_ms <= 1500,
		     "waiter3 took %lld ms (> 1500 ms)",
		     (long long)ctx[3].elapsed_ms);

	zassert_equal(ctx[2].rc, 0, "waiter2 acquire rc=%d", ctx[2].rc);
	zassert_true(ctx[2].elapsed_ms >= 250,
		     "waiter2 did not wait for the release (%lld ms)",
		     (long long)ctx[2].elapsed_ms);
	zassert_true(ctx[2].elapsed_ms <= 3500,
		     "waiter2 took %lld ms (> 3500 ms)",
		     (long long)ctx[2].elapsed_ms);

	zassert_equal(ctx[4].rc, 0, "waiter4 thread lock rc=%d", ctx[4].rc);
	zassert_true(ctx[4].elapsed_ms >= 250,
		     "waiter4 did not wait for the release (%lld ms)",
		     (long long)ctx[4].elapsed_ms);
	zassert_true(ctx[4].elapsed_ms <= 3500,
		     "waiter4 took %lld ms (> 3500 ms)",
		     (long long)ctx[4].elapsed_ms);

	rc = pt_sign_once();
	zassert_equal(rc, 0, "local sign after waiters rc=%d", rc);

	ZT_INFO("thread_lock_waits",
		"w0=%lld,w1=%lld,w2=%lld,w3=%lld,w4=%lld,ok=1",
		(long long)ctx[0].elapsed_ms, (long long)ctx[1].elapsed_ms,
		(long long)ctx[2].elapsed_ms, (long long)ctx[3].elapsed_ms,
		(long long)ctx[4].elapsed_ms);
#endif
}

ZTEST(otbn_deleg_soft, p03_slot_soft_fallback)
{
#if PT_IS_CLIENT
	__attribute__((aligned(32))) uint8_t r[PT_CURVE_LEN];
	__attribute__((aligned(32))) uint8_t s[PT_CURVE_LEN];
	int64_t t0 = k_uptime_get();
	int attempts = 0;
	int last_rc = 0;
	bool seen_plain = false;
	bool seen_rng = false;
	int64_t plain_ms = -1;
	int64_t rng_ms = -1;

	/* Phase A asks for the plain slot op; once its marker is seen, phase B
	 * asks for the client-nonce variant. Any real OTBN signature or error
	 * just loops until the markers show up during the server's hold window.
	 * The server registers the callback before holding the OTBN, so once a
	 * marker is seen the reply must arrive without waiting for the default
	 * thread-lock timeout. */
	while ((k_uptime_get() - t0) < PT_SLOT_SEARCH_MS &&
	       !(seen_plain && seen_rng)) {
		bool with_rng = seen_plain;
		int64_t call_t0 = k_uptime_get();
		int64_t call_ms;

		last_rc = pt_slot_sign(PT_SLOT_P256, with_rng, r, s);
		call_ms = k_uptime_get() - call_t0;
		attempts++;
		if (last_rc == 0 &&
		    pt_is_marker(r, sizeof(r), PT_MARKER_R_BASE) &&
		    pt_is_marker(s, sizeof(s), PT_MARKER_S_BASE)) {
			if (with_rng) {
				if (!seen_rng) {
					rng_ms = call_ms;
				}
				seen_rng = true;
			} else {
				if (!seen_plain) {
					plain_ms = call_ms;
				}
				seen_plain = true;
			}
		}
		k_msleep(50);
	}

	ZT_INFO("slot_soft_fallback",
		"client,attempts=%d,plain=%d,rng=%d,last_rc=%d,ms=%lld,plain_ms=%lld,rng_ms=%lld",
		attempts, seen_plain, seen_rng, last_rc,
		(long long)(k_uptime_get() - t0),
		(long long)plain_ms, (long long)rng_ms);
	zassert_true(seen_plain,
		     "no soft-fallback signature for SIGN_SLOT within %d ms (last rc=%d)",
		     PT_SLOT_SEARCH_MS, last_rc);
	zassert_true(seen_rng,
		     "no soft-fallback signature for SIGN_SLOT_RNG within %d ms (last rc=%d)",
		     PT_SLOT_SEARCH_MS, last_rc);
	/* Callback took over: replies must not wait for the server's default
	 * lock timeout (the server holds the OTBN session while the callbacks
	 * run). */
	zassert_true(plain_ms >= 0 && plain_ms < PT_CALLBACK_MAX_MS,
		     "SIGN_SLOT callback reply took %lld ms (max %u ms)",
		     (long long)plain_ms, PT_CALLBACK_MAX_MS);
	zassert_true(rng_ms >= 0 && rng_ms < PT_CALLBACK_MAX_MS,
		     "SIGN_SLOT_RNG callback reply took %lld ms (max %u ms)",
		     (long long)rng_ms, PT_CALLBACK_MAX_MS);
#else
	static struct k_thread holder;
	static K_THREAD_STACK_DEFINE(holder_stk, 4096);
	int got;

	k_sem_init(&pt_soft_holder_done, 0, 1);
	pt_soft_hook_calls = 0;
	pt_soft_hook_last_slot = 0xFFFFFFFFu;
	pt_soft_holder_rc = -1;
	pt_soft_hook_armed = true;

	/* Register the sign callback: requests call it directly, without taking
	 * the OTBN thread lock even while the holder thread owns the session. */
	ls_otbn_deleg_server_ecdsa_key_slot_sign_cb_register(pt_slot_soft_sign);

	k_thread_create(&holder, holder_stk, K_THREAD_STACK_SIZEOF(holder_stk),
			pt_soft_hold_thread, NULL, NULL, NULL,
			K_PRIO_PREEMPT(1), 0, K_NO_WAIT);
	k_thread_name_set(&holder, "pt_soft_holder");

	got = k_sem_take(&pt_soft_holder_done, K_MSEC(PT_HOLD_MS + 15000));
	pt_soft_hook_armed = false;
	ls_otbn_deleg_server_ecdsa_key_slot_sign_cb_unregister();

	ZT_INFO("slot_soft_fallback",
		"server,got=%d,holder_rc=%d,hook_calls=%u,slot=%u",
		got, pt_soft_holder_rc, (unsigned)pt_soft_hook_calls,
		(unsigned)pt_soft_hook_last_slot);
	zassert_equal(got, 0, "soft holder did not finish within the hold window");
	zassert_equal(pt_soft_holder_rc, 0, "holder acquire/release rc=%d",
		      pt_soft_holder_rc);
	/* Client requested both slot ops (plain and client-nonce); each got a
	 * marker response from the application callback. */
	zassert_true(pt_soft_hook_calls >= 2u,
		     "soft callback calls=%u (expected >= 2 for both slot ops)",
		     (unsigned)pt_soft_hook_calls);
	zassert_equal(pt_soft_hook_last_slot, PT_SLOT_P256,
		      "soft callback saw unexpected slot %u",
		      (unsigned)pt_soft_hook_last_slot);
#endif
}

#if !PT_IS_CLIENT
struct pt_serial_ctx {
	struct k_sem *start;
	struct k_sem *started;
	struct k_sem *done;
	int rc;
	int64_t wait_ms;
	int64_t hold_start_ms;
	int64_t hold_end_ms;
};

static void pt_serial_worker(void *p1, void *p2, void *p3)
{
	struct pt_serial_ctx *ctx = p1;
	int64_t t0;
	int rel;

	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	(void)k_sem_take(ctx->start, K_FOREVER);
	t0 = k_uptime_get();
	ctx->rc = ls_otbn_thread_lock(3000);
	ctx->wait_ms = k_uptime_get() - t0;
	if (ctx->rc == 0) {
		ctx->hold_start_ms = k_uptime_get();
		/* Signal while still holding so the peer starts contending now. */
		if (ctx->started != NULL) {
			k_sem_give(ctx->started);
		}
		ctx->rc = pt_sign_once();
		k_msleep(100);
		ctx->hold_end_ms = k_uptime_get();
		rel = ls_otbn_thread_unlock();
		if (ctx->rc == 0) {
			ctx->rc = rel;
		}
	} else if (ctx->started != NULL) {
		k_sem_give(ctx->started);
	}
	k_sem_give(ctx->done);
}
#endif

ZTEST(otbn_deleg_soft, p04_thread_lock_serializes)
{
#if PT_IS_CLIENT
	ztest_test_skip();
#else
	struct pt_serial_ctx a = { .rc = -1, .wait_ms = -1,
				    .hold_start_ms = -1, .hold_end_ms = -1 };
	struct pt_serial_ctx b = { .rc = -1, .wait_ms = -1,
				    .hold_start_ms = -1, .hold_end_ms = -1 };
	static struct k_sem start_a, start_b, started_a, done_a, done_b;
	static struct k_thread ta, tb;
	static K_THREAD_STACK_DEFINE(stk_a, 4096);
	static K_THREAD_STACK_DEFINE(stk_b, 4096);
	int got_started;
	int rc;

	k_sem_init(&start_a, 0, 1);
	k_sem_init(&start_b, 0, 1);
	k_sem_init(&started_a, 0, 1);
	k_sem_init(&done_a, 0, 1);
	k_sem_init(&done_b, 0, 1);
	a.start = &start_a;
	a.started = &started_a;
	a.done = &done_a;
	b.start = &start_b;
	b.started = NULL;
	b.done = &done_b;

	k_thread_create(&ta, stk_a, K_THREAD_STACK_SIZEOF(stk_a),
			pt_serial_worker, &a, NULL, NULL,
			K_PRIO_PREEMPT(6), 0, K_NO_WAIT);
	k_thread_name_set(&ta, "pt_serial_a");
	k_sem_give(&start_a);
	/* Wait until A actually holds the thread lock, then start B. */
	got_started = k_sem_take(&started_a, K_MSEC(1000));

	k_thread_create(&tb, stk_b, K_THREAD_STACK_SIZEOF(stk_b),
			pt_serial_worker, &b, NULL, NULL,
			K_PRIO_PREEMPT(6), 0, K_NO_WAIT);
	k_thread_name_set(&tb, "pt_serial_b");
	k_sem_give(&start_b);

	rc = k_sem_take(&done_a, K_MSEC(2000));
	zassert_equal(rc, 0, "serial worker A did not finish rc=%d", rc);
	rc = k_sem_take(&done_b, K_MSEC(3000));
	zassert_equal(rc, 0, "serial worker B did not finish rc=%d", rc);
	zassert_equal(got_started, 0, "worker A did not start rc=%d",
		      got_started);
	zassert_equal(a.rc, 0, "worker A rc=%d", a.rc);
	zassert_equal(b.rc, 0, "worker B rc=%d", b.rc);
	/* B must have waited for A's hold, not acquired a free lock. */
	zassert_true(b.wait_ms >= 40, "worker B did not contend (wait=%lld ms)",
		     (long long)b.wait_ms);
	/* B can only enter its locked section after A left it. */
	zassert_true(b.hold_start_ms >= a.hold_end_ms,
		     "thread lock sections overlapped: A [%lld,%lld] B [%lld,%lld]",
		     (long long)a.hold_start_ms, (long long)a.hold_end_ms,
		     (long long)b.hold_start_ms, (long long)b.hold_end_ms);

	ZT_INFO("thread_lock_serializes",
		"a=%lld..%lld,b=%lld..%lld,b_wait=%lld,ok=1",
		(long long)a.hold_start_ms, (long long)a.hold_end_ms,
		(long long)b.hold_start_ms, (long long)b.hold_end_ms,
		(long long)b.wait_ms);
#endif
}

ZTEST(otbn_deleg_soft, p05_ecdsa_soft_callbacks)
{
#if PT_IS_CLIENT
	int64_t t0 = k_uptime_get();
	int attempts = 0;
	bool seen_gen_plain = false;
	bool seen_gen_rng = false;
	bool seen_sign_plain = false;
	bool seen_sign_rng = false;
	bool seen_verify_ok = false;
	bool seen_verify_bad = false;
	bool seen_verify_custom = false;
	bool seen_verify_backend = false;

	while ((k_uptime_get() - t0) < PT_EC_SEARCH_MS &&
	       !(seen_gen_plain && seen_gen_rng && seen_sign_plain &&
		 seen_sign_rng && seen_verify_ok && seen_verify_bad &&
		 seen_verify_custom && seen_verify_backend)) {
		attempts++;
		if (!seen_gen_plain) {
			seen_gen_plain = pt_ec_check_genkey(false);
			if (!seen_gen_plain) {
				k_msleep(50);
				continue;
			}
		}
		if (!seen_gen_rng) {
			seen_gen_rng = pt_ec_check_genkey(true);
		}
		if (!seen_sign_plain) {
			seen_sign_plain = pt_ec_check_sign(false);
		}
		if (!seen_sign_rng) {
			seen_sign_rng = pt_ec_check_sign(true);
		}
		if (!seen_verify_ok) {
			seen_verify_ok = pt_ec_check_verify(1);
		}
		if (!seen_verify_bad) {
			seen_verify_bad = pt_ec_check_verify(0);
		}
		if (!seen_verify_custom) {
			seen_verify_custom = pt_ec_check_verify(2);
		}
		if (!seen_verify_backend) {
			seen_verify_backend = pt_ec_check_verify(3);
		}
		k_msleep(50);
	}

	ZT_INFO("ecdsa_soft_callbacks",
		"client,attempts=%d,ms=%lld,plain=%d,rng=%d,vok=%d,vbad=%d,vcustom=%d,vbackend=%d",
		attempts, (long long)(k_uptime_get() - t0),
		seen_gen_plain && seen_sign_plain, seen_gen_rng && seen_sign_rng,
		seen_verify_ok, seen_verify_bad, seen_verify_custom,
		seen_verify_backend);
	zassert_true(seen_gen_plain, "genkey plain callback marker not seen");
	zassert_true(seen_gen_rng, "genkey rng callback marker not seen");
	zassert_true(seen_sign_plain, "sign plain callback marker not seen");
	zassert_true(seen_sign_rng, "sign rng callback marker not seen");
	zassert_true(seen_verify_ok, "verify valid callback result not seen");
	zassert_true(seen_verify_bad, "verify invalid callback result not seen");
	zassert_true(seen_verify_custom, "verify custom error not seen");
	zassert_true(seen_verify_backend, "verify backend error not seen");
#else
	int hold_rc;

	pt_ec_bad_args = 0;
	pt_ec_gen_plain_calls = 0;
	pt_ec_gen_rng_calls = 0;
	pt_ec_sign_plain_calls = 0;
	pt_ec_sign_rng_calls = 0;
	pt_ec_verify_ok_calls = 0;
	pt_ec_verify_bad_calls = 0;
	pt_ec_verify_custom_calls = 0;
	pt_ec_verify_backend_calls = 0;

	/* Hold the local OTBN across the callback window: registered callbacks
	 * take over every ECDSA request and run without taking the OTBN thread
	 * lock. */
	hold_rc = ls_otbn_session_acquire(OTBN_FIRMWARE_ECC_P256_POINTOPS,
					  5000);
	pt_ec_armed = true;

	ls_otbn_deleg_server_ecdsa_genkey_cb_register(pt_ec_genkey_cb);
	ls_otbn_deleg_server_ecdsa_sign_cb_register(pt_ec_sign_cb);
	ls_otbn_deleg_server_ecdsa_verify_cb_register(pt_ec_verify_cb);

	k_msleep(PT_HOLD_MS);

	pt_ec_armed = false;
	ls_otbn_deleg_server_ecdsa_verify_cb_unregister();
	ls_otbn_deleg_server_ecdsa_sign_cb_unregister();
	ls_otbn_deleg_server_ecdsa_genkey_cb_unregister();
	if (hold_rc == 0) {
		(void)ls_otbn_session_release();
	}

	ZT_INFO("ecdsa_soft_callbacks",
		"server,gen_plain=%u,gen_rng=%u,sign_plain=%u,sign_rng=%u,verify_ok=%u,verify_bad=%u,vcustom=%u,vbackend=%u,bad_args=%u",
		(unsigned)pt_ec_gen_plain_calls, (unsigned)pt_ec_gen_rng_calls,
		(unsigned)pt_ec_sign_plain_calls, (unsigned)pt_ec_sign_rng_calls,
		(unsigned)pt_ec_verify_ok_calls,
		(unsigned)pt_ec_verify_bad_calls,
		(unsigned)pt_ec_verify_custom_calls,
		(unsigned)pt_ec_verify_backend_calls,
		(unsigned)pt_ec_bad_args);
	zassert_equal(hold_rc, 0, "p05 server failed to hold OTBN rc=%d",
		      hold_rc);
	zassert_equal(pt_ec_bad_args, 0, "callback bad args=%u",
		      (unsigned)pt_ec_bad_args);
	zassert_true(pt_ec_gen_plain_calls >= 1u, "genkey plain calls=%u",
		     (unsigned)pt_ec_gen_plain_calls);
	zassert_true(pt_ec_gen_rng_calls >= 1u, "genkey rng calls=%u",
		     (unsigned)pt_ec_gen_rng_calls);
	zassert_true(pt_ec_sign_plain_calls >= 1u, "sign plain calls=%u",
		     (unsigned)pt_ec_sign_plain_calls);
	zassert_true(pt_ec_sign_rng_calls >= 1u, "sign rng calls=%u",
		     (unsigned)pt_ec_sign_rng_calls);
	zassert_true(pt_ec_verify_ok_calls >= 1u, "verify ok calls=%u",
		     (unsigned)pt_ec_verify_ok_calls);
	zassert_true(pt_ec_verify_bad_calls >= 1u, "verify bad calls=%u",
		     (unsigned)pt_ec_verify_bad_calls);
	zassert_true(pt_ec_verify_custom_calls >= 1u, "verify custom calls=%u",
		     (unsigned)pt_ec_verify_custom_calls);
	zassert_true(pt_ec_verify_backend_calls >= 1u, "verify backend calls=%u",
		     (unsigned)pt_ec_verify_backend_calls);
#endif
}

ZTEST(otbn_deleg_soft, p06_callback_takeover_and_hw_path)
{
#if PT_IS_CLIENT
	ztest_test_skip();
#else
	int rc_gen;
	int rc_gen_rng;
	int rc_sign;
	int rc_sign_rng;
	int rc_verify;
	int rc_slot;
	int rc_slot_rng;
	int cb_rc_gen;
	int cb_rc_gen_rng;
	int cb_rc_sign;
	int cb_rc_sign_rng;
	int cb_rc_verify;
	int cb_rc_slot;
	int cb_rc_slot_rng;
	int rc_unreg = -1;
	int got_ready = -1;
	int got_done = -1;
	int64_t unreg_ms = -1;
	static struct k_thread holder;
	static K_THREAD_STACK_DEFINE(holder_stk, 4096);
	uint32_t calls;
	uint32_t cb_slot_calls;
	uint32_t cb_gen_plain;
	uint32_t cb_gen_rng;
	uint32_t cb_sign_plain;
	uint32_t cb_sign_rng;
	uint32_t cb_verify_ok;
	uint32_t cb_verify_bad;
	uint32_t cb_verify_custom;
	uint32_t cb_verify_backend;
	uint32_t cb_bad_args;
	bool gen_not_marker;
	bool slot_r_not_marker;
	bool slot_s_not_marker;
	bool cb_gen_priv_ok;
	bool cb_gen_pubx_ok;
	bool cb_gen_puby_ok;
	bool cb_sign_r_ok;
	bool cb_sign_s_ok;
	bool cb_slot_r_ok;
	bool cb_slot_s_ok;

	pt_soft_hook_armed = true;
	pt_soft_hook_calls = 0;
	pt_soft_hook_last_slot = 0xFFFFFFFFu;
	pt_ec_armed = true;
	pt_ec_bad_args = 0;
	pt_ec_gen_plain_calls = 0;
	pt_ec_gen_rng_calls = 0;
	pt_ec_sign_plain_calls = 0;
	pt_ec_sign_rng_calls = 0;
	pt_ec_verify_ok_calls = 0;
	pt_ec_verify_bad_calls = 0;
	pt_ec_verify_custom_calls = 0;
	pt_ec_verify_backend_calls = 0;

	ls_otbn_deleg_server_ecdsa_key_slot_sign_cb_register(pt_slot_soft_sign);
	ls_otbn_deleg_server_ecdsa_genkey_cb_register(pt_ec_genkey_cb);
	ls_otbn_deleg_server_ecdsa_sign_cb_register(pt_ec_sign_cb);
	ls_otbn_deleg_server_ecdsa_verify_cb_register(pt_ec_verify_cb);

	/* OTBN free and every callback registered: each of the 7 ECDSA/slot ops
	 * must call its callback directly and never run the hardware path. */
	memset(pt_priv_buf, 0, sizeof(pt_priv_buf));
	pt_priv_buf[0] = 0x01; /* d == 1 expected by the sign callback */
	pt_fill_marker(pt_seed_buf, PT_CURVE_LEN, PT_EC_FIXED_RNG_BASE);
	otbn_deleg_cache_flush(pt_priv_buf, sizeof(pt_priv_buf));
	otbn_deleg_cache_flush(pt_seed_buf, sizeof(pt_seed_buf));

	cb_rc_sign = pt_disp_sign(false);
	cb_rc_sign_rng = pt_disp_sign(true);
	cb_sign_r_ok = pt_is_marker(pt_r_buf, PT_CURVE_LEN, PT_EC_SIGN_R_BASE);
	cb_sign_s_ok = pt_is_marker(pt_s_buf, PT_CURVE_LEN, PT_EC_SIGN_S_BASE);

	cb_rc_gen = pt_disp_genkey(false);
	cb_rc_gen_rng = pt_disp_genkey(true);
	cb_gen_priv_ok = pt_is_marker(pt_priv_buf, PT_CURVE_LEN,
				      PT_EC_GEN_PRIV_BASE);
	cb_gen_pubx_ok = pt_is_marker(pt_pub_buf, PT_CURVE_LEN,
				      PT_EC_PUBX_BASE);
	cb_gen_puby_ok = pt_is_marker(pt_pub_buf + PT_CURVE_LEN, PT_CURVE_LEN,
				      PT_EC_PUBY_BASE);

	/* Verify callback expects the marker inputs and returns 0 for them. */
	memset(pt_pub_buf, 0, sizeof(pt_pub_buf));
	pt_fill_marker(pt_pub_buf, PT_CURVE_LEN, PT_EC_QX_BASE);
	pt_fill_marker(pt_pub_buf + PT_CURVE_LEN, PT_CURVE_LEN, PT_EC_QY_BASE);
	pt_fill_marker(pt_r_buf, PT_CURVE_LEN, PT_EC_SIGN_R_BASE);
	pt_fill_marker(pt_s_buf, PT_CURVE_LEN, PT_EC_SIGN_S_BASE);
	cb_rc_verify = pt_disp_verify();

	cb_rc_slot = pt_disp_slot(false);
	cb_rc_slot_rng = pt_disp_slot(true);
	cb_slot_r_ok = pt_is_marker(pt_r_buf, PT_CURVE_LEN, PT_MARKER_R_BASE);
	cb_slot_s_ok = pt_is_marker(pt_s_buf, PT_CURVE_LEN, PT_MARKER_S_BASE);

	cb_slot_calls = pt_soft_hook_calls;
	cb_gen_plain = pt_ec_gen_plain_calls;
	cb_gen_rng = pt_ec_gen_rng_calls;
	cb_sign_plain = pt_ec_sign_plain_calls;
	cb_sign_rng = pt_ec_sign_rng_calls;
	cb_verify_ok = pt_ec_verify_ok_calls;
	cb_verify_bad = pt_ec_verify_bad_calls;
	cb_verify_custom = pt_ec_verify_custom_calls;
	cb_verify_backend = pt_ec_verify_backend_calls;
	cb_bad_args = pt_ec_bad_args;

	/* Clear all callbacks: the same 7 ops must return to the hardware path. */
	ls_otbn_deleg_server_ecdsa_verify_cb_unregister();
	ls_otbn_deleg_server_ecdsa_sign_cb_unregister();
	ls_otbn_deleg_server_ecdsa_genkey_cb_unregister();
	ls_otbn_deleg_server_ecdsa_key_slot_sign_cb_unregister();

	pt_soft_hook_calls = 0;
	pt_soft_hook_last_slot = 0xFFFFFFFFu;
	pt_ec_bad_args = 0;
	pt_ec_gen_plain_calls = 0;
	pt_ec_gen_rng_calls = 0;
	pt_ec_sign_plain_calls = 0;
	pt_ec_sign_rng_calls = 0;
	pt_ec_verify_ok_calls = 0;
	pt_ec_verify_bad_calls = 0;
	pt_ec_verify_custom_calls = 0;
	pt_ec_verify_backend_calls = 0;

	/* OTBN free, no callbacks: all 7 ops run the hardware path. */
	rc_gen = pt_disp_genkey(false);
	rc_sign_rng = pt_disp_sign(true);
	rc_verify = pt_disp_verify();
	rc_sign = pt_disp_sign(false);
	rc_gen_rng = pt_disp_genkey(true);
	rc_slot = pt_disp_slot(false);
	rc_slot_rng = pt_disp_slot(true);

	calls = pt_soft_hook_calls + pt_ec_gen_plain_calls +
		pt_ec_gen_rng_calls + pt_ec_sign_plain_calls +
		pt_ec_sign_rng_calls + pt_ec_verify_ok_calls +
		pt_ec_verify_bad_calls + pt_ec_verify_custom_calls +
		pt_ec_verify_backend_calls + pt_ec_bad_args;
	gen_not_marker = !pt_is_marker(pt_priv_buf, PT_CURVE_LEN,
				       PT_EC_GEN_PRIV_BASE);
	slot_r_not_marker = !pt_is_marker(pt_r_buf, PT_CURVE_LEN,
					  PT_MARKER_R_BASE);
	slot_s_not_marker = !pt_is_marker(pt_s_buf, PT_CURVE_LEN,
					  PT_MARKER_S_BASE);

	/* After unregister, a held OTBN must make the handler wait the default
	 * dispatch timeout and report timeout, with no callback involved. */
	k_sem_init(&pt_unreg_hold_ready, 0, 1);
	k_sem_init(&pt_unreg_hold_release, 0, 1);
	k_sem_init(&pt_unreg_hold_done, 0, 1);
	pt_unreg_hold_rc = -1;
	k_thread_create(&holder, holder_stk, K_THREAD_STACK_SIZEOF(holder_stk),
			pt_unreg_holder_thread, NULL, NULL, NULL,
			K_PRIO_PREEMPT(6), 0, K_NO_WAIT);
	k_thread_name_set(&holder, "pt_unreg_holder");
	got_ready = k_sem_take(&pt_unreg_hold_ready, K_MSEC(2000));
	if (got_ready == 0 && pt_unreg_hold_rc == 0) {
		int64_t t0 = k_uptime_get();

		rc_unreg = pt_disp_genkey(false);
		unreg_ms = k_uptime_get() - t0;
	}
	k_sem_give(&pt_unreg_hold_release);
	got_done = k_sem_take(&pt_unreg_hold_done, K_MSEC(3000));

	zassert_equal(got_ready, 0, "unreg holder not ready rc=%d", got_ready);
	zassert_equal(pt_unreg_hold_rc, 0, "unreg holder acquire/release rc=%d",
		      pt_unreg_hold_rc);
	zassert_equal(got_done, 0, "unreg holder sem rc=%d", got_done);
	zassert_equal(rc_unreg, LS_OTBN_ERR_TIMEOUT,
		      "unregistered held genkey rc=%d", rc_unreg);
	zassert_true(unreg_ms >= (int64_t)LS_OTBN_DELEG_SESSION_TIMEOUT_MS - 150,
		     "unregistered held genkey waited %lld ms (default %u ms)",
		     (long long)unreg_ms,
		     (unsigned)LS_OTBN_DELEG_SESSION_TIMEOUT_MS);

	/* Callback-takeover phase assertions. */
	zassert_equal(cb_rc_gen, 0, "callback genkey rc=%d", cb_rc_gen);
	zassert_equal(cb_rc_gen_rng, 0, "callback genkey_rng rc=%d",
		      cb_rc_gen_rng);
	zassert_equal(cb_rc_sign, 0, "callback sign rc=%d", cb_rc_sign);
	zassert_equal(cb_rc_sign_rng, 0, "callback sign_rng rc=%d",
		      cb_rc_sign_rng);
	zassert_equal(cb_rc_verify, 0, "callback verify rc=%d", cb_rc_verify);
	zassert_equal(cb_rc_slot, 0, "callback slot rc=%d", cb_rc_slot);
	zassert_equal(cb_rc_slot_rng, 0, "callback slot_rng rc=%d",
		      cb_rc_slot_rng);
	zassert_true(cb_gen_priv_ok && cb_gen_pubx_ok && cb_gen_puby_ok,
		     "genkey callback marker not returned");
	zassert_true(cb_sign_r_ok && cb_sign_s_ok,
		     "sign callback marker not returned");
	zassert_true(cb_slot_r_ok && cb_slot_s_ok,
		     "slot callback marker not returned");
	zassert_equal(cb_bad_args, 0, "callback bad args=%u",
		      (unsigned)cb_bad_args);
	zassert_equal(cb_gen_plain, 1, "callback genkey plain calls=%u",
		      (unsigned)cb_gen_plain);
	zassert_equal(cb_gen_rng, 1, "callback genkey rng calls=%u",
		      (unsigned)cb_gen_rng);
	zassert_equal(cb_sign_plain, 1, "callback sign plain calls=%u",
		      (unsigned)cb_sign_plain);
	zassert_equal(cb_sign_rng, 1, "callback sign rng calls=%u",
		      (unsigned)cb_sign_rng);
	zassert_equal(cb_verify_ok, 1, "callback verify ok calls=%u",
		      (unsigned)cb_verify_ok);
	zassert_equal(cb_verify_bad, 0, "callback verify bad calls=%u",
		      (unsigned)cb_verify_bad);
	zassert_equal(cb_verify_custom, 0, "callback verify custom calls=%u",
		      (unsigned)cb_verify_custom);
	zassert_equal(cb_verify_backend, 0, "callback verify backend calls=%u",
		      (unsigned)cb_verify_backend);
	zassert_equal(cb_slot_calls, 2, "callback slot calls=%u",
		      (unsigned)cb_slot_calls);

	/* Hardware phase assertions. */
	zassert_equal(rc_gen, 0, "genkey hardware rc=%d", rc_gen);
	zassert_equal(rc_gen_rng, 0, "genkey_rng hardware rc=%d", rc_gen_rng);
	zassert_equal(rc_sign, 0, "sign hardware rc=%d", rc_sign);
	zassert_equal(rc_sign_rng, 0, "sign_rng hardware rc=%d", rc_sign_rng);
	zassert_equal(rc_verify, 0, "verify hardware rc=%d", rc_verify);
	zassert_equal(rc_slot, 0, "slot sign hardware rc=%d", rc_slot);
	zassert_equal(rc_slot_rng, 0, "slot sign rng hardware rc=%d",
		      rc_slot_rng);
	zassert_true(gen_not_marker,
		     "genkey returned callback marker on hardware path");
	zassert_true(slot_r_not_marker && slot_s_not_marker,
		     "slot sign returned callback marker on hardware path");
	zassert_equal(calls, 0,
		      "callbacks invoked on hardware path: slot=%u genp=%u genr=%u signp=%u signr=%u vok=%u vbad=%u vcust=%u vback=%u bad=%u",
		      (unsigned)pt_soft_hook_calls,
		      (unsigned)pt_ec_gen_plain_calls,
		      (unsigned)pt_ec_gen_rng_calls,
		      (unsigned)pt_ec_sign_plain_calls,
		      (unsigned)pt_ec_sign_rng_calls,
		      (unsigned)pt_ec_verify_ok_calls,
		      (unsigned)pt_ec_verify_bad_calls,
		      (unsigned)pt_ec_verify_custom_calls,
		      (unsigned)pt_ec_verify_backend_calls,
		      (unsigned)pt_ec_bad_args);

	ZT_INFO("callback_takeover_and_hw_path",
		"cb_gen=%d,cb_gen_rng=%d,cb_sign=%d,cb_sign_rng=%d,cb_verify=%d,cb_slot=%d,cb_slot_rng=%d,cb_calls=%u,gen=%d,gen_rng=%d,sign=%d,sign_rng=%d,verify=%d,slot=%d,slot_rng=%d,hw_cb_calls=%u,unreg_rc=%d,unreg_ms=%lld",
		cb_rc_gen, cb_rc_gen_rng, cb_rc_sign, cb_rc_sign_rng,
		cb_rc_verify, cb_rc_slot, cb_rc_slot_rng,
		(unsigned)(cb_slot_calls + cb_gen_plain + cb_gen_rng +
			   cb_sign_plain + cb_sign_rng + cb_verify_ok +
			   cb_verify_bad + cb_verify_custom +
			   cb_verify_backend + cb_bad_args),
		rc_gen, rc_gen_rng, rc_sign, rc_sign_rng, rc_verify,
		rc_slot, rc_slot_rng, (unsigned)calls, rc_unreg,
		(long long)unreg_ms);
#endif
}

ZTEST_SUITE(otbn_deleg_soft, NULL, NULL, NULL, NULL, NULL);
