/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * OTBN thread-lock and slot callback dispatch tests (server only).
 *
 * Adds s19..s22 to the existing otbn_slot suite on the delegation SERVER
 * core; the whole translation unit compiles to nothing on a client image (no
 * role SKIPs). Worker threads borrow the shared two-slot stack arena.
 *
 *   s19_thread_lock_nesting  - thread lock owns the OTBN across a multi-acquire
 *                              local sign, inner session acquire/release nest on
 *                              it, and the plain non-reentrant contract remains
 *                              outside the lock.
 *   s20_thread_lock_waits    - while the lock is held, other threads wait on
 *                              the mutex with their own timeout (300 ms / 0 /
 *                              thread_lock 300 ms) and succeed after unlock.
 *   s21_thread_lock_serializes - two threads contending for the thread lock
 *                              hold it in non-overlapping intervals.
 *   s22_slot_soft_dispatch   - otbn_deleg_server_dispatch(): without a callback
 *                              the normal OTBN handler runs. A registered
 *                              callback takes over every slot signing request
 *                              (plain and client-nonce) and runs without the
 *                              OTBN thread lock, even while the OTBN is held;
 *                              an unarmed callback returns its own status
 *                              immediately; an unregistered request waits the
 *                              default timeout and returns LS_OTBN_ERR_TIMEOUT.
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

#include "ls_otbn_config.h"
#include "ls_otbn_delegation.h"
#include "ls_otbn_err.h"
#include "mbedtls_otbn_ecdsa_slot_mbox.h"
#include "otbn_delegation.h"
#include "otbn_deleg_arena.h"
#include "ztest_glue.h"

#if defined(CONFIG_LS_OTBN_DELEGATION_SERVER)

#define TL_SLOT_P256 0u
#define TL_CURVE_LEN 32u
#define TL_FIXED_RNG_BASE 0x81u

/* Unique digest for s22's own slot requests. Any other slot request reaching
 * the callback while it is registered is a concurrent peer test request and
 * is forwarded to the hardware path instead of being intercepted. */
static const uint8_t tl_hash[32] = {
	0x71, 0x9C, 0x2B, 0xE4, 0x58, 0xA3, 0x0F, 0xD6,
	0x3D, 0xC2, 0x84, 0x1B, 0x6E, 0xF0, 0x49, 0xA7,
	0x25, 0xBE, 0x93, 0x0C, 0x67, 0xD8, 0x41, 0xFA,
	0x8E, 0x34, 0x5B, 0xE1, 0x9A, 0x70, 0xC5, 0x16,
};

static int tl_rng(void *ctx, unsigned char *out, size_t len)
{
	static uint32_t s = 0x2468ACE1u;

	(void)ctx;
	for (size_t i = 0; i < len; i++) {
		s = s * 1103515245u + 12345u;
		out[i] = (uint8_t)(s >> 16);
	}
	return 0;
}

static int tl_sign_once(void)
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
					tl_hash, sizeof(tl_hash), tl_rng, NULL);
	}

	mbedtls_mpi_free(&d);
	mbedtls_mpi_free(&s);
	mbedtls_mpi_free(&r);
	mbedtls_ecp_group_free(&grp);
	return rc;
}

ZTEST(otbn_slot, s19_thread_lock_nesting)
{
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
		rc_sign1 = tl_sign_once();
		rc_nested_acq = ls_otbn_session_acquire(
			OTBN_FIRMWARE_ECC_P256_POINTOPS, 100);
		if (rc_nested_acq == 0) {
			rc_nested_rel = ls_otbn_session_release();
		}
		rc_sign2 = tl_sign_once();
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
	rc_sign3 = tl_sign_once();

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
}

struct tl_wait_ctx {
	struct k_sem *done;
	otbn_timeout_ms timeout_ms;
	bool thread_lock;
	int rc;
	int64_t elapsed_ms;
};

static void tl_wait_thread(void *p1, void *p2, void *p3)
{
	struct tl_wait_ctx *ctx = p1;
	int64_t t0 = k_uptime_get();

	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	if (ctx->thread_lock) {
		ctx->rc = ls_otbn_thread_lock(ctx->timeout_ms);
	} else {
		ctx->rc = ls_otbn_session_acquire(
			OTBN_FIRMWARE_ECC_P256_POINTOPS, ctx->timeout_ms);
	}
	ctx->elapsed_ms = k_uptime_get() - t0;
	if (ctx->rc == 0) {
		if (ctx->thread_lock) {
			(void)ls_otbn_thread_unlock();
		} else {
			(void)ls_otbn_session_release();
		}
	}
	k_sem_give(ctx->done);
}

