/*
 * Copyright (c) 2026 LinkedSemi
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * OTBN delegation proxy session-timeout test body (case_proxy_session_timeout).
 *
 * Purpose: prove that a proxied request fails fast when the serving core's
 * OTBN is held by a LOCAL long operation, instead of waiting for
 * CONFIG_LS_OTBN_DELEG_REPLY_TIMEOUT_MS (120 s).
 *
 * cpu1 (SERVER, uart1): p01 runs a dedicated holder thread that acquires the
 *   local OTBN session and keeps it for P01_HOLD_MS. This models a local RSA
 *   keygen (or any long local operation) occupying the engine.
 * cpu2 (CLIENT, uart5): p01 issues proxied ECDSA signatures while the engine is
 *   held and asserts the first busy request fails within BUSY_RETURN_MAX_MS
 *   with MBEDTLS_ERR_PLATFORM_HW_ACCEL_FAILED (the timeout mapping). p02 keeps
 *   retrying after the server releases and asserts the same request succeeds,
 *   proving the timeout neither broke the channel nor leaked the session.
 *
 * The client uses a fixed private scalar so it needs no genkey round trip
 * during the hold window (a genkey would itself be blocked). The signature is
 * only checked for return codes, not verified against a public key.
 *
 * Selected on BOTH cores by -DOTBN_DELEG_PROXY_TIMEOUT=1 (see the cpu<N>
 * CMakeLists and this case's test.sh). Item names are identical on both cores
 * so the dual-core matrix can pair them.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include "mbedtls/bignum.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/ecp.h"
#include "mbedtls/error.h"

#include "ls_otbn_err_mbedtls.h" /* MBEDTLS_ERR_PLATFORM_HW_ACCEL_FAILED + mapping */

#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT)
#include "mbedtls_otbn_ecdsa_mbox.h"
#define PT_IS_CLIENT 1
#else
#include "ls_otbn_config.h"
#define PT_IS_CLIENT 0
#endif

#include "ztest_glue.h"

/* How long the server holds the local OTBN session. Long enough to cover the
 * boot skew until the client reaches its first item, but far below the 120 s
 * request timeout so a miss is an obvious failure rather than a slow pass. */
#define P01_HOLD_MS 10000
/* Client search window for the busy window (p01). */
#define P01_SEARCH_MS 10000
/* Client recovery window after the server releases (p02). */
#define P02_RECOVER_MS 18000
/* A proxied request that finds the engine busy must fail within this bound;
 * the delegation session budget is 1 s by default. */
#define BUSY_RETURN_MAX_MS 3000
/* A proxied request that gets the engine should return well within this. */
#define SUCCESS_RETURN_MAX_MS 3000

/*
 * Soak (p03): the server cycles hold/release; the client must observe one busy
 * timeout and one recovery per round. Each server hold (2 s) covers the 1 s
 * budget. The server runs more cycles than the client has rounds so a client
 * round that spans two server cycles still has a hold to catch; the final
 * normal request on both cores proves no budget/owner/firmware state remains.
 */
#define P03_HOLD_MS 2000
#define P03_GAP_MS 800
#define P03_SERVER_CYCLES 36
#define P03_CLIENT_ROUNDS 20
#define P03_BUSY_SEARCH_MS 4500
#define P03_RECOVER_MS 4500

#if PT_IS_CLIENT
#define PT_SIGN mbedtls_ls_otbn_ecdsa_sign
#else
#define PT_SIGN mbedtls_ecdsa_sign
#endif

/* Deterministic digest; the exact value does not matter because only return
 * codes are asserted. */
static const uint8_t pt_hash[32] = {
	0xBA, 0x78, 0x16, 0xBF, 0x8F, 0x01, 0xCF, 0xEA,
	0x41, 0x41, 0x40, 0xDE, 0x5D, 0xAE, 0x22, 0x23,
	0xB0, 0x03, 0x61, 0xA3, 0x96, 0x17, 0x7A, 0x9C,
	0xB4, 0x10, 0xFF, 0x61, 0xF2, 0x00, 0x15, 0xAD,
};

/* Deterministic nonce source. The client proxy and the local server backend
 * both require a non-NULL f_rng for signing. */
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

/*
 * One ECDSA sign round on P-256 with a fixed private scalar (d = 1). The group
 * is loaded locally (pure software, no OTBN) and the scalar stays inside
 * [1, n-1], so the server's ALT accepts it. Returns the surface's result:
 * 0, MBEDTLS_ERR_PLATFORM_HW_ACCEL_FAILED on a timeout, or another error.
 */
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
		rc = PT_SIGN(&grp, &r, &s, &d, pt_hash, sizeof(pt_hash),
			     pt_rng, NULL);
	}

	mbedtls_mpi_free(&d);
	mbedtls_mpi_free(&s);
	mbedtls_mpi_free(&r);
	mbedtls_ecp_group_free(&grp);
	return rc;
}

