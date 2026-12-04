# SPDX-License-Identifier: Apache-2.0
# perf_test cpu2 (peer): hardware crypto (AES/SM4/SHA256/SHA512/SM3),
# memory-to-memory DMA and the flash paths (qspi1/qspi2/spif).
# The cpu2 console/memory overlays must be injected before find_package().

cmake_minimum_required(VERSION 3.20.0)

set(EXTRA_DTC_OVERLAY_FILE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../common/cpu2_console_uart5.overlay;
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../common/cpu2_mem_layout.overlay)

# pfr_tpm is not registered in zephyr/west.yml.  The SPI NOR throughput path
# needs its devicetree nodes (spif3/spif4) and the spi_filter driver, so the
# module has to be registered before find_package(Zephyr).  Same pattern as
# projects/spi_spif_test.
# 模块目录名随分支变化（zephyr_pfr_tpm / pfr_tpm），按实际存在者注册。
get_filename_component(PFR_TPM_WS
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)
if(EXISTS "${PFR_TPM_WS}/modules/lib/zephyr_pfr_tpm/zephyr/module.yml")
  set(EXTRA_ZEPHYR_MODULES "${PFR_TPM_WS}/modules/lib/zephyr_pfr_tpm")
elseif(EXISTS "${PFR_TPM_WS}/modules/lib/pfr_tpm/zephyr/module.yml")
  set(EXTRA_ZEPHYR_MODULES "${PFR_TPM_WS}/modules/lib/pfr_tpm")
else()
  message(FATAL_ERROR "pfr_tpm module not found under ${PFR_TPM_WS}/modules/lib")
endif()

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(cpu2_perf_peer)

target_sources(app PRIVATE
    src/main.c
    src/perf_buf.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../common_perf/soc_clock_hook.c
    src/perf_dma.c
    src/perf_flash_bench.c
    src/perf_flash_qspi.c
    src/perf_flash_spi.c
    src/perf_flash_lock.c)

# case_default uses the 0915 matrix on the hardware side; the legacy
# AES-128/SM4-only suite is kept for configurations that do not select it.
set(PERF_COMMON ${CMAKE_CURRENT_SOURCE_DIR}/../common_perf)

if(CONFIG_PERF_MATRIX_HW)
    target_sources(app PRIVATE
        ${PERF_COMMON}/perf_matrix_hash.c
        ${PERF_COMMON}/perf_matrix_cipher.c)
else()
    target_sources(app PRIVATE src/perf_crypto.c)
endif()

set(COMMON ${CMAKE_CURRENT_SOURCE_DIR}/../../../common)

target_sources(app PRIVATE
    ${COMMON}/test_results.c
    ${COMMON}/ztest_glue.c)

target_include_directories(app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
    ${COMMON}
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/include)
