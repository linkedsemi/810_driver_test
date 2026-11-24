/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared measurement buffer for perf_test.
 *
 * The 2os cpu1 RAM region is only 256 KB.  Crypto, TRNG and flash suites run
 * sequentially, so they share one buffer instead of each reserving 64 KB.
 */
#ifndef PERF_BUF_H
#define PERF_BUF_H

#include <zephyr/kernel.h>
#include <stdint.h>

#define PERF_BUF_SIZE KB(32)
/* Extra room so the unaligned hash tests can start at perf_buf + 1. */
#define PERF_BUF_PAD  32

/* 0915 throughput matrix: 256 KB payload (hash step curve and cipher one-shot).
 * Only linked into the 1os matrix cases (CONFIG_PERF_MATRIX_*), not into the
 * existing 2os case_default. */
#if defined(CONFIG_PERF_MATRIX_BUF_KB)
#define PERF_MATRIX_BUF_SIZE (CONFIG_PERF_MATRIX_BUF_KB * 1024)
#else
#define PERF_MATRIX_BUF_SIZE KB(256)
#endif

extern uint8_t perf_buf[];

#if defined(CONFIG_PERF_MATRIX_HW) || defined(CONFIG_PERF_MATRIX_OTBN)
extern uint8_t perf_matrix_buf[];
#endif

#endif /* PERF_BUF_H */
