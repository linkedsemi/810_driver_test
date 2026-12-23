/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared helpers for the crypto concurrency test:
 *   - 3 worker threads launched behind a start barrier and joined per test
 *   - deterministic PRNG / mbedtls RNG callbacks
 *   - hex decoding, memory diff, stack/heap accounting
 */

#ifndef CRYPTO_CONC_COMMON_H
#define CRYPTO_CONC_COMMON_H

#include <stddef.h>
#include <stdint.h>

#ifndef CC_THREADS
#define CC_THREADS            3
#endif
#ifndef CC_STACK_SIZE
#define CC_STACK_SIZE         6144
#endif
#ifndef CC_SOAK_MS
#define CC_SOAK_MS            15000
#endif
#define CC_JOIN_TIMEOUT_MS    (CC_SOAK_MS + 120000)

struct cc_result {
	int ret;
	int detail;
	const char *op;
	uint32_t iter;
	size_t stack_free;
};

struct cc_fixed_rng {
	const uint8_t *data;
	size_t len;
};

typedef int (*cc_worker_fn)(int tid, uint32_t seed, struct cc_result *res);

/* Results of the most recent cc_run_threads() call. */
extern struct cc_result cc_results[CC_THREADS];

int cc_unhexify(unsigned char *obuf, const char *ibuf);
int cc_mem_diff(const void *a, const void *b, size_t len);

/* xorshift32; never produces a zero state. */
uint32_t cc_rand(uint32_t *state);
uint32_t cc_rand_below(uint32_t *state, uint32_t n);
void cc_rand_bytes(uint32_t *state, uint8_t *buf, size_t len);

/* mbedtls RNG callbacks.
 * cc_rng_lcg:   ctx is a per-thread uint32_t state pointer.
 * cc_rng_fixed: ctx is struct cc_fixed_rng *; NULL uses the CC/BB/AA pattern.
 */
int cc_rng_trng(void *ctx, unsigned char *buf, size_t len);
int cc_rng_lcg(void *ctx, unsigned char *buf, size_t len);
int cc_rng_fixed(void *ctx, unsigned char *buf, size_t len);
int cc_trng_init(void);

void cc_long_chunk_init(void);
const uint8_t *cc_long_chunk(void);

size_t cc_heap_peak(void);

/* Launch CC_THREADS worker threads, join them, print INFO and assert
 * every worker returned 0.
 */
void cc_run_threads(const char *name, cc_worker_fn fn);

#endif /* CRYPTO_CONC_COMMON_H */
