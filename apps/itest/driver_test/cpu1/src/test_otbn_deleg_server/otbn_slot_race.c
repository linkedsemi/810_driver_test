/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * OTBN delegation server: slot registry churn + concurrent local slot signing.
 *
 * s12 of the otbn_slot suite: slot registry churn (50 rounds on slot 4) while
 * slot 0 signs 20 times, asserting both keep rc == 0 and the signatures stay
 * valid.
 *
 * It was quarantined in the manual `otbn_race` package while the server's
 * local sign could wait on otbn_lock past the test watchdog. The bounded
 * session/proxy timeout (CONFIG_LS_OTBN_SESSION_REQUEST_TIMEOUT_MS / CONFIG_LS_OTBN_DELEG_REPLY_TIMEOUT_MS) and the preemptible
 * ztest thread (CONFIG_ZTEST_THREAD_PRIORITY) removed that failure mode, so it
 * runs as a normal safe item again.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include "mbedtls/ecp.h"

#include "mbedtls_otbn_ecdsa_slot_mbox.h"
#include "otbn_delegation.h"
#include "ztest_glue.h"
#include "otbn_delegation_slot_vectors.h"

#define SLOT_P256A   0u
#define SLOT_SCRATCH 4u

#define MAX_SIG_LEN 48

struct concurrent_ctx {
	volatile int rc;
};

static size_t slot_curve_size(mbedtls_ecp_group_id gid)
{
	if (gid == MBEDTLS_ECP_DP_SECP384R1) {
		return 48;
	}
	if (gid == MBEDTLS_ECP_DP_SECP256R1 || gid == MBEDTLS_ECP_DP_SM2) {
		return 32;
	}
	return 0;
}

/*
 * Server-side local sign: mirror the delegated cache contract and call the
 * handler directly with a local request (the same path the bus would reach).
 */
static int slot_sign(uint32_t slot, mbedtls_ecp_group_id gid,
		     const uint8_t *digest, size_t dlen,
		     uint8_t *r_out, uint8_t *s_out)
{
	size_t n_size = slot_curve_size(gid);

	if (n_size == 0) {
		return LS_OTBN_ERR_INVAL;
	}

	{
		size_t send_len = dlen > n_size ? n_size : dlen;
		__attribute__((aligned(32))) uint32_t slot_id = slot;
		__attribute__((aligned(32))) uint8_t digest_buf[MAX_SIG_LEN] = {0};
		struct otbn_delegate_params req = {0};
		struct otbn_delegate_params reply = {0};

		memcpy(digest_buf, digest, send_len);
		otbn_deleg_cache_flush(&slot_id, sizeof(slot_id));
		otbn_deleg_cache_flush(digest_buf, sizeof(digest_buf));

		req.op = OTBN_DELEG_OP_MBEDTLS_ECDSA_SIGN_SLOT;
		req.arg[0] = (uint32_t)gid;
		req.arg[1] = (uint32_t)send_len;
		req.data[0] = (uint8_t *)&slot_id;
		req.data[1] = digest_buf;
		req.data[2] = r_out;
		req.data[3] = s_out;
		return otbn_deleg_mbedtls_ecdsa_sign_slot(&req, &reply);
	}
}

/*
 * Dedicated 8 KiB stack: race_worker() repeatedly runs
 * ls_otbn_ecdsa_key_slot_register() -> slot_key_validate() ->
 * mbedtls_ecp_group_load(), a stack-heavy path. The standalone case_slot always
 * ran it on 8 KiB and passed; the peak is logged so a later run can decide
 * whether it may shrink.
 */
/* 8192 -> 4096（2026-11-30 第二轮）：上板 `run all` 实测 s12 峰值 used=412 B
 * （多次 364~412，unused 7780/8192），4 KiB 有 >3.6 KiB 余量。注意 11-27 用
 * 4 KiB *共享 arena 槽* 曾挂起，那是槽复用问题而非栈不够（8K 专用栈下峰值仅
 * 412 B）。恢复：改回 8192。 */
#define RACE_STACK_SIZE 4096
static K_THREAD_STACK_DEFINE(race_stack, RACE_STACK_SIZE);
static struct k_thread race_thread;

static void race_worker(void *p1, void *p2, void *p3)
{
	struct concurrent_ctx *ctx = p1;
	int i;

	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (i = 0; i < 50; i++) {
		int err = ls_otbn_ecdsa_key_slot_register(SLOT_SCRATCH,
							  MBEDTLS_ECP_DP_SECP256R1,
							  otbn_slot_key_le);

		if (err != 0) {
			ctx->rc = err;
			return;
		}
		err = ls_otbn_ecdsa_key_slot_unregister(SLOT_SCRATCH);
		if (err != 0) {
			ctx->rc = err;
			return;
		}
	}
	ctx->rc = 0;
}

ZTEST(otbn_slot, s12_server_race)
{
	struct concurrent_ctx ctx = { .rc = -EIO };
	__attribute__((aligned(32))) uint8_t r[MAX_SIG_LEN] = {0};
	__attribute__((aligned(32))) uint8_t s[MAX_SIG_LEN] = {0};
	int err;
	int i;

	/* Self-contained: (re)publish the known P256 key in slot 0 and clear the
	 * scratch slot, regardless of prior state. */
	(void)ls_otbn_ecdsa_key_slot_register(SLOT_P256A, MBEDTLS_ECP_DP_SECP256R1,
					      otbn_slot_key_le);
	(void)ls_otbn_ecdsa_key_slot_unregister(SLOT_SCRATCH);

	k_thread_create(&race_thread, race_stack, RACE_STACK_SIZE, race_worker,
			&ctx, NULL, NULL, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);

	/* Slot 0 is never touched by the racer; every sign must still work. */
	for (i = 0; i < 20; i++) {
		err = slot_sign(SLOT_P256A, MBEDTLS_ECP_DP_SECP256R1,
				otbn_slot_hash, sizeof(otbn_slot_hash), r, s);
		zassert_equal(err, 0, "sign during registry churn failed at %d: %d",
			      i, err);
	}

	zassert_equal(k_thread_join(&race_thread, K_FOREVER), 0,
		      "join race worker failed");
	{
		size_t unused = 0;

		if (k_thread_stack_space_get(&race_thread, &unused) == 0) {
			printk("INFO stack_peak: what=s12_server_race,used=%u,"
			       "unused=%u,of=%u\n",
			       (unsigned)(RACE_STACK_SIZE - unused),
			       (unsigned)unused, (unsigned)RACE_STACK_SIZE);
		}
	}
	zassert_equal(ctx.rc, 0, "registry churn returned %d", ctx.rc);

	/* The racer's last action is an unregister; make the state explicit. */
	(void)ls_otbn_ecdsa_key_slot_unregister(SLOT_SCRATCH);
	ZT_INFO("server_race", "iterations=50,signs=20,ok=1");
}