static int tl_run_waiter(struct tl_wait_ctx *ctx, struct k_sem *done,
			 const char *what)
{
	int slot = otbn_worker_slot_alloc();

	if (slot < 0) {
		return -ENOSPC;
	}
	k_sem_init(done, 0, 1);
	ctx->done = done;
	k_thread_create(otbn_worker_thread(slot), otbn_worker_stack(slot),
			otbn_worker_stack_size(), tl_wait_thread, ctx,
			NULL, NULL, K_PRIO_PREEMPT(6), 0, K_NO_WAIT);
	k_thread_name_set(otbn_worker_thread(slot), what);
	return otbn_worker_wait_and_recycle(slot, done, K_MSEC(4000), what);
}

ZTEST(otbn_slot, s20_thread_lock_waits)
{
	struct tl_wait_ctx wa = { .timeout_ms = 300,  .thread_lock = false, .rc = -1, .elapsed_ms = -1 };
	struct tl_wait_ctx wb = { .timeout_ms = 0,    .thread_lock = false, .rc = -1, .elapsed_ms = -1 };
	struct tl_wait_ctx wc = { .timeout_ms = 300,  .thread_lock = true,  .rc = -1, .elapsed_ms = -1 };
	struct tl_wait_ctx wd = { .timeout_ms = 3000, .thread_lock = false, .rc = -1, .elapsed_ms = -1 };
	static struct k_sem sem_a, sem_b, sem_c, sem_d;
	int rc_a = -1, rc_b = -1, rc_c = -1;
	int lock_rc;
	int unlock_rc = -1;
	int slot_d = -1;
	int wait_d = -1;
	int sign_rc = -1;

	lock_rc = ls_otbn_thread_lock(1000);
	if (lock_rc == 0) {
		rc_a = tl_run_waiter(&wa, &sem_a, "tl_wait_a");
		rc_b = tl_run_waiter(&wb, &sem_b, "tl_wait_b");
		rc_c = tl_run_waiter(&wc, &sem_c, "tl_wait_c");

		slot_d = otbn_worker_slot_alloc();
		if (slot_d >= 0) {
			k_sem_init(&sem_d, 0, 1);
			wd.done = &sem_d;
			k_thread_create(otbn_worker_thread(slot_d),
					otbn_worker_stack(slot_d),
					otbn_worker_stack_size(), tl_wait_thread,
					&wd, NULL, NULL, K_PRIO_PREEMPT(6), 0,
					K_NO_WAIT);
			k_thread_name_set(otbn_worker_thread(slot_d),
					  "tl_wait_d");
			k_msleep(300);
			unlock_rc = ls_otbn_thread_unlock();
			wait_d = otbn_worker_wait_and_recycle(
				slot_d, &sem_d, K_MSEC(4000), "tl_wait_d");
		} else {
			unlock_rc = ls_otbn_thread_unlock();
		}
		sign_rc = tl_sign_once();
	}

	/* Assertions after every path that might abort has released the lock. */
	zassert_equal(lock_rc, 0, "thread lock failed rc=%d", lock_rc);
	zassert_equal(unlock_rc, 0, "thread unlock rc=%d", unlock_rc);
	zassert_true(slot_d >= 0, "no arena slot for waiter d");

	zassert_equal(rc_a, 0, "waiter a sem rc=%d", rc_a);
	zassert_equal(wa.rc, -EBUSY, "waiter a acquire rc=%d", wa.rc);
	zassert_true(wa.elapsed_ms >= 200 && wa.elapsed_ms <= 1500,
		     "waiter a elapsed=%lld ms", (long long)wa.elapsed_ms);

	zassert_equal(rc_b, 0, "waiter b sem rc=%d", rc_b);
	zassert_equal(wb.rc, -EBUSY, "waiter b acquire rc=%d", wb.rc);
	zassert_true(wb.elapsed_ms <= 200, "waiter b elapsed=%lld ms",
		     (long long)wb.elapsed_ms);

	zassert_equal(rc_c, 0, "waiter c sem rc=%d", rc_c);
	zassert_equal(wc.rc, -EBUSY, "waiter c thread lock rc=%d", wc.rc);
	zassert_true(wc.elapsed_ms >= 200 && wc.elapsed_ms <= 1500,
		     "waiter c elapsed=%lld ms", (long long)wc.elapsed_ms);

	zassert_equal(wait_d, 0, "waiter d sem rc=%d", wait_d);
	zassert_equal(wd.rc, 0, "waiter d acquire rc=%d", wd.rc);
	zassert_true(wd.elapsed_ms >= 250 && wd.elapsed_ms <= 3500,
		     "waiter d elapsed=%lld ms", (long long)wd.elapsed_ms);

	zassert_equal(sign_rc, 0, "local sign after waiters rc=%d", sign_rc);

	ZT_INFO("thread_lock_waits",
		"a=%lld,b=%lld,c=%lld,d=%lld,ok=1",
		(long long)wa.elapsed_ms, (long long)wb.elapsed_ms,
		(long long)wc.elapsed_ms, (long long)wd.elapsed_ms);
}