#if !PT_IS_CLIENT
static struct k_sem pt_holder_done;
static int pt_holder_rc;

/* Hold the OTBN session as a LOCAL thread for the whole busy window. The
 * delegation server runs on its own thread; a request it serves cannot get the
 * mutex while this thread owns it, and the per-request budget bounds its wait. */
static void pt_hold_session_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	pt_holder_rc = ls_otbn_session_acquire(OTBN_FIRMWARE_ECC_P256_POINTOPS, 5000);
	if (pt_holder_rc == 0) {
		k_msleep(P01_HOLD_MS);
		int rel = ls_otbn_session_release();

		if (rel != 0) {
			pt_holder_rc = rel;
		}
	}
	k_sem_give(&pt_holder_done);
}
#endif /* !PT_IS_CLIENT */

ZTEST(otbn_deleg, p01_session_busy_timeout)
{
#if PT_IS_CLIENT
	int64_t t_start = k_uptime_get();
	int64_t busy_elapsed = -1;
	int attempts = 0;
	int last_rc = 0;

	/* Retry until the engine is observed busy: the server may reach its
	 * holder a moment after this core starts polling, and an early request
	 * that wins the engine returns success. */
	while ((k_uptime_get() - t_start) < P01_SEARCH_MS) {
		int64_t t0 = k_uptime_get();
		int rc = pt_sign_once();
		int64_t dt = k_uptime_get() - t0;

		attempts++;
		last_rc = rc;
		if (rc == MBEDTLS_ERR_PLATFORM_HW_ACCEL_FAILED) {
			busy_elapsed = dt;
			break;
		}
		k_msleep(100);
	}

	ZT_INFO("p01_session_busy_timeout", "client,attempts=%d,last_rc=%d,busy_ms=%lld",
		attempts, last_rc, (long long)busy_elapsed);
	zassert_true(busy_elapsed >= 0,
		     "no proxied request hit the busy engine within %d ms (last rc=%d)",
		     P01_SEARCH_MS, last_rc);
	zassert_true(busy_elapsed <= BUSY_RETURN_MAX_MS,
		     "busy proxied request took %lld ms (> %d ms); it did not use the "
		     "delegation session budget", (long long)busy_elapsed,
		     BUSY_RETURN_MAX_MS);
#else
	static struct k_thread holder;
	static K_THREAD_STACK_DEFINE(holder_stk, 4096);
	int got;

	k_sem_init(&pt_holder_done, 0, 1);
	pt_holder_rc = -1;
	k_thread_create(&holder, holder_stk, K_THREAD_STACK_SIZEOF(holder_stk),
			pt_hold_session_thread, NULL, NULL, NULL,
			K_PRIO_PREEMPT(1), 0, K_NO_WAIT);
	k_thread_name_set(&holder, "otbn_holder");

	got = k_sem_take(&pt_holder_done, K_MSEC(P01_HOLD_MS + 15000));
	ZT_INFO("p01_session_busy_timeout", "server,hold_ms=%d,returned=%d,rc=%d",
		P01_HOLD_MS, got, pt_holder_rc);
	zassert_equal(got, 0, "holder thread did not finish within the hold window");
	zassert_equal(pt_holder_rc, 0,
		      "server could not hold the OTBN session rc=%d", pt_holder_rc);
#endif
}

ZTEST(otbn_deleg, p02_recover_after_release)
{
#if PT_IS_CLIENT
	int64_t t_start = k_uptime_get();
	int64_t ok_elapsed = -1;
	int attempts = 0;
	int last_rc = 0;

	/* The hold was released when the server's p01 returned; keep retrying a
	 * little longer to absorb the remaining boot/scheduling skew. The same
	 * request that timed out must now succeed. */
	while ((k_uptime_get() - t_start) < P02_RECOVER_MS) {
		int64_t t0 = k_uptime_get();
		int rc = pt_sign_once();
		int64_t dt = k_uptime_get() - t0;

		attempts++;
		last_rc = rc;
		if (rc == 0) {
			ok_elapsed = dt;
			break;
		}
		k_msleep(100);
	}

	ZT_INFO("p02_recover_after_release", "client,attempts=%d,last_rc=%d,ok_ms=%lld",
		attempts, last_rc, (long long)ok_elapsed);
	zassert_equal(last_rc, 0,
		      "proxied request still failing %d ms after the engine was "
		      "released (last rc=%d)", P02_RECOVER_MS, last_rc);
	zassert_true(ok_elapsed <= SUCCESS_RETURN_MAX_MS,
		     "post-release proxied request took %lld ms (> %d ms)",
		     (long long)ok_elapsed, SUCCESS_RETURN_MAX_MS);
#else
	int rc = pt_sign_once();

	/* The long hold must not have corrupted the session: the local engine
	 * still signs after release. */
	ZT_INFO("p02_recover_after_release", "server,local_rc=%d", rc);
	zassert_equal(rc, 0, "local OTBN sign after release rc=%d", rc);
#endif
}

