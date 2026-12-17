/*
 * Copyright (c) 2026 LinkedSemi
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * OTBN RSA delegation test body (case_rsa_delegation only).
 *
 * Compiled INSTEAD OF otbn_delegation_test.c when OTBN_DELEG_RSA is set (see
 * the cpu<N>/CMakeLists.txt), so the RSA item set runs on its own and its
 * channel-masking item cannot wedge the ECDSA matrix (the ECDSA items would be
 * linked too, and the link order is by name -- 'r' < 't').
 *
 * Items run on BOTH cores, each on its own backend:
 *   cpu2 (CLIENT, uart5): the explicit proxy mbedtls_ls_otbn_rsa_modexp_
 *                         encrypt()/_decrypt() -- every call is a real mbox
 *                         round-trip to cpu1.
 *   cpu1 (SERVER, uart1): the local byte-level backend
 *                         mbedtls_ls_otbn_rsa_modexp() (rsa_alt.c) -- the
 *                         independent reference the proxied result is checked
 *                         against.
 * So a double PASS on r01/r02/r03 means "channel up + proxy round-trip correct
 * AND local backend correct".
 *
 * r90 is client-only: masking the client's otbn_crypto channel, the explicit
 * RSA call must give up (bus timeout) rather than return a locally computed
 * result -- software RSA would return rc=0 at once, so no correct result alone
 * could tell a real round-trip from a local fallback. It runs LAST because it
 * leaves the channel unusable; the server registers it for name symmetry and
 * takes the SKIP branch.
 */

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/mbox.h>
#include <zephyr/sys_clock.h>

#include "ztest_glue.h"

#include "mbedtls_otbn_rsa_mbox.h"
#include "otbn_delegation_rsa_vectors.h"
#include "otbn_deleg_arena.h"

#define RSA_MAX_BYTES 512	/* 4096-bit modulus */

/*
 * Backend dispatch. The two entry points have different shapes: the client's
 * _encrypt/_decrypt take (in, exp-or-d, n, n_size_bits, out); the server's
 * byte-level backend takes (in, out, exp-or-d, n, num_bytes, is_public). Both
 * work on big-endian buffers of n_size_bits/8 bytes.
 */
#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT)
#define RSA_HAVE_BACKEND 1
#define RSA_ENCRYPT(in, exp, n, bits, out) \
	mbedtls_ls_otbn_rsa_modexp_encrypt((in), (exp), (n), (bits), (out))
#define RSA_DECRYPT(in, d, n, bits, out) \
	mbedtls_ls_otbn_rsa_modexp_decrypt((in), (d), (n), (bits), (out))
#elif defined(CONFIG_MBEDTLS_RSA_LINKEDSEMI_OTBN_ALT)
#define RSA_HAVE_BACKEND 1
#define RSA_ENCRYPT(in, exp, n, bits, out) \
	mbedtls_ls_otbn_rsa_modexp((in), (out), (exp), (n), (bits) / 8U, true)
#define RSA_DECRYPT(in, d, n, bits, out) \
	mbedtls_ls_otbn_rsa_modexp((in), (out), (d), (n), (bits) / 8U, false)
#else
#define RSA_HAVE_BACKEND 0
#endif

/* Wall-clock ms timing: a modexp is slow enough that k_cycle_get_32()'s 32-bit
 * delta would wrap (2^32 / CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC, ~7.16 s on this
 * board), and r90 deliberately waits for the bus bound (CONFIG_LS_OTBN_DELEG_REPLY_TIMEOUT_MS). k_uptime_get() is 64-bit ms. */
static void rsa_roundtrip(const uint8_t *n, const uint8_t *e, const uint8_t *d,
			  const uint8_t *m, uint32_t n_bits, const char *tag)
{
#if RSA_HAVE_BACKEND
	static __attribute__((aligned(32))) uint8_t c[RSA_MAX_BYTES];
	static __attribute__((aligned(32))) uint8_t m2[RSA_MAX_BYTES];
	const size_t nb = n_bits / 8U;
	size_t diff = nb;
	int64_t t0;
	int rc_e, rc_d;

	t0 = k_uptime_get();
	rc_e = RSA_ENCRYPT(m, e, n, n_bits, c);
	ZT_INFO("rsa_enc", "%s,rc=%d,ms=%d", tag, rc_e, (int)(k_uptime_get() - t0));
	zassert_equal(rc_e, 0, "%s: RSA modexp (public) rc=%d", tag, rc_e);

	t0 = k_uptime_get();
	rc_d = RSA_DECRYPT(c, d, n, n_bits, m2);
	ZT_INFO("rsa_dec", "%s,rc=%d,ms=%d", tag, rc_d, (int)(k_uptime_get() - t0));
	zassert_equal(rc_d, 0, "%s: RSA modexp (private) rc=%d", tag, rc_d);

	for (size_t i = 0; i < nb; i++) {
		if (m2[i] != m[i]) {
			diff = i;
			break;
		}
	}
	zassert_true(diff == nb,
		     "%s: modexp round-trip mismatch at byte %u (m' != m)",
		     tag, (unsigned)diff);
	ZT_INFO("rsa_roundtrip", "%s,bits=%u,ok=1", tag, (unsigned)n_bits);
#else
	ARG_UNUSED(n); ARG_UNUSED(e); ARG_UNUSED(d); ARG_UNUSED(m);
	ARG_UNUSED(n_bits); ARG_UNUSED(tag);
	ztest_test_skip();
#endif
}

