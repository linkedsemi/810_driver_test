# SPDX-License-Identifier: Apache-2.0
#
# crypto_test / cpu2 —— 次核（secondary）：只回结果、只接收派发。
#
# 与 cpu1 的差别只有三处：
#   1. itest_app_configure(<app> cpu2 ...)；
#   2. src/itest/CMakeLists.txt 要排除 itest_shell.c 与 itest_stage.c（见那里的注释）；
#   3. prj.conf 不同（ZTEST_SHELL=n、LOG_MODE_MINIMAL=y）。

cmake_minimum_required(VERSION 3.20.0)

get_filename_component(ITEST_APP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
get_filename_component(ITEST_TREE_ROOT "${ITEST_APP_ROOT}/.." ABSOLUTE)

include(${ITEST_APP_ROOT}/packs.cmake)
include(${ITEST_TREE_ROOT}/framework/cmake/itest_app.cmake)
itest_app_configure(${ITEST_APP_ROOT} cpu2 ${CRYPTO_TEST_PACKS})

# 平台层 DT：别名 / chosen / 分区这类正式布局只能由平台给 —— 测试包 overlay
# 被 dtsguard 禁止重开根片段（framework/tools/itest_pkg/dtsguard.py）。放在
# find_package() 之前，EXTRA_DTC_OVERLAY_FILE 才在 DTS 阶段生效。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/app.overlay)
    list(APPEND EXTRA_DTC_OVERLAY_FILE ${CMAKE_CURRENT_SOURCE_DIR}/app.overlay)
endif()

# cpu2 的 GP 相对寻址（SoC Kconfig select RISCV_GP）在加 glue 后越界，关掉链接器
# 松弛；多出的 ~12 KB 代码由 overlay 里扩大 sram_ro 抵消。
add_link_options(-Wl,--no-relax)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crypto-test-cpu2)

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
