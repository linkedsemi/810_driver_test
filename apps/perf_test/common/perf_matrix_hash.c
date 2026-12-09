/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 0915 throughput matrix: hash step-size curve.
 *
 * Shared by the HW and OTBN matrix builds; the engine is selected at compile
 * time by the mbedtls ALT Kconfig in the case conf, never at runtime.  One
 * PERF line per step size over a fixed 256 KB payload, matching
 * test_info/qsh_crypto_throughput_0915.md.
 *
 * The unaligned variant shifts the input by one byte and compares its digest
 * against a single-update reference over the same bytes, so a fast-but-wrong
 * path cannot pass as throughput.
 */
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <string.h>

#include "mbedtls/sha256.h"
#include "mbedtls/sha512.h"
#include "mbedtls/sm3_alt.h"

#include "perf_common.h"
#include "perf_buf.h"

#define MATRIX_TOTAL PERF_MATRIX_BUF_SIZE

static const size_t step_sizes[] = {
	KB(1), KB(2), KB(4), KB(8), KB(16), KB(32), KB(64), KB(128), KB(256),
};

/* The report distinguishes engines by the core prefix (cpu1:: / cpu2::), so
 * the op name stays the same in both matrix builds. */

static bool sha256_run(const uint8_t *in, size_t total, size_t step,
		       uint8_t out[32], uint64_t *cycles)
{
	mbedtls_sha256_context c;
	uint64_t t0 = k_cycle_get_64();
	bool ok;

	mbedtls_sha256_init(&c);
	ok = mbedtls_sha256_starts(&c, 0) == 0;
	for (size_t off = 0; ok && off < total; off += step) {
		size_t len = MIN(step, total - off);
		ok = mbedtls_sha256_update(&c, in + off, len) == 0;
	}
	ok = ok && mbedtls_sha256_finish(&c, out) == 0;
	mbedtls_sha256_free(&c);

	if (cycles) {
		*cycles = k_cycle_get_64() - t0;
	}
	return ok;
}

static bool sha512_run(const uint8_t *in, size_t total, size_t step,
		       uint8_t out[64], uint64_t *cycles)
{
	mbedtls_sha512_context c;
	uint64_t t0 = k_cycle_get_64();
	bool ok;

	mbedtls_sha512_init(&c);
	ok = mbedtls_sha512_starts(&c, 0) == 0;
	for (size_t off = 0; ok && off < total; off += step) {
		size_t len = MIN(step, total - off);
		ok = mbedtls_sha512_update(&c, in + off, len) == 0;
	}
	ok = ok && mbedtls_sha512_finish(&c, out) == 0;
	mbedtls_sha512_free(&c);

	if (cycles) {
		*cycles = k_cycle_get_64() - t0;
	}
	return ok;
}

static bool sm3_run(const uint8_t *in, size_t total, size_t step,
		    uint8_t out[32], uint64_t *cycles)
{
	mbedtls_sm3_context c;
	uint64_t t0 = k_cycle_get_64();
	bool ok;

	mbedtls_sm3_init(&c);
	ok = mbedtls_sm3_starts(&c) == 0;
	for (size_t off = 0; ok && off < total; off += step) {
		size_t len = MIN(step, total - off);
		ok = mbedtls_sm3_update(&c, in + off, len) == 0;
	}
	ok = ok && mbedtls_sm3_finish(&c, out) == 0;
	mbedtls_sm3_free(&c);

	if (cycles) {
		*cycles = k_cycle_get_64() - t0;
	}
	return ok;
}

static void sha256_curve(const char *name, bool unaligned)
{
	uint8_t ref[32], out[32];
	const uint8_t *in = unaligned ? perf_matrix_buf + 1 : perf_matrix_buf;

	memset(perf_matrix_buf, 0x5A, MATRIX_TOTAL + 1);
	zassert_true(sha256_run(in, MATRIX_TOTAL, MATRIX_TOTAL, ref, NULL),
		     "%s reference failed", name);

	for (size_t s = 0; s < ARRAY_SIZE(step_sizes); s++) {
		size_t step = step_sizes[s];
		uint64_t cycles;

		if (step > MATRIX_TOTAL) {
			continue;
		}

		zassert_true(sha256_run(in, MATRIX_TOTAL, step, out, &cycles),
			     "%s step %u failed", name, (unsigned)step);
		zassert_mem_equal(out, ref, sizeof(out),
				  "%s step %u digest mismatch", name,
				  (unsigned)step);
		perf_steps("crypto", name, step, MATRIX_TOTAL,
			   k_cyc_to_us_floor64(cycles));
	}
}

static void sha512_curve(const char *name, bool unaligned)
{
	uint8_t ref[64], out[64];
	const uint8_t *in = unaligned ? perf_matrix_buf + 1 : perf_matrix_buf;

	memset(perf_matrix_buf, 0x5A, MATRIX_TOTAL + 1);
	zassert_true(sha512_run(in, MATRIX_TOTAL, MATRIX_TOTAL, ref, NULL),
		     "%s reference failed", name);

	for (size_t s = 0; s < ARRAY_SIZE(step_sizes); s++) {
		size_t step = step_sizes[s];
		uint64_t cycles;

		if (step > MATRIX_TOTAL) {
			continue;
		}

		zassert_true(sha512_run(in, MATRIX_TOTAL, step, out, &cycles),
			     "%s step %u failed", name, (unsigned)step);
		zassert_mem_equal(out, ref, sizeof(out),
				  "%s step %u digest mismatch", name,
				  (unsigned)step);
		perf_steps("crypto", name, step, MATRIX_TOTAL,
			   k_cyc_to_us_floor64(cycles));
	}
}

static void sm3_curve(const char *name, bool unaligned)
{
	uint8_t ref[32], out[32];
	const uint8_t *in = unaligned ? perf_matrix_buf + 1 : perf_matrix_buf;

	memset(perf_matrix_buf, 0x5A, MATRIX_TOTAL + 1);
	zassert_true(sm3_run(in, MATRIX_TOTAL, MATRIX_TOTAL, ref, NULL),
		     "%s reference failed", name);

	for (size_t s = 0; s < ARRAY_SIZE(step_sizes); s++) {
		size_t step = step_sizes[s];
		uint64_t cycles;

		if (step > MATRIX_TOTAL) {
			continue;
		}

		zassert_true(sm3_run(in, MATRIX_TOTAL, step, out, &cycles),
			     "%s step %u failed", name, (unsigned)step);
		zassert_mem_equal(out, ref, sizeof(out),
				  "%s step %u digest mismatch", name,
				  (unsigned)step);
		perf_steps("crypto", name, step, MATRIX_TOTAL,
			   k_cyc_to_us_floor64(cycles));
	}
}

ZTEST(perf_matrix_hash, sha256)
{
	sha256_curve("sha256", false);
}

ZTEST(perf_matrix_hash, sha256_unaligned)
{
	sha256_curve("sha256_unaligned", true);
}

ZTEST(perf_matrix_hash, sha512)
{
	sha512_curve("sha512", false);
}

ZTEST(perf_matrix_hash, sha512_unaligned)
{
	sha512_curve("sha512_unaligned", true);
}

ZTEST(perf_matrix_hash, sm3)
{
	sm3_curve("sm3", false);
}

ZTEST(perf_matrix_hash, sm3_unaligned)
{
	sm3_curve("sm3_unaligned", true);
}

ZTEST_SUITE(perf_matrix_hash, NULL, NULL, NULL, NULL, NULL);
