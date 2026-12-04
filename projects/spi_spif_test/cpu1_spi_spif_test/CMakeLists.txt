# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

# ---------------------------------------------------------------------------
# pfr_tpm 模块注册。
# zephyr/west.yml 未登记该模块；app.overlay 的 "lsqsh_pinctrl_pfr_tpm.dtsi"
# 必须在 find_package(Zephyr) 之前通过 EXTRA_ZEPHYR_MODULES 就地注册，
# 否则 DT 预处理报 "lsqsh_pinctrl_pfr_tpm.dtsi: No such file or directory"。
# 路径相对本文件推算（上溯 4 级 = 工作区根）。
# ---------------------------------------------------------------------------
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
project(cpu1_spi_spif_test)

# 项目特定源文件
target_sources(app PRIVATE
    src/main.c
    src/spi_test.c
    src/spi_flash.c
    src/spif_test.c
    src/spif_loopback.c)

# 项目特定 include 目录
target_include_directories(app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests/include)

# 包含公共源文件和配置（test_results.c, ztest_glue.c, gpio_toggle.c）
include(${CMAKE_CURRENT_SOURCE_DIR}/../../../common/common_sources.cmake)
