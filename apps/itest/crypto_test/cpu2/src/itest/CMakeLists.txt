# SPDX-License-Identifier: Apache-2.0
#
# cpu2 的框架装配。与 cpu1 的唯一差别是下面两条 EXCLUDE —— 漏了会“编得过但跑不对”。

file(GLOB itest_core_sources ${ITEST_SHARED_ROOT}/core/*.c)

# 1) 次核不注册 itest 命令：本核有自己的原生 shell（810 是 UART5），
#    再编 itest_shell.c 会抢命令表。
list(FILTER itest_core_sources EXCLUDE REGEX "itest_shell\\.c$")

# 2) itest_stage.c 是【主核引导阶段】，绝不能编进次核：
#    它的 SYS_INIT(APPLICATION, 99) 会 itest_peer_init_primary() 把次核刚写好的
#    READY / 共享内存清零，还会调 itest_port_boot_peer() —— 结果主核永远等到
#    peer NOT ready。次核的就绪流程在 glue/ 里自己写。
list(FILTER itest_core_sources EXCLUDE REGEX "itest_stage\\.c$")

file(GLOB itest_common_sources ${ITEST_SHARED_ROOT}/common/*.c)
file(GLOB itest_port_sources   ${CMAKE_CURRENT_SOURCE_DIR}/port/*.c)

itest_app_truth_tables()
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

target_compile_definitions(app PRIVATE
        # 本核是被动半边：只回结果，不转发日志、不当权威表
        ITEST_PEER_SECONDARY=1
        # 与 cpu1 填同一个 consumer 序号（那一组物理通道是两核共用的约定）
        ITEST_CTRL_CHANNEL_INDEX=10
        ITEST_TEST_TIMEOUT_MS=120000)

itest_app_verify_elf()
