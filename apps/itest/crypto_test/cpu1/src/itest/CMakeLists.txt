# SPDX-License-Identifier: Apache-2.0
#
# cpu1 的框架装配。框架本体（core/common）在 apps/itest/framework/，两核共用一份；
# 本目录只放本核 port 实现与宏。ITEST_SHARED_ROOT / ITEST_APP_ROOT / ITEST_GEN_*
# 由顶层 CMakeLists.txt 的 itest_app_configure() 留下（同一个作用域）。
#
# 本文件不含任何套件清单：装哪些包只由 <app>/packs.cmake 决定。

file(GLOB itest_core_sources   ${ITEST_SHARED_ROOT}/core/*.c)
file(GLOB itest_common_sources ${ITEST_SHARED_ROOT}/common/*.c)
file(GLOB itest_port_sources   ${CMAKE_CURRENT_SOURCE_DIR}/port/*.c)

# 构建期权威表：按 compile_commands.json 的真实编译条件生成 itest_catalog.h / table.json。
# 必须在“消费生成头的 TU 所在目录”调，OBJECT_DEPENDS 才认得到它。
itest_app_truth_tables()

# 框架 TU 直接 #include 生成表：在“加源码的目录”里挂 OBJECT_DEPENDS。
itest_app_generated_depends(${itest_core_sources})

target_sources(app PRIVATE
        ${itest_core_sources}
        ${itest_common_sources}
        ${itest_port_sources})

zephyr_include_directories(
        ${ITEST_SHARED_ROOT}/core
        ${ITEST_SHARED_ROOT}/common
        ${ITEST_SHARED_ROOT}/port
        ${CMAKE_CURRENT_SOURCE_DIR}/port)

# 框架宏。必须用 target_compile_definitions(app …)，不能用 add_definitions()
# ——后者只影响本目录之后新建的 target，app 是顶层建的，宏会静默丢失。
target_compile_definitions(app PRIVATE
        # 本核具备驱动对核的控制通道（模式切换 / 跨核探针）
        ITEST_HAS_PEER_CTRL=1
        # 那 32 字节控制面 mbox consumer 的序号：本仓库是 7，810 填自己的。
        # 必须与 board 上 mbox 子节点顺序成对，错位是静默串道。
        ITEST_CTRL_CHANNEL_INDEX=10
        ITEST_TEST_TIMEOUT_MS=120000)

# 链接后强校验：生成表 vs 最终 ELF 的 suite/case 符号逐名比对，差异即 FATAL。
itest_app_verify_elf()
