/*
 * Copyright (c) 2026 LinkedSemi
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * OTBN ECDSA delegation -- OTBN thread lock and slot software fallback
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
 *   p03_slot_soft_fallback (both): the application implements the server
 *       standard weak interface ls_otbn_ecdsa_slot_soft_sign() (called by the
 *       non-weak adapter otbn_deleg_mbedtls_ecdsa_sign_slot_soft()) in this
 *       image.
 *       While a local thread holds the OTBN, cpu2's slot signing requests time
 *       out on the server's thread lock and are answered by the hook. The
 *       client asserts the exact marker signature for both the plain
 *       (SIGN_SLOT) and client-nonce (SIGN_SLOT_RNG) ops; the server asserts
 *       the hook was called for both ops on slot 0.
 *
 * The strong hook definition lives in this translation unit only, so the
 * override is scoped to this case's server image.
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
#include "mbedtls_otbn_ecdsa_slot_mbox.h"
#include "ztest_glue.h"

#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT)
#include "ls_otbn_delegation.h" /* shared weak-hook declaration */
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

/* Marker bytes the override writes into r/s; distinct from any real signature
 * the OTBN path would produce. */
#define PT_MARKER_R_BASE 0xA1u
#define PT_MARKER_S_BASE 0x5Cu

static const uint8_t pt_hash[32] = {
	0xBA, 0x78, 0x16, 0xBF, 0x8F, 0x01, 0xCF, 0xEA,
	0x41, 0x41, 0x40, 0xDE, 0x5D, 0xAE, 0x22, 0x23,
	0xB0, 0x03, 0x61, 0xA3, 0x96, 0x17, 0x7A, 0x9C,
	0xB4, 0x10, 0xFF, 0x61, 0xF2, 0x00, 0x15, 0xAD,
};

static int pt_rng(void *ctx, unsigned char *out, size_t len)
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
						     with_rng ? pt_rng : NULL,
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
 * Application implementation of the standard delegation-server slot soft-sign
 * interface. It only answers when p03 arms it; otherwise it returns timeout
 * (same as when the application does not provide the interface), so the
 * server-side p01/p02 items do not accidentally satisfy a slot request.
 */
int ls_otbn_ecdsa_slot_soft_sign(
	mbedtls_ecp_group_id gid, uint32_t slot_id,
	const uint8_t *hash, size_t hash_len,
	uint8_t *r_out, uint8_t *s_out, size_t sig_len)
{
	if (!pt_soft_hook_armed) {
		return LS_OTBN_ERR_TIMEOUT;
	}
	if (r_out == NULL || s_out == NULL || hash == NULL ||
	    gid != MBEDTLS_ECP_DP_SECP256R1 ||
	    sig_len != PT_CURVE_LEN || hash_len != PT_CURVE_LEN ||
	    memcmp(hash, pt_hash, PT_CURVE_LEN) != 0) {
		return LS_OTBN_ERR_PROTO;
	}

	pt_soft_hook_last_slot = slot_id;
	pt_fill_marker(r_out, sig_len, PT_MARKER_R_BASE);
	pt_fill_marker(s_out, sig_len, PT_MARKER_S_BASE);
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

	/* Phase A asks for the plain slot op; once its marker is seen, phase B
	 * asks for the client-nonce variant. Any real OTBN signature (engine
	 * free) or error (hook not armed yet) just loops until the markers show
	 * up during the server's hold window. */
	while ((k_uptime_get() - t0) < PT_SLOT_SEARCH_MS &&
	       !(seen_plain && seen_rng)) {
		bool with_rng = seen_plain;

		last_rc = pt_slot_sign(PT_SLOT_P256, with_rng, r, s);
		attempts++;
		if (last_rc == 0 &&
		    pt_is_marker(r, sizeof(r), PT_MARKER_R_BASE) &&
		    pt_is_marker(s, sizeof(s), PT_MARKER_S_BASE)) {
			if (with_rng) {
				seen_rng = true;
			} else {
				seen_plain = true;
			}
		}
		k_msleep(50);
	}

	ZT_INFO("slot_soft_fallback",
		"client,attempts=%d,plain=%d,rng=%d,last_rc=%d,ms=%lld",
		attempts, seen_plain, seen_rng, last_rc,
		(long long)(k_uptime_get() - t0));
	zassert_true(seen_plain,
		     "no soft-fallback signature for SIGN_SLOT within %d ms (last rc=%d)",
		     PT_SLOT_SEARCH_MS, last_rc);
	zassert_true(seen_rng,
		     "no soft-fallback signature for SIGN_SLOT_RNG within %d ms (last rc=%d)",
		     PT_SLOT_SEARCH_MS, last_rc);
#else
	static struct k_thread holder;
	static K_THREAD_STACK_DEFINE(holder_stk, 4096);
	int got;

	k_sem_init(&pt_soft_holder_done, 0, 1);
	pt_soft_hook_calls = 0;
	pt_soft_hook_last_slot = 0xFFFFFFFFu;
	pt_soft_holder_rc = -1;
	pt_soft_hook_armed = true;

	k_thread_create(&holder, holder_stk, K_THREAD_STACK_SIZEOF(holder_stk),
			pt_soft_hold_thread, NULL, NULL, NULL,
			K_PRIO_PREEMPT(1), 0, K_NO_WAIT);
	k_thread_name_set(&holder, "pt_soft_holder");

	got = k_sem_take(&pt_soft_holder_done, K_MSEC(PT_HOLD_MS + 15000));
	pt_soft_hook_armed = false;

	ZT_INFO("slot_soft_fallback",
		"server,got=%d,holder_rc=%d,hook_calls=%u,slot=%u",
		got, pt_soft_holder_rc, (unsigned)pt_soft_hook_calls,
		(unsigned)pt_soft_hook_last_slot);
	zassert_equal(got, 0, "soft holder did not finish within the hold window");
	zassert_equal(pt_soft_holder_rc, 0, "holder acquire/release rc=%d",
		      pt_soft_holder_rc);
	/* Client requested both slot ops (plain and client-nonce); each got a
	 * marker response from the application hook. */
	zassert_true(pt_soft_hook_calls >= 2u,
		     "soft hook calls=%u (expected >= 2 for both slot ops)",
		     (unsigned)pt_soft_hook_calls);
	zassert_equal(pt_soft_hook_last_slot, PT_SLOT_P256,
		      "soft hook saw unexpected slot %u",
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

ZTEST_SUITE(otbn_deleg_soft, NULL, NULL, NULL, NULL, NULL);