/*
 * p03 soak: repeat "busy -> timeout -> release -> success" many times.
 *
 * Server: hold the session for P03_HOLD_MS, release, small gap, repeat. Runs
 * more cycles than the client has rounds so a client round that spans two
 * server cycles still finds a hold.
 * Client: per round, wait for a busy proxied sign (rc=-112, the 1 s budget),
 * then wait for the same request to succeed; assert both and the bounds.
 *
 * If any round is off, record it and let the assertion fail (do not fix the
 * driver from the test).
 */
ZTEST(otbn_deleg, p03_soak)
{
#if PT_IS_CLIENT
	int rounds_ok = 0;
	int first_fail_round = -1;
	int last_busy_ms = -1;
	int last_rec_ms = -1;
	int64_t soak_t0 = k_uptime_get();

	for (int round = 0; round < P03_CLIENT_ROUNDS; round++) {
		int64_t ta = k_uptime_get();
		int busy_ms = -1;
		int unexpected_rc = 0;
		int rc = 0;

		while ((k_uptime_get() - ta) < P03_BUSY_SEARCH_MS) {
			int64_t t0 = k_uptime_get();
			int64_t dt;

			rc = pt_sign_once();
			dt = k_uptime_get() - t0;
			if (rc == MBEDTLS_ERR_PLATFORM_HW_ACCEL_FAILED) {
				busy_ms = (int)dt;
				break;
			}
			if (rc != 0) {
				unexpected_rc = rc;
				break;
			}
			k_msleep(50);
		}

		if (unexpected_rc != 0) {
			ZT_INFO("p03_soak", "client,round=%d,unexpected_rc=%d",
				round, unexpected_rc);
			first_fail_round = round;
			break;
		}

		{
			int64_t tb = k_uptime_get();
			int rec_ms = -1;

			rc = -1;
			while ((k_uptime_get() - tb) < P03_RECOVER_MS) {
				int64_t t0 = k_uptime_get();

				rc = pt_sign_once();
				if (rc == 0) {
					rec_ms = (int)(k_uptime_get() - t0);
					break;
				}
				k_msleep(50);
			}

			ZT_INFO("p03_soak", "client,round=%d,busy_ms=%d,rec_ok=%d,rec_ms=%d",
				round, busy_ms, rec_ms >= 0, rec_ms);

			if (busy_ms < 0 || busy_ms > BUSY_RETURN_MAX_MS ||
			    rec_ms < 0 || rec_ms > SUCCESS_RETURN_MAX_MS) {
				first_fail_round = round;
				break;
			}
			last_busy_ms = busy_ms;
			last_rec_ms = rec_ms;
		}
		rounds_ok++;
	}

	ZT_INFO("p03_soak",
		"client,rounds_ok=%d,%d,total_ms=%lld,last_busy_ms=%d,last_rec_ms=%d",
		rounds_ok, P03_CLIENT_ROUNDS,
		(long long)(k_uptime_get() - soak_t0), last_busy_ms, last_rec_ms);
	zassert_equal(first_fail_round, -1, "soak failed at round %d", first_fail_round);
	zassert_equal(rounds_ok, P03_CLIENT_ROUNDS,
		      "soak completed %d/%d rounds", rounds_ok, P03_CLIENT_ROUNDS);

	/* No residual channel/budget state: a plain proxied request still works. */
	zassert_equal(pt_sign_once(), 0, "post-soak proxied sign failed");
#else
	int cycles_ok = 0;
	int rc = 0;
	int64_t soak_t0 = k_uptime_get();

	for (int cycle = 0; cycle < P03_SERVER_CYCLES; cycle++) {
		rc = ls_otbn_session_acquire(OTBN_FIRMWARE_ECC_P256_POINTOPS, 10000);
		if (rc != 0) {
			break;
		}
		k_msleep(P03_HOLD_MS);
		rc = ls_otbn_session_release();
		if (rc != 0) {
			break;
		}
		k_msleep(P03_GAP_MS);
		cycles_ok++;
		/* Keep the server UART active across the soak: the batch harness
		 * stops on a 10 s joint silence after a peer completion marker, and
		 * the server finishes its cycles well after the client. */
		ZT_INFO("p03_soak", "server,cycle=%d", cycle);
	}

	ZT_INFO("p03_soak", "server,cycles_ok=%d,%d,total_ms=%lld,rc=%d",
		cycles_ok, P03_SERVER_CYCLES,
		(long long)(k_uptime_get() - soak_t0), rc);
	zassert_equal(cycles_ok, P03_SERVER_CYCLES,
		      "server soak cycles %d/%d rc=%d", cycles_ok,
		      P03_SERVER_CYCLES, rc);

	/* No residual owner/firmware/session state: a local sign still works. */
	zassert_equal(pt_sign_once(), 0, "post-soak local sign failed");
#endif
}

/* Same suite name as the other bodies so the harness sees one suite. */
ZTEST_SUITE(otbn_deleg, NULL, NULL, NULL, NULL, NULL);
