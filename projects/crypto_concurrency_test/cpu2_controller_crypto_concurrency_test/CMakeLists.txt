# SPDX-License-Identifier: Apache-2.0
# cpu2 (controller) firmware -- hardware hash concurrency half.

cmake_minimum_required(VERSION 3.20.0)

set(EXTRA_DTC_OVERLAY_FILE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../common/cpu2_console_uart5.overlay;
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../common/cpu2_mem_layout.overlay)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(cpu2_controller_crypto_concurrency_test)

target_sources(app PRIVATE
    src/main.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/src/crypto_conc_common.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/src/conc_ops.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/src/conc_soak_test.c)

target_include_directories(app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/expected)

# Keep the item name set identical to cpu1 for the 810 dual-core judge; the
# OTBN-session item takes its structural SKIP branch on this core.
target_compile_definitions(app PRIVATE CC_PEER_SKIP_OTBN=1)
if(DEFINED CC_SOAK_MS)
    target_compile_definitions(app PRIVATE CC_SOAK_MS=${CC_SOAK_MS})
else()
    # cpu2 runs one item; match cpu1's total (2 x 15 s) so both cores finish
    # together and the dual-core capture window does not truncate the peer.
    target_compile_definitions(app PRIVATE CC_SOAK_MS=30000)
endif()

# Do NOT include common_sources.cmake here: it pulls in soc_clock_hook.c, whose
# cpu1 clock/reset toggle sequence must not run on cpu2 (it re-toggles the
# shared crypto clocks/reset lines that cpu1 has already prepared, which stalls
# the SM4/AES engines). cpu2 only needs the result table + ztest glue.
target_sources(app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../common/test_results.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../common/ztest_glue.c)
target_include_directories(app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../common)