struct tl_serial_ctx {
	struct k_sem *start;
	struct k_sem *started;
	struct k_sem *done;
	int rc;
	int64_t wait_ms;
	int64_t start_ms;
	int64_t end_ms;
};

static void tl_serial_worker(void *p1, void *p2, void *p3)
{
	struct tl_serial_ctx *ctx = p1;
	int64_t t0;
	int rel;

	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	(void)k_sem_take(ctx->start, K_FOREVER);
	t0 = k_uptime_get();
	ctx->rc = ls_otbn_thread_lock(3000);
	ctx->wait_ms = k_uptime_get() - t0;
	if (ctx->rc == 0) {
		ctx->start_ms = k_uptime_get();
		/* Signal while still holding so the peer starts contending now. */
		if (ctx->started != NULL) {
			k_sem_give(ctx->started);
		}
		ctx->rc = tl_sign_once();
		k_msleep(80);
		ctx->end_ms = k_uptime_get();
		rel = ls_otbn_thread_unlock();
		if (ctx->rc == 0) {
			ctx->rc = rel;
		}
	} else if (ctx->started != NULL) {
		k_sem_give(ctx->started);
	}
	k_sem_give(ctx->done);
}

ZTEST(otbn_slot, s21_thread_lock_serializes)
{
	struct tl_serial_ctx a = { .rc = -1, .wait_ms = -1,
				   .start_ms = -1, .end_ms = -1 };
	struct tl_serial_ctx b = { .rc = -1, .wait_ms = -1,
				   .start_ms = -1, .end_ms = -1 };
	static struct k_sem start_a, start_b, started_a, done_a, done_b;
	int slot_a = otbn_worker_slot_alloc();
	int slot_b = otbn_worker_slot_alloc();
	int got_a = -1, got_b = -1, got_started = -1;

	if (slot_a >= 0 && slot_b >= 0) {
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

		k_thread_create(otbn_worker_thread(slot_a),
				otbn_worker_stack(slot_a),
				otbn_worker_stack_size(), tl_serial_worker,
				&a, NULL, NULL, K_PRIO_PREEMPT(6), 0,
				K_NO_WAIT);
		k_sem_give(&start_a);
		/* Wait until A actually holds the lock, then start B. */
		got_started = k_sem_take(&started_a, K_MSEC(1000));

		k_thread_create(otbn_worker_thread(slot_b),
				otbn_worker_stack(slot_b),
				otbn_worker_stack_size(), tl_serial_worker,
				&b, NULL, NULL, K_PRIO_PREEMPT(6), 0,
				K_NO_WAIT);
		k_sem_give(&start_b);

		got_a = otbn_worker_wait_and_recycle(slot_a, &done_a,
						     K_MSEC(3000), "tl_ser_a");
		got_b = otbn_worker_wait_and_recycle(slot_b, &done_b,
						     K_MSEC(3000), "tl_ser_b");
	} else {
		if (slot_a >= 0) {
			otbn_worker_slot_release(slot_a);
		}
		if (slot_b >= 0) {
			otbn_worker_slot_release(slot_b);
		}
	}

	zassert_true(slot_a >= 0 && slot_b >= 0, "arena slots a=%d b=%d",
		     slot_a, slot_b);
	zassert_equal(got_started, 0, "worker a did not signal start rc=%d",
		      got_started);
	zassert_equal(got_a, 0, "worker a sem rc=%d", got_a);
	zassert_equal(got_b, 0, "worker b sem rc=%d", got_b);
	zassert_equal(a.rc, 0, "worker a rc=%d", a.rc);
	zassert_equal(b.rc, 0, "worker b rc=%d", b.rc);
	/* B must have waited for A's hold, not acquired a free lock. */
	zassert_true(b.wait_ms >= 40, "worker b did not contend (wait=%lld ms)",
		     (long long)b.wait_ms);
	zassert_true(b.start_ms >= a.end_ms,
		     "thread lock sections overlapped: A [%lld,%lld] B [%lld,%lld]",
		     (long long)a.start_ms, (long long)a.end_ms,
		     (long long)b.start_ms, (long long)b.end_ms);

	ZT_INFO("thread_lock_serializes",
		"a=%lld..%lld,b=%lld..%lld,b_wait=%lld,ok=1",
		(long long)a.start_ms, (long long)a.end_ms,
		(long long)b.start_ms, (long long)b.end_ms,
		(long long)b.wait_ms);
}

