# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(cpu1_otbn_test)

# Consolidated single-core OTBN test project: module API tests (otbn_test.c /
# otbn_api_test.c), firmware-mix tests (mix_test.c), RSA keygen suite (merged
# from the former projects/otbn_keygen_test) and ECC scheme-layer vectors
# (merged from the former projects/otbn_scheme_test, 3-thread concurrent).
target_sources(app PRIVATE
    src/main.c
    src/otbn_test.c
    src/otbn_api_test.c
    src/mix_test.c
    src/otbn_keygen_test.c
    src/otbn_modexp_kat.c
    src/otbn_bench.c
    src/trial_div_bench.c
    src/otbn_scheme_test.c)

# 项目特定include目录
target_include_directories(app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/expected
    ${CMAKE_CURRENT_SOURCE_DIR}/src)

# The merged image pays for both suites.  The standalone keygen project keeps
# TD_CANDIDATES=1000 (128 KB); shrink it here as the integrated set does.
target_compile_definitions(app PRIVATE TD_CANDIDATES=100)

# 包含公共源文件和配置（test_results.c, ztest_glue.c, gpio_toggle.c）
include(${CMAKE_CURRENT_SOURCE_DIR}/../../../common/common_sources.cmake)
