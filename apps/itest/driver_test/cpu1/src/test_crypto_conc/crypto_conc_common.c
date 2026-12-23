/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "crypto_conc_common.h"

#include <string.h>
#include <errno.h>

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/entropy.h>
#include <zephyr/ztest.h>

#if defined(CONFIG_MBEDTLS_MEMORY_DEBUG)
#include <mbedtls/memory_buffer_alloc.h>
#endif

#include "ztest_glue.h"

#define CC_LONG_CHUNK_LEN 1000U

static uint8_t cc_long_buf[CC_LONG_CHUNK_LEN];
#if defined(CONFIG_ENTROPY_GENERATOR) && DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(trng1))
static const struct device *cc_trng_dev;
#endif

static K_THREAD_STACK_ARRAY_DEFINE(cc_stacks, CC_THREADS, CC_STACK_SIZE);
static struct k_thread cc_threads[CC_THREADS];
static K_SEM_DEFINE(cc_go_sem, 0, CC_THREADS);
static cc_worker_fn cc_worker;
static uint32_t cc_seed[CC_THREADS];

struct cc_result cc_results[CC_THREADS];

int cc_unhexify(unsigned char *obuf, const char *ibuf)
{
	unsigned char c, c2;
	int len = (int)(strlen(ibuf) / 2);

	while (*ibuf != 0) {
		c = *ibuf++;
		if (c >= '0' && c <= '9') {
			c -= '0';
		} else if (c >= 'a' && c <= 'f') {
			c -= 'a' - 10;
		} else if (c >= 'A' && c <= 'F') {
			c -= 'A' - 10;
		} else {
			return -1;
		}

		c2 = *ibuf++;
		if (c2 >= '0' && c2 <= '9') {
			c2 -= '0';
		} else if (c2 >= 'a' && c2 <= 'f') {
			c2 -= 'a' - 10;
		} else if (c2 >= 'A' && c2 <= 'F') {
			c2 -= 'A' - 10;
		} else {
			return -1;
		}

		*obuf++ = (c << 4) | c2;
	}

	return len;
}

int cc_mem_diff(const void *a, const void *b, size_t len)
{
	const uint8_t *pa = a;
	const uint8_t *pb = b;

	for (size_t i = 0; i < len; i++) {
		if (pa[i] != pb[i]) {
			return (int)i;
		}
	}
	return -1;
}

uint32_t cc_rand(uint32_t *state)
{
	uint32_t x = *state;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	if (x == 0) {
		x = 0x6d2b79f5U;
	}
	*state = x;
	return x;
}

uint32_t cc_rand_below(uint32_t *state, uint32_t n)
{
	if (n == 0) {
		return 0;
	}
	return cc_rand(state) % n;
}

void cc_rand_bytes(uint32_t *state, uint8_t *buf, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		buf[i] = (uint8_t)cc_rand(state);
	}
}

int cc_trng_init(void)
{
#if defined(CONFIG_ENTROPY_GENERATOR) && DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(trng1))
	if (cc_trng_dev != NULL) {
		return 0;
	}

	cc_trng_dev = DEVICE_DT_GET(DT_NODELABEL(trng1));
	if (!device_is_ready(cc_trng_dev)) {
		cc_trng_dev = NULL;
		return -ENODEV;
	}
	return 0;
#else
	return -ENODEV;
#endif
}

int cc_rng_trng(void *ctx, unsigned char *buf, size_t len)
{
#if defined(CONFIG_ENTROPY_GENERATOR) && DT_NODE_HAS_STATUS_OKAY(DT_NODELABEL(trng1))
	int rc;

	ARG_UNUSED(ctx);

	if (cc_trng_init() != 0) {
		return -ENODEV;
	}

	rc = entropy_get_entropy_isr(cc_trng_dev, buf, len, ENTROPY_BUSYWAIT);
	return (rc < 0) ? rc : 0;
#else
	ARG_UNUSED(ctx);
	ARG_UNUSED(buf);
	ARG_UNUSED(len);
	return -ENODEV;
#endif
}

int cc_rng_lcg(void *ctx, unsigned char *buf, size_t len)
{
	uint32_t *state = ctx;
	uint32_t s = (state != NULL) ? *state : 0x12345678U;

	for (size_t i = 0; i < len; i++) {
		s = s * 1103515245U + 12345U;
		/* PKCS#1 v1.5 padding requires non-zero bytes. */
		buf[i] = (unsigned char)(s | 0x01U);
	}
	if (state != NULL) {
		*state = s;
	}
	return 0;
}

int cc_rng_fixed(void *ctx, unsigned char *buf, size_t len)
{
	static const uint8_t pattern[3] = { 0xcc, 0xbb, 0xaa };

	if (ctx != NULL) {
		const struct cc_fixed_rng *r = ctx;

		if (r->data == NULL || r->len != len) {
			return -EINVAL;
		}
		memcpy(buf, r->data, len);
		return 0;
	}

	for (size_t i = 0; i < len; i++) {
		buf[i] = pattern[i % sizeof(pattern)];
	}
	return 0;
}