/* ---------------------------------------------------------------- s22 */

#define TL_MARKER_R_BASE 0xA1u
#define TL_MARKER_S_BASE 0x5Cu

static uint8_t tl_slot_id_buf[32] __aligned(32);
static uint8_t tl_hash_buf[32] __aligned(32);
static uint8_t tl_r_buf[32] __aligned(32);
static uint8_t tl_s_buf[32] __aligned(32);

static volatile bool tl_soft_armed;
static volatile uint32_t tl_soft_calls;
static volatile uint32_t tl_soft_last_slot;

static void tl_fill_marker(uint8_t *buf, size_t len, uint8_t base)
{
	for (size_t i = 0; i < len; i++) {
		buf[i] = (uint8_t)(base + i);
	}
}

static bool tl_is_marker(const uint8_t *buf, size_t len, uint8_t base)
{
	for (size_t i = 0; i < len; i++) {
		if (buf[i] != (uint8_t)(base + i)) {
			return false;
		}
	}
	return true;
}

static bool tl_is_own_slot_request(const mbedtls_ecp_group *grp,
				   const mbedtls_mpi *d,
				   const unsigned char *buf, size_t blen)
{
	mbedtls_ecp_group_id key_gid;
	const uint8_t *key_d;
	size_t key_len;
	mbedtls_mpi expected;
	int rc;

	if (grp == NULL || d == NULL || buf == NULL ||
	    grp->id != MBEDTLS_ECP_DP_SECP256R1 || blen != TL_CURVE_LEN ||
	    memcmp(buf, tl_hash, TL_CURVE_LEN) != 0) {
		return false;
	}
	rc = ls_otbn_ecdsa_key_slot_get(TL_SLOT_P256, &key_gid, &key_d, &key_len);
	if (rc != 0 || key_d == NULL || key_gid != grp->id ||
	    key_len != TL_CURVE_LEN) {
		return false;
	}
	mbedtls_mpi_init(&expected);
	rc = mbedtls_mpi_read_binary_le(&expected, key_d, key_len);
	if (rc == 0 && mbedtls_mpi_cmp_mpi(&expected, d) != 0) {
		rc = LS_OTBN_ERR_PROTO;
	}
	mbedtls_mpi_free(&expected);
	return rc == 0;
}

