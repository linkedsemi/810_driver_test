# SPDX-License-Identifier: Apache-2.0
# perf_test cpu1: OTBN crypto (SHA256/SHA512/SM3/RSA) and TRNG throughput.

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(cpu1)

target_sources(app PRIVATE
    src/main.c
    src/perf_buf.c
    src/perf_trng.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../common/soc_clock_hook.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../common/watchdog_feed.c)

# 0915 throughput matrix: shared sources, one engine per build.  The other
# engine's suites are not compiled at all (no software fallback).  No flags
# keeps the legacy 2os suites for older case configurations.
set(PERF_COMMON ${CMAKE_CURRENT_SOURCE_DIR}/../common)

if(CONFIG_PERF_MATRIX_HW)
    target_sources(app PRIVATE
        ${PERF_COMMON}/perf_matrix_hash.c
        ${PERF_COMMON}/perf_matrix_cipher.c)
elseif(CONFIG_PERF_MATRIX_OTBN)
    target_sources(app PRIVATE
        ${PERF_COMMON}/perf_matrix_hash.c
        ${PERF_COMMON}/perf_matrix_ecdsa.c
        ${PERF_COMMON}/perf_matrix_rsa.c)
else()
    target_sources(app PRIVATE
        src/perf_otbn_crypto.c
        src/perf_otbn_ecdsa.c)
endif()

if(CONFIG_PERF_FLASH_LOCAL)
    target_sources(app PRIVATE src/perf_flash_local.c)
endif()

set(COMMON ${CMAKE_CURRENT_SOURCE_DIR}/../../../common)

# Deliberately do not include common_sources.cmake: it adds gpio_toggle.c,
# whose startup LOG_INF lines interleave with the PERF output.  The perf
# project needs contiguous measurement lines, so only the result/glue modules
# are pulled in.
target_sources(app PRIVATE
    ${COMMON}/test_results.c
    ${COMMON}/ztest_glue.c)

target_include_directories(app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
    ${COMMON}
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/include
    # rsa_test_key.h (fixed RSA-2048 vector used by the modexp throughput item)
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../projects/otbn_test/cpu1_otbn_test/src
    # rsa_vectors_3072_4096.h (fixed keys for the RSA keygen/ops matrix)
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../projects/mbedtls_test/tests/expected)
