/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared throughput reporting for perf_test.
 *
 * One stable line per measurement, easy to grep from the serial archive:
 *   PERF <module> | <op> | bytes=.. | MB/s=.. | KB/s=.. | us=..
 *   PERF <module> | <op> | ops=..   | ops/s=.. | us=..
 * 1 byte/us == 1 MB/s (decimal). Rates are informational; the zasserts in
 * each suite keep the functional contract.
 */
#ifndef PERF_COMMON_H
#define PERF_COMMON_H

#include <zephyr/kernel.h>
#include <stdint.h>

static inline void perf_bytes(const char *module, const char *op,
			      uint64_t bytes, uint64_t us)
{
	if (us == 0) {
		us = 1;
	}
	double mb_s = (double)bytes / (double)us;

	printk("[cpu1] PERF %s | %s | %llu bytes | %.4f MB/s\n",
	       module, op, (unsigned long long)bytes, mb_s);
}

static inline void perf_ops(const char *module, const char *op,
			    uint64_t ops, uint64_t us)
{
	if (us == 0) {
		us = 1;
	}
	printk("[cpu1] PERF %s | %s | %llu ops | %.2f ops/s\n",
	       module, op, (unsigned long long)ops,
	       (double)ops * 1000000.0 / (double)us);
}

#endif /* PERF_COMMON_H */