static int tl_slot_soft_sign(
	mbedtls_ecp_group *grp,
	mbedtls_mpi *r, mbedtls_mpi *s,
	const mbedtls_mpi *d,
	const unsigned char *buf, size_t blen,
	int (*f_rng)(void *, unsigned char *, size_t), void *p_rng)
{
	uint8_t r_raw[TL_CURVE_LEN];
	uint8_t s_raw[TL_CURVE_LEN];
	int rc;

	if (grp == NULL || r == NULL || s == NULL || d == NULL ||
	    buf == NULL || f_rng == NULL) {
		return LS_OTBN_ERR_PROTO;
	}
	if (!tl_is_own_slot_request(grp, d, buf, blen)) {
		/* Another test running on the peer core sent this slot request
		 * while s22's callback is globally registered; keep it on the
		 * normal hardware path instead of hijacking it. */
		return mbedtls_ecdsa_sign(grp, r, s, d, buf, blen, f_rng, p_rng);
	}
	if (!tl_soft_armed) {
		return LS_OTBN_ERR_TIMEOUT;
	}
	if (p_rng != NULL) {
		uint8_t nonce[TL_CURVE_LEN];

		rc = f_rng(p_rng, nonce, sizeof(nonce));
		if (rc != 0 ||
		    !tl_is_marker(nonce, sizeof(nonce), TL_FIXED_RNG_BASE)) {
			return LS_OTBN_ERR_PROTO;
		}
	}

	tl_fill_marker(r_raw, sizeof(r_raw), TL_MARKER_R_BASE);
	tl_fill_marker(s_raw, sizeof(s_raw), TL_MARKER_S_BASE);
	rc = mbedtls_mpi_read_binary_le(r, r_raw, sizeof(r_raw));
	if (rc == 0) {
		rc = mbedtls_mpi_read_binary_le(s, s_raw, sizeof(s_raw));
	}
	if (rc != 0) {
		return rc;
	}
	tl_soft_last_slot = TL_SLOT_P256;
	tl_soft_calls++;
	return 0;
}

static void tl_prepare_req(struct otbn_delegate_params *req, uint8_t op)
{
	uint32_t slot_id = TL_SLOT_P256;

	memset(tl_slot_id_buf, 0, sizeof(tl_slot_id_buf));
	memcpy(tl_slot_id_buf, &slot_id, sizeof(slot_id));
	memset(tl_hash_buf, 0, sizeof(tl_hash_buf));
	memcpy(tl_hash_buf, tl_hash, sizeof(tl_hash));
	memset(tl_r_buf, 0, sizeof(tl_r_buf));
	/* Nonce bytes for SIGN_SLOT_RNG; also a valid scalar for hardware sign. */
	tl_fill_marker(tl_r_buf, TL_CURVE_LEN, TL_FIXED_RNG_BASE);
	memset(tl_s_buf, 0, sizeof(tl_s_buf));
	otbn_deleg_cache_flush(tl_slot_id_buf, sizeof(tl_slot_id_buf));
	otbn_deleg_cache_flush(tl_hash_buf, sizeof(tl_hash_buf));
	otbn_deleg_cache_flush(tl_r_buf, sizeof(tl_r_buf));
	otbn_deleg_cache_flush(tl_s_buf, sizeof(tl_s_buf));

	memset(req, 0, sizeof(*req));
	req->op = op;
	req->arg[0] = (uint32_t)MBEDTLS_ECP_DP_SECP256R1;
	req->arg[1] = sizeof(tl_hash);
	req->data[0] = tl_slot_id_buf;
	req->data[1] = tl_hash_buf;
	req->data[2] = tl_r_buf;
	req->data[3] = tl_s_buf;
}

static void tl_assert_rs_in_range(const uint8_t *r_le, const uint8_t *s_le)
{
	mbedtls_ecp_group grp;
	mbedtls_mpi r, s;
	int rc;

	mbedtls_ecp_group_init(&grp);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);

	rc = mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP256R1);
	zassert_equal(rc, 0, "load P256 failed: %d", rc);
	rc = mbedtls_mpi_read_binary_le(&r, r_le, TL_CURVE_LEN);
	zassert_equal(rc, 0, "read r failed: %d", rc);
	rc = mbedtls_mpi_read_binary_le(&s, s_le, TL_CURVE_LEN);
	zassert_equal(rc, 0, "read s failed: %d", rc);
	zassert_true(mbedtls_mpi_cmp_int(&r, 0) > 0 &&
		     mbedtls_mpi_cmp_mpi(&r, &grp.N) < 0, "r out of range");
	zassert_true(mbedtls_mpi_cmp_int(&s, 0) > 0 &&
		     mbedtls_mpi_cmp_mpi(&s, &grp.N) < 0, "s out of range");

	mbedtls_ecp_group_free(&grp);
	mbedtls_mpi_free(&r);
	mbedtls_mpi_free(&s);
}