void cc_long_chunk_init(void)
{
	if (cc_long_buf[0] != 'a' || cc_long_buf[CC_LONG_CHUNK_LEN - 1] != 'a') {
		memset(cc_long_buf, 'a', sizeof(cc_long_buf));
	}
}

const uint8_t *cc_long_chunk(void)
{
	return cc_long_buf;
}

size_t cc_heap_peak(void)
{
#if defined(CONFIG_MBEDTLS_MEMORY_DEBUG)
	size_t max_used = 0;
	size_t max_blocks = 0;

	mbedtls_memory_buffer_alloc_max_get(&max_used, &max_blocks);
	return max_used;
#else
	return 0;
#endif
}

static void cc_thread_entry(void *p1, void *p2, void *p3)
{
	int tid = (int)(intptr_t)p1;

	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	(void)k_sem_take(&cc_go_sem, K_FOREVER);
	cc_results[tid].ret = cc_worker(tid, cc_seed[tid], &cc_results[tid]);
}

void cc_run_threads(const char *name, cc_worker_fn fn)
{
	int64_t commit_ms = k_uptime_get();
	size_t min_free = (size_t)-1;

	cc_worker = fn;
	k_sem_init(&cc_go_sem, 0, CC_THREADS);

	for (int i = 0; i < CC_THREADS; i++) {
		memset(&cc_results[i], 0, sizeof(cc_results[i]));
		cc_results[i].ret = -EINPROGRESS;
		cc_results[i].detail = -1;
		cc_results[i].op = "not-started";
		cc_seed[i] = (uint32_t)k_cycle_get_32() ^
			     (0x9e3779b9U * (uint32_t)(i + 1)) ^
			     (uint32_t)k_uptime_ticks();
		if (cc_seed[i] == 0) {
			cc_seed[i] = 0x12345678U + (uint32_t)i;
		}

		k_thread_create(&cc_threads[i], cc_stacks[i],
				K_THREAD_STACK_SIZEOF(cc_stacks[i]),
				cc_thread_entry, (void *)(intptr_t)i, NULL, NULL,
				K_PRIO_PREEMPT(10), 0, K_NO_WAIT);
	}

	for (int i = 0; i < CC_THREADS; i++) {
		(void)k_sem_give(&cc_go_sem);
	}

	int join_rc[CC_THREADS];

	/* Join every worker BEFORE any zassert: a zassert failure returns from
	 * this function immediately and would otherwise leave the remaining
	 * workers running against reused stacks/thread objects. */
	for (int i = 0; i < CC_THREADS; i++) {
		size_t free_bytes = 0;

		join_rc[i] = k_thread_join(&cc_threads[i],
					   K_MSEC(CC_JOIN_TIMEOUT_MS));
#if defined(CONFIG_INIT_STACKS) && defined(CONFIG_THREAD_STACK_INFO)
		(void)k_thread_stack_space_get(&cc_threads[i], &free_bytes);
#endif
		cc_results[i].stack_free = free_bytes;
		if (free_bytes < min_free) {
			min_free = free_bytes;
		}
	}

#if CC_THREADS == 2
	ZT_INFO(name,
		"threads=%d,wall_ms=%u,heap_peak=%u,stack_free_min=%u,"
		"iters=%u/%u,ret=%d/%d",
		CC_THREADS,
		(uint32_t)(k_uptime_get() - commit_ms),
		(uint32_t)cc_heap_peak(), (uint32_t)min_free,
		cc_results[0].iter, cc_results[1].iter,
		cc_results[0].ret, cc_results[1].ret);
#else
	ZT_INFO(name,
		"threads=%d,wall_ms=%u,heap_peak=%u,stack_free_min=%u,"
		"iters=%u/%u/%u,ret=%d/%d/%d",
		CC_THREADS,
		(uint32_t)(k_uptime_get() - commit_ms),
		(uint32_t)cc_heap_peak(), (uint32_t)min_free,
		cc_results[0].iter, cc_results[1].iter, cc_results[2].iter,
		cc_results[0].ret, cc_results[1].ret, cc_results[2].ret);
#endif

	for (int i = 0; i < CC_THREADS; i++) {
		zassert_equal(join_rc[i], 0, "%s thread %d join timeout rc=%d",
			      name, i, join_rc[i]);
		zassert_equal(cc_results[i].ret, 0,
			      "%s tid=%d op=%s ret=%d detail=%d iter=%u",
			      name, i, cc_results[i].op, cc_results[i].ret,
			      cc_results[i].detail, cc_results[i].iter);
	}
}
