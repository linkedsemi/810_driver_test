# SPDX-License-Identifier: Apache-2.0
#
# driver_test / cpu2 —— 次核（secondary）：只回结果、只接收派发。
#
# 与 cpu1 的差别只有三处：
#   1. itest_app_configure(<app> cpu2 ...)；
#   2. src/itest/CMakeLists.txt 要排除 itest_shell.c 与 itest_stage.c（见那里的注释）；
#   3. prj.conf 不同（ZTEST_SHELL=n、LOG_MODE_MINIMAL=y）。

cmake_minimum_required(VERSION 3.20.0)

get_filename_component(ITEST_APP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
get_filename_component(ITEST_TREE_ROOT "${ITEST_APP_ROOT}/.." ABSOLUTE)

# pfr_tpm 模块：提供 tpm_spis*/spif*/i2cf* 节点与其 pinmux dtsi。
# 必须早于 find_package(Zephyr)；路径从 app 根推出，也可用 -DPFR_TPM=<path> 覆盖。
if(NOT DEFINED PFR_TPM)
    get_filename_component(PFR_TPM "${ITEST_APP_ROOT}/../../../../modules/lib/pfr_tpm" ABSOLUTE)
endif()
set(EXTRA_ZEPHYR_MODULES ${PFR_TPM})

include(${ITEST_APP_ROOT}/packs.cmake)
include(${ITEST_TREE_ROOT}/framework/cmake/itest_app.cmake)
itest_app_configure(${ITEST_APP_ROOT} cpu2 ${DRIVER_TEST_PACKS})

# 平台层 DT（别名 / chosen / 分区 / 模块 dtsi 的 include）写在 app.overlay，
# Zephyr 会自动发现并加载；不要再加进 EXTRA_DTC_OVERLAY_FILE——那会让它在
# 包 overlay 之后二次应用，把包置成 okay 的节点改回 disabled。

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(driver-test-cpu2)

# cpu2 only: the linker's GP relaxation rewrites mbedtls ECP HI20/LO12 refs to
# %gp_rel; when the image grows (e.g. sm4_hw) secp256r1_T falls outside the
# GP +/-2K window and ld reports R_RISCV_GPREL_I.  Disable ONLY the GP
# relaxation; call/jump relaxation stays.  zephyr_link_libraries() reaches both
# zephyr_pre0.elf and the final zephyr.elf (same path as EXTRA_LDFLAGS).
zephyr_link_libraries(-Wl,--no-relax-gp)

# cpu2 RAM-exec layout: move selected rodata (mbedtls ECP tables, itest
# catalog, large test string/table blocks) out of the sram_ro (ROM) span into
# the sram (RAM) span.  Must use ROM_SECTIONS so the fragment is emitted before
# the generic .rodata output section and can preempt its wildcard; LMA == VMA in
# RAM, so the bytes stay in the contiguous image copied by boot_cpu2().
zephyr_linker_sources(ROM_SECTIONS ${CMAKE_CURRENT_SOURCE_DIR}/src/cpu2_ram_rodata.ld)

if(ITEST_GEN_INCS)
    zephyr_include_directories(${ITEST_GEN_INCS})
endif()
target_compile_definitions(app PRIVATE
        ${ITEST_GEN_DEFS}
        "ITEST_IMAGE_ID=\"${ITEST_GEN_IMAGE_ID}\""
        "ITEST_APP_ID_STR=\"${ITEST_GEN_APP}\""
        "ITEST_CORE_ID_STR=\"${ITEST_GEN_CPU}\""
        "ITEST_CATALOG_FILE=\"${ITEST_GEN_CATALOG_FILE}\""
        "ITEST_PAIR_IDENTITY_FILE=\"${ITEST_GEN_IDENTITY_FILE}\"")

# 可选：本核 glue 里的可选块按“某组包是否启用”条件编译。
# 写成 itest_app_has_feature(<name>) 后，才可以在 CMake 里用 ${ITEST_FEATURE_<NAME>}；
# 对应的包要在 suite.yaml 里写 features: [<name>]。没有可选块就删掉这一行。
# itest_app_has_feature(i3c)

add_subdirectory(src)