static struct k_sem tl_hold_ready;
static struct k_sem tl_hold_release;
static struct k_sem tl_hold_done;
static int tl_hold_rc;

static void tl_holder_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	tl_hold_rc = ls_otbn_session_acquire(
		OTBN_FIRMWARE_ECC_P256_POINTOPS, 5000);
	if (tl_hold_rc == 0) {
		k_sem_give(&tl_hold_ready);
		(void)k_sem_take(&tl_hold_release, K_FOREVER);
		int rel = ls_otbn_session_release();

		if (rel != 0) {
			tl_hold_rc = rel;
		}
	} else {
		k_sem_give(&tl_hold_ready);
	}
	k_sem_give(&tl_hold_done);
}

ZTEST(otbn_slot, s22_slot_soft_dispatch)
{
	struct otbn_delegate_params req;
	struct otbn_delegate_params reply;
	int rc_norm;
	int rc_free = -1;
	int rc_plain = -1;
	int rc_rng = -1;
	int rc_unarmed = -1;
	int rc_unregistered_held = -1;
	bool free_r_ok = false;
	bool free_s_ok = false;
	bool plain_r_ok = false;
	bool plain_s_ok = false;
	bool rng_r_ok = false;
	bool rng_s_ok = false;
	uint32_t norm_hook_calls = 0;
	uint32_t free_hook_calls = 0;
	uint32_t plain_hook_calls = 0;
	uint32_t rng_hook_calls = 0;
	uint32_t unregistered_hook_calls = 0;
	uint32_t plain_slot = 0xFFFFFFFFu;
	int64_t free_elapsed_ms = -1;
	int64_t plain_elapsed_ms = -1;
	int64_t rng_elapsed_ms = -1;
	int64_t unarmed_elapsed_ms = -1;
	int64_t unregistered_elapsed_ms = -1;
	int64_t t0;
	int slot;
	int got_ready;
	int wait_rc = -1;

	/* Normal path: no callback registered, handler runs, OTBN sign used. */
	ls_otbn_deleg_server_ecdsa_key_slot_sign_cb_unregister();
	tl_soft_armed = false;
	tl_soft_calls = 0;
	tl_prepare_req(&req, OTBN_DELEG_OP_MBEDTLS_ECDSA_SIGN_SLOT);
	memset(&reply, 0, sizeof(reply));
	rc_norm = otbn_deleg_server_dispatch(&req, &reply);
	norm_hook_calls = tl_soft_calls;

	zassert_equal(rc_norm, 0, "normal dispatch rc=%d", rc_norm);
	zassert_equal(norm_hook_calls, 0, "soft callback called on normal path");
	zassert_equal(reply.data[2], tl_r_buf, "reply r pointer mismatch");
	zassert_equal(reply.data[3], tl_s_buf, "reply s pointer mismatch");
	zassert_false(tl_is_marker(tl_r_buf, sizeof(tl_r_buf), TL_MARKER_R_BASE),
		      "normal path returned hook marker r");
	tl_assert_rs_in_range(tl_r_buf, tl_s_buf);

	/* Register the callback: it takes over every slot signing request, even
	 * while the OTBN is free, and runs without the OTBN thread lock. */
	ls_otbn_deleg_server_ecdsa_key_slot_sign_cb_register(tl_slot_soft_sign);
	tl_soft_armed = true;
	tl_soft_calls = 0;
	tl_soft_last_slot = 0xFFFFFFFFu;
	tl_prepare_req(&req, OTBN_DELEG_OP_MBEDTLS_ECDSA_SIGN_SLOT);
	memset(&reply, 0, sizeof(reply));
	t0 = k_uptime_get();
	rc_free = otbn_deleg_server_dispatch(&req, &reply);
	free_elapsed_ms = k_uptime_get() - t0;
	free_hook_calls = tl_soft_calls;
	free_r_ok = tl_is_marker(tl_r_buf, sizeof(tl_r_buf),
				 TL_MARKER_R_BASE);
	free_s_ok = tl_is_marker(tl_s_buf, sizeof(tl_s_buf),
				 TL_MARKER_S_BASE);
	zassert_equal(rc_free, 0, "registered free dispatch rc=%d", rc_free);
	zassert_equal(free_hook_calls, 1,
		      "slot callback calls while OTBN free=%u",
		      (unsigned)free_hook_calls);
	zassert_true(free_r_ok && free_s_ok,
		     "free callback path did not return marker r/s");

	slot = otbn_worker_slot_alloc();
	zassert_true(slot >= 0, "no arena slot for holder");
	k_sem_init(&tl_hold_ready, 0, 1);
	k_sem_init(&tl_hold_release, 0, 1);
	k_sem_init(&tl_hold_done, 0, 1);
	tl_hold_rc = -1;
	k_thread_create(otbn_worker_thread(slot), otbn_worker_stack(slot),
			otbn_worker_stack_size(), tl_holder_thread,
			NULL, NULL, NULL, K_PRIO_PREEMPT(6), 0, K_NO_WAIT);
	k_thread_name_set(otbn_worker_thread(slot), "tl_holder");
	got_ready = k_sem_take(&tl_hold_ready, K_MSEC(2000));

	if (got_ready == 0 && tl_hold_rc == 0) {
		tl_soft_armed = true;
		tl_soft_calls = 0;
		tl_soft_last_slot = 0xFFFFFFFFu;

		/* Held OTBN + registered callback: callback runs directly, no
		 * wait for the default lock timeout. */
		tl_prepare_req(&req, OTBN_DELEG_OP_MBEDTLS_ECDSA_SIGN_SLOT);
		memset(&reply, 0, sizeof(reply));
		t0 = k_uptime_get();
		rc_plain = otbn_deleg_server_dispatch(&req, &reply);
		plain_elapsed_ms = k_uptime_get() - t0;
		plain_r_ok = tl_is_marker(tl_r_buf, sizeof(tl_r_buf),
					  TL_MARKER_R_BASE);
		plain_s_ok = tl_is_marker(tl_s_buf, sizeof(tl_s_buf),
					  TL_MARKER_S_BASE);
		plain_hook_calls = tl_soft_calls;
		plain_slot = tl_soft_last_slot;

		tl_prepare_req(&req, OTBN_DELEG_OP_MBEDTLS_ECDSA_SIGN_SLOT_RNG);
		memset(&reply, 0, sizeof(reply));
		t0 = k_uptime_get();
		rc_rng = otbn_deleg_server_dispatch(&req, &reply);
		rng_elapsed_ms = k_uptime_get() - t0;
		rng_r_ok = tl_is_marker(tl_r_buf, sizeof(tl_r_buf),
					TL_MARKER_R_BASE);
		rng_s_ok = tl_is_marker(tl_s_buf, sizeof(tl_s_buf),
					TL_MARKER_S_BASE);
		rng_hook_calls = tl_soft_calls;

		/* Unarmed callback: still called directly (no lock wait) and
		 * returns its own timeout status. */
		tl_soft_armed = false;
		tl_prepare_req(&req, OTBN_DELEG_OP_MBEDTLS_ECDSA_SIGN_SLOT);
		memset(&reply, 0, sizeof(reply));
		t0 = k_uptime_get();
		rc_unarmed = otbn_deleg_server_dispatch(&req, &reply);
		unarmed_elapsed_ms = k_uptime_get() - t0;

		/* Unregistered: wait the image default timeout and report
		 * timeout without any callback. */
		ls_otbn_deleg_server_ecdsa_key_slot_sign_cb_unregister();
		tl_soft_armed = true;
		tl_prepare_req(&req, OTBN_DELEG_OP_MBEDTLS_ECDSA_SIGN_SLOT);
		memset(&reply, 0, sizeof(reply));
		t0 = k_uptime_get();
		rc_unregistered_held = otbn_deleg_server_dispatch(&req, &reply);
		unregistered_elapsed_ms = k_uptime_get() - t0;
		unregistered_hook_calls = tl_soft_calls;
	}

	/* Stop the holder before asserting so a failure cannot leave OTBN held. */
	k_sem_give(&tl_hold_release);
	wait_rc = otbn_worker_wait_and_recycle(slot, &tl_hold_done,
					       K_MSEC(3000), "tl_holder");
	ls_otbn_deleg_server_ecdsa_key_slot_sign_cb_unregister();

	zassert_equal(got_ready, 0, "holder not ready rc=%d", got_ready);
	zassert_equal(tl_hold_rc, 0, "holder acquire/release rc=%d", tl_hold_rc);
	zassert_equal(wait_rc, 0, "holder sem rc=%d", wait_rc);
	zassert_true(free_elapsed_ms >= 0 &&
		     free_elapsed_ms < (int64_t)LS_OTBN_DELEG_SESSION_TIMEOUT_MS - 500,
		     "free callback reply took %lld ms",
		     (long long)free_elapsed_ms);
	zassert_equal(rc_plain, 0, "soft plain dispatch rc=%d", rc_plain);
	zassert_true(plain_r_ok && plain_s_ok,
		     "soft plain dispatch did not return marker r/s");
	zassert_equal(plain_hook_calls, 1, "hook calls after plain=%u",
		      (unsigned)plain_hook_calls);
	zassert_equal(plain_slot, TL_SLOT_P256, "hook slot=%u",
		      (unsigned)plain_slot);
	zassert_true(plain_elapsed_ms >= 0 &&
		     plain_elapsed_ms < (int64_t)LS_OTBN_DELEG_SESSION_TIMEOUT_MS - 500,
		     "plain callback waited %lld ms (default lock timeout %u ms)",
		     (long long)plain_elapsed_ms,
		     (unsigned)LS_OTBN_DELEG_SESSION_TIMEOUT_MS);
	zassert_equal(rc_rng, 0, "soft rng dispatch rc=%d", rc_rng);
	zassert_true(rng_r_ok && rng_s_ok,
		     "soft rng dispatch did not return marker r/s");
	zassert_equal(rng_hook_calls, 2, "hook calls after rng=%u",
		      (unsigned)rng_hook_calls);
	zassert_true(rng_elapsed_ms >= 0 &&
		     rng_elapsed_ms < (int64_t)LS_OTBN_DELEG_SESSION_TIMEOUT_MS - 500,
		     "rng callback waited %lld ms (default lock timeout %u ms)",
		     (long long)rng_elapsed_ms,
		     (unsigned)LS_OTBN_DELEG_SESSION_TIMEOUT_MS);
	zassert_equal(rc_unarmed, LS_OTBN_ERR_TIMEOUT,
		      "unarmed hook status rc=%d", rc_unarmed);
	zassert_true(unarmed_elapsed_ms >= 0 &&
		     unarmed_elapsed_ms < (int64_t)LS_OTBN_DELEG_SESSION_TIMEOUT_MS - 500,
		     "unarmed callback waited %lld ms (default lock timeout %u ms)",
		     (long long)unarmed_elapsed_ms,
		     (unsigned)LS_OTBN_DELEG_SESSION_TIMEOUT_MS);
	zassert_equal(rc_unregistered_held, LS_OTBN_ERR_TIMEOUT,
		      "unregistered held dispatch rc=%d",
		      rc_unregistered_held);
	zassert_equal(unregistered_hook_calls, rng_hook_calls,
		      "callback called after unregister (%u -> %u)",
		      (unsigned)rng_hook_calls,
		      (unsigned)unregistered_hook_calls);
	zassert_true(unregistered_elapsed_ms >=
		     (int64_t)LS_OTBN_DELEG_SESSION_TIMEOUT_MS - 200,
		     "unregistered held request waited only %lld ms (default %u ms)",
		     (long long)unregistered_elapsed_ms,
		     (unsigned)LS_OTBN_DELEG_SESSION_TIMEOUT_MS);

	ZT_INFO("slot_soft_dispatch",
		"norm_rc=%d,free_rc=%d,free_calls=%u,plain_rc=%d,rng_rc=%d,unarmed_rc=%d,unreg_held_rc=%d,free_ms=%lld,plain_ms=%lld,rng_ms=%lld,unarmed_ms=%lld,unreg_ms=%lld,ok=1",
		rc_norm, rc_free, (unsigned)free_hook_calls, rc_plain, rc_rng,
		rc_unarmed, rc_unregistered_held,
		(long long)free_elapsed_ms,
		(long long)plain_elapsed_ms,
		(long long)rng_elapsed_ms,
		(long long)unarmed_elapsed_ms,
		(long long)unregistered_elapsed_ms);
}

#endif /* CONFIG_LS_OTBN_DELEGATION_SERVER */
