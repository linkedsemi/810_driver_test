# SPDX-License-Identifier: Apache-2.0
# perf_test cpu1: OTBN crypto (SHA256/SHA512/SM3/RSA) and TRNG throughput.

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(cpu1_perf_test)

target_sources(app PRIVATE
    src/main.c
    src/perf_buf.c
    src/perf_trng.c
    src/perf_otbn_crypto.c
    src/perf_otbn_ecdsa.c)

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
    ${CMAKE_CURRENT_SOURCE_DIR}/../../otbn_test/cpu1_otbn_test/src)
