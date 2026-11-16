# SPDX-License-Identifier: Apache-2.0
#
# driver_test / cpu1 —— 主核（primary）：唯一控制台、唯一派发、唯一权威表。
#
# 接线段顺序固定，不要调换：
#   阶段 1（configure）必须在 find_package(Zephyr) 之前：包声明的 conf / overlay
#   要在那一刻就是最终值（EXTRA_CONF_FILE / EXTRA_DTC_OVERLAY_FILE）。
#   阶段 2（挂宏）必须在 app target 存在之后。

cmake_minimum_required(VERSION 3.20.0)

# 路径锚点：只从这两个派生，不逐处数 ../
#   ITEST_APP_ROOT   <...>/apps/itest/driver_test   （packs.cmake / platform.yaml 所在）
#   ITEST_TREE_ROOT  <...>/apps/itest                   （framework 与 app 同级）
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
itest_app_configure(${ITEST_APP_ROOT} cpu1 ${DRIVER_TEST_PACKS})

# 顶层必须有字面的 project()：否则 CMake 注入一个假的并用宿主工具链探测编译器，
# 把 /usr/bin/objcopy 缓存进 CMakeCache，交叉构建的 post-build 会失败。
#
# 平台层 DT（别名 / chosen / 分区 / 模块 dtsi 的 include）写在 app.overlay。
# 不要把它再加进 EXTRA_DTC_OVERLAY_FILE：Zephyr 会自动发现 app 目录下的
# app.overlay 并放进 DTC_OVERLAY_FILE；重复追加会让它在包 overlay **之后**
# 再应用一次，把包刚置成 okay 的节点改回 disabled（静默覆盖，DTC 不报错）。

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(driver-test-cpu1)

# 阶段 2：把生成器结果挂到 app（5 个宏一个不能少）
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

# 810 自己的版本 / 启动链定义放这里（本项目原有工程保留自己的）。
# 注意：不要用 add_definitions() 给 app 加宏——app 是顶层 target，只对本目录
# 之后新建的 target 生效，宏会静默丢失。需要就给 app 用 target_compile_definitions。

add_subdirectory(src)