ZTEST(otbn_deleg, r01_rsa_modexp_roundtrip_2048)
{
	rsa_roundtrip(rsa2048_n, rsa2048_e, rsa2048_d, rsa2048_m, 2048, "rsa2048");
}

ZTEST(otbn_deleg, r02_rsa_modexp_roundtrip_4096)
{
	rsa_roundtrip(rsa4096_n, rsa4096_e, rsa4096_d, rsa4096_m, 4096, "rsa4096");
}

/*
 * r03: modulus sizes neither side implements must be rejected, never silently
 * computed. The sizes must fall outside BOTH whitelists, which have diverged:
 * the client delegates only 2048/3072/4096 (mbedtls_otbn_rsa_mbox.c
 * rsa_modulus_supported) while the server's local backend also serves 1024 and
 * 1536 since mbedtls 1313114b3 (added for the Miller-Rabin prime candidates of
 * RSA-2048/3072 keygen, so 1024/1536 are no longer valid rejection samples).
 * 768 and 1792 bits stay outside both: the client rejects before any mbox
 * traffic (-EINVAL), the server rejects in the byte-level backend (-ENOTSUP).
 */
ZTEST(otbn_deleg, r03_reject_unsupported_modulus)
{
#if RSA_HAVE_BACKEND
	static __attribute__((aligned(32))) uint8_t out[RSA_MAX_BYTES];
	int rc_768, rc_1792;

	rc_768 = RSA_ENCRYPT(rsa2048_m, rsa2048_e, rsa2048_n, 768, out);
	rc_1792 = RSA_ENCRYPT(rsa2048_m, rsa2048_e, rsa2048_n, 1792, out);

	ZT_INFO("rsa_bad_modulus", "rc_768=%d,rc_1792=%d", rc_768, rc_1792);
	zassert_true(rc_768 != 0, "768-bit modulus accepted rc=%d", rc_768);
	zassert_true(rc_1792 != 0, "1792-bit modulus accepted rc=%d", rc_1792);
#else
	ztest_test_skip();
#endif
}

/*
 * r90 (client only): mailbox-bound proof. Mask the client's otbn_crypto
 * channel, then call the explicit RSA proxy: the call must return non-zero (the
 * bus gives up after OTBN_DELEG_TIMEOUT_RSA_MS) and must have taken most of that
 * bound. A locally computed result returns rc=0 in well under a second, so this
 * observable cannot be produced without the bus path. Runs LAST; masking the
 * channel leaves the proxy unusable for the rest of the suite.
 */
/* Bound of the delegation bus, from the single platform knob. */
#ifdef CONFIG_LS_OTBN_DELEG_REPLY_TIMEOUT_MS
#define OTBN_PROXY_BOUND_MS (CONFIG_LS_OTBN_DELEG_REPLY_TIMEOUT_MS)
#else
#define OTBN_PROXY_BOUND_MS 120000
#endif
#define RSA_PROBE_TIMEOUT_MS (OTBN_PROXY_BOUND_MS + 10000U)

#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT)
struct rsa_probe {
	struct k_sem done;
	int rc;
	uint32_t ms;
};

static void rsa_probe_thread(void *p1, void *p2, void *p3)
{
	struct rsa_probe *pp = p1;
	static __attribute__((aligned(32))) uint8_t out[RSA_MAX_BYTES];
	int64_t t0 = k_uptime_get();

	pp->rc = mbedtls_ls_otbn_rsa_modexp_encrypt(rsa2048_m, rsa2048_e,
						    rsa2048_n, 2048, out);
	pp->ms = (uint32_t)(k_uptime_get() - t0);
	k_sem_give(&pp->done);
}
#endif /* CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT */

/*
 * Client-side size gate: only whole-byte 2048/3072/4096-bit moduli are
 * forwarded. 1024/1536 are rejected too (the delegation whitelist is narrower
 * than the local byte-level backend, which also takes 128/192-byte moduli);
 * partial-byte sizes must be refused instead of truncating into an accepted
 * one (2049 bits would otherwise become 256 bytes).
 */
