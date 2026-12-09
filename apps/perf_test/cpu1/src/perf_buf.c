/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "perf_buf.h"

uint8_t perf_buf[PERF_BUF_SIZE + PERF_BUF_PAD] __aligned(32);

#if defined(CONFIG_PERF_MATRIX_HW) || defined(CONFIG_PERF_MATRIX_OTBN)
uint8_t perf_matrix_buf[PERF_MATRIX_BUF_SIZE + PERF_BUF_PAD] __aligned(32);
#endif
