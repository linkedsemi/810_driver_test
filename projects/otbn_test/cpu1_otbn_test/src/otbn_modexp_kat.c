/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * KAT bring-up for the extended OTBN modexp firmware.
 *
 * The rsa_imem image now implements two extra modulus widths (128 B / 192 B,
 * i.e. 1024 / 1536 bits) so that Miller-Rabin can run on prime candidates.
 * This suite drives the exported byte-level entry point directly and pins the
 * result to externally generated big-endian KATs:
 *
 *   mbedtls_ls_otbn_rsa_modexp(input, output, exp, n, num_bytes, is_public)
 *
 * Each vector asserts:
 *   1. the call did not return -ENOTSUP (the length whitelist accepted it),
 *   2. the result is byte-identical to the KAT,
 *   3. the OTBN firmware state is RSA_MODEXP afterwards (the local OTBN path
 *      really ran; there is no software fallback in this entry point).
 *
 * The vectors live in tests/expected/modexp_vectors.h, generated from
 * rsa_keygen/tpm_otbn_hook/modexp_test_vectors.txt.
 *
 * Test names carry the "zzz_" prefix on purpose: ztest executes in link order
 * (SORT_BY_NAME), so they run after the keygen suite and cannot perturb it.
 */

#include <errno.h>
#include <stdbool.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include "ztest_glue.h"

#include "ls_otbn_config.h"          /* ls_otbn_imem_firmware_get() */
#include "mbedtls_otbn_rsa_mbox.h"   /* mbedtls_ls_otbn_rsa_modexp() */

#include "modexp_vectors.h"

#define MODEXP_KAT_MAX_BYTES 512

struct kat_bufs {
	uint8_t in[MODEXP_KAT_MAX_BYTES];
	uint8_t exp[MODEXP_KAT_MAX_BYTES];
	uint8_t n[MODEXP_KAT_MAX_BYTES];
	uint8_t out[MODEXP_KAT_MAX_BYTES];
} __aligned(32);

static struct kat_bufs kat_bufs[3] __aligned(32);

static const char *const kat_names[] = {
	"zzz_modexp_kat_n128b_random",
	"zzz_modexp_kat_n192b_random",
	"zzz_modexp_kat_n256b_random",
	"zzz_modexp_kat_n4b_base1",
	"zzz_modexp_kat_n4b_base0",
	"zzz_modexp_kat_n4b_exp0",
	"zzz_modexp_kat_n4b_exp1",
	"zzz_modexp_kat_n4b_basenm1",
	"zzz_modexp_kat_n384b_hostkat",
	"zzz_modexp_kat_n512b_hostkat",
	"zzz_modexp_kat_n512b_f4_hostkat",
};

#define KAT_VECS    (sizeof(modexp_vectors) / sizeof(modexp_vectors[0]))
#define KAT_THREADS 3
#define KAT_STACK   8192

struct kat_result {
	int ret;
	int vec;
	int detail;
	uint32_t passed;
	size_t stack_free;
};

static K_THREAD_STACK_ARRAY_DEFINE(kat_stacks, KAT_THREADS, KAT_STACK);
static struct k_thread kat_threads[KAT_THREADS];
static K_SEM_DEFINE(kat_go_sem, 0, KAT_THREADS);
static struct kat_result kat_results[KAT_THREADS];

/*
 * Run one KAT vector on thread-private buffers and verify:
 *   - not -ENOTSUP (width accepted), ret == 0,
 *   - result byte-identical to the golden vector,
 *   - IMEM firmware is RSA_MODEXP (local OTBN really executed it).
 * All three worker threads use the same RSA_MODEXP firmware, so the shared
 * firmware-state check remains valid while the calls overlap.
 */
