# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(cpu1_target_crypto_concurrency_test)

# Large mbedtls/vector rodata pushes the data load symbol outside the GP
# +/-2K window; disable only GP relaxation (same workaround as itest cpu2).
zephyr_link_libraries(-Wl,--no-relax-gp)

target_sources(app PRIVATE
    src/main.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/src/crypto_conc_common.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/src/conc_ops.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/src/conc_soak_test.c)

target_include_directories(app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/expected)

if(DEFINED CC_SOAK_MS)
    target_compile_definitions(app PRIVATE CC_SOAK_MS=${CC_SOAK_MS})
endif()

include(${CMAKE_CURRENT_SOURCE_DIR}/../../../common/common_sources.cmake)