#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT)
ZTEST(otbn_deleg, r04_rsa_size_boundary)
{
	static __attribute__((aligned(32))) uint8_t out[RSA_MAX_BYTES];
	static const uint32_t rejected[] = {
		768, 1024, 1536, 1792, 2047, 2049, 3071, 3073, 4095, 4097,
	};
	int rc;

	for (size_t i = 0; i < ARRAY_SIZE(rejected); i++) {
		rc = mbedtls_ls_otbn_rsa_modexp_encrypt(rsa2048_m, rsa2048_e,
							rsa2048_n, rejected[i], out);
		zassert_true(rc != 0, "size %u bits accepted rc=%d",
			     rejected[i], rc);
	}

	ZT_INFO("r04_rsa_size_boundary", "rejected=%u", (unsigned)ARRAY_SIZE(rejected));
}
#endif /* CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT */

#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT)
ZTEST(otbn_deleg, r90_rsa_mailbox_bound)
{
	static struct rsa_probe pp;
	static const struct mbox_dt_spec sp =
		MBOX_DT_SPEC_GET(DT_NODELABEL(mbox_consumer_otbn_crypto), mbox);
	int slot, got;

	/* Mask our own otbn_crypto channel: no reply can reach the proxy now.
	 * mbox_set_enabled(false) masks the IRQ, so the send is still accepted
	 * but no reply is ever delivered (same mechanism as the ECDSA t90). */
	zassert_equal(mbox_set_enabled(sp.dev, sp.channel_id, false), 0,
		      "could not mask the otbn_crypto channel");

	k_sem_init(&pp.done, 0, 1);
	pp.rc = 0x7FFFFFFF;
	pp.ms = 0U;
	slot = otbn_worker_slot_alloc();
	zassert_true(slot >= 0,
		     "no free worker stack slot (leaked by a timeout?)");
	k_thread_create(otbn_worker_thread(slot), otbn_worker_stack(slot),
			otbn_worker_stack_size(), rsa_probe_thread, &pp, NULL,
			NULL, K_PRIO_PREEMPT(7), 0, K_NO_WAIT);
	got = otbn_worker_wait_and_recycle(slot, &pp.done,
					   K_MSEC(RSA_PROBE_TIMEOUT_MS),
					   "r90_rsa_mailbox_bound");

	/* This item masks the shared otbn_crypto channel and runs BEFORE the
	 * ECDSA t* items (same suite, name order: 'r' < 't'). Restore the channel
	 * now so the rest of the suite keeps a working proxy. Mbox set_enabled()
	 * only masks/unmasks the IRQ; the callback registration and client_sem
	 * state are untouched, so re-enabling restores the path. If restoring is
	 * ever proven unsafe on board, the fallback is to rename this item to
	 * z90_* so it sorts after t91. */
	zassert_equal(mbox_set_enabled(sp.dev, sp.channel_id, true), 0,
		      "could not restore the otbn_crypto channel");

	ZT_INFO("rsa_mailbox_bound", "returned=%d,rc=%d,elapsed_ms=%u,timeout_ms=%u",
		got == 0, pp.rc, (unsigned)pp.ms, (unsigned)RSA_PROBE_TIMEOUT_MS);

	zassert_equal(got, 0,
		"RSA proxy call did not return within %u ms after the channel "
		"was masked", (unsigned)RSA_PROBE_TIMEOUT_MS);
	zassert_true(pp.rc != 0,
		"explicit RSA proxy returned rc=%d with the otbn_crypto channel "
		"masked -- it is NOT bound to the mailbox (local?)", pp.rc);
	/* The bus bound comes from CONFIG_LS_OTBN_DELEG_REPLY_TIMEOUT_MS; a local
	 * computation returns far faster. Require most of the bound to elapse. */
	zassert_true(pp.ms >= (OTBN_PROXY_BOUND_MS * 9U / 10U),
		"RSA call returned in %u ms -- too fast for the bus timeout "
		"(local, not proxied?)", (unsigned)pp.ms);
}
#endif /* CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT */

/*
 * This TU deliberately defines NO ZTEST_SUITE: the `otbn_deleg` suite node is
 * defined exactly once, by otbn_delegation_test.c in this same image. The
 * ZTEST(otbn_deleg, ...) items above attach to that suite by name, so the image
 * carries a single otbn_deleg suite containing both the ECDSA (t*) and RSA (r*)
 * items. Declaring a second otbn_deleg suite node here would collide: the macro
 * declares a non-static z_ztest_suite_node_stats_otbn_deleg.
 */