static void kat_worker_entry(void *p1, void *p2, void *p3)
{
	int tid = (int)(intptr_t)p1;
	struct kat_result *res = &kat_results[tid];
	struct kat_bufs *b = &kat_bufs[tid];

	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	(void)k_sem_take(&kat_go_sem, K_FOREVER);
	for (size_t i = (size_t)tid; i < KAT_VECS; i += KAT_THREADS) {
		const modexp_vec_t *vec = &modexp_vectors[i];
		size_t first_diff = (size_t)-1;
		unsigned fw;
		int ret, eq;

		if (vec->num_bytes > MODEXP_KAT_MAX_BYTES) {
			res->vec = (int)i;
			res->detail = (int)vec->num_bytes;
			res->ret = -EINVAL;
			return;
		}
		memcpy(b->in, vec->base, vec->num_bytes);
		memcpy(b->exp, vec->exp, vec->num_bytes);
		memcpy(b->n, vec->n, vec->num_bytes);
		memset(b->out, 0xA5, sizeof(b->out));

		ret = mbedtls_ls_otbn_rsa_modexp(b->in, b->out, b->exp, b->n,
						 vec->num_bytes, true);
		fw = (unsigned)ls_otbn_imem_firmware_get();

		eq = 0;
		if (ret == 0) {
			for (size_t k = 0; k < vec->num_bytes; k++) {
				if (b->out[k] != vec->out[k]) {
					first_diff = k;
					break;
				}
			}
			eq = (first_diff == (size_t)-1);
		}

		if (ret == -ENOTSUP || ret != 0 || !eq ||
		    fw != (unsigned)OTBN_FIRMWARE_RSA_MODEXP) {
			res->vec = (int)i;
			res->detail = (ret != 0) ? ret :
				      (!eq ? (int)first_diff :
				       (int)fw + 100000);
			res->ret = -1;
			return;
		}
		res->passed++;
		k_yield();
	}
	res->ret = 0;
}

ZTEST(keygen, zzz_modexp_kats_concurrent)
{
	uint32_t total_passed = 0;
	uint32_t ok_mask = 0;
	uint32_t min_free = 0xFFFFFFFFU;
	bool res_failed = false;

	k_sem_init(&kat_go_sem, 0, KAT_THREADS);
	for (int t = 0; t < KAT_THREADS; t++) {
		memset(&kat_results[t], 0, sizeof(kat_results[t]));
		kat_results[t].vec = -1;
		kat_results[t].detail = -999;
		k_thread_create(&kat_threads[t], kat_stacks[t],
				K_THREAD_STACK_SIZEOF(kat_stacks[t]),
				kat_worker_entry, (void *)(intptr_t)t, NULL, NULL,
				K_PRIO_PREEMPT(1), 0, K_NO_WAIT);
	}
	for (int t = 0; t < KAT_THREADS; t++) {
		(void)k_sem_give(&kat_go_sem);
	}
	for (int t = 0; t < KAT_THREADS; t++) {
		int jr = k_thread_join(&kat_threads[t], K_SECONDS(120));
		size_t free_bytes = 0;

		zassert_equal(jr, 0, "kat thread %d join timeout rc=%d", t, jr);
#if defined(CONFIG_INIT_STACKS) && defined(CONFIG_THREAD_STACK_INFO)
		(void)k_thread_stack_space_get(&kat_threads[t], &free_bytes);
#endif
		kat_results[t].stack_free = free_bytes;
		if (free_bytes < min_free) {
			min_free = free_bytes;
		}
		if (kat_results[t].ret != 0) {
			res_failed = true;
		}
		zassert_equal(kat_results[t].ret, 0,
			      "vector=%s tid=%d detail=%d passed=%u",
			      (kat_results[t].vec >= 0 &&
			       kat_results[t].vec < (int)KAT_VECS)
				      ? kat_names[kat_results[t].vec]
				      : "unknown",
			      t, kat_results[t].detail, kat_results[t].passed);
		total_passed += kat_results[t].passed;
	}
	if (!res_failed && total_passed == KAT_VECS) {
		for (size_t i = 0; i < KAT_VECS; i++) {
			ok_mask |= 1U << i;
		}
	}

	ZT_INFO("zzz_modexp_kats_concurrent",
		"threads=%d,vectors=%u,passed=%u,ok_mask=%u,stack_free_min=%u",
		KAT_THREADS, (unsigned)KAT_VECS, total_passed, ok_mask,
		min_free);
	zassert_equal(total_passed, KAT_VECS,
		      "executed %u vectors, expected %u", total_passed,
		      (unsigned)KAT_VECS);
}
