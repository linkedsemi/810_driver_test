# SPDX-License-Identifier: Apache-2.0
#
# driver_test 装配清单：决定两核镜像各自编译哪些测试包。
#
# 用法：
#   * 单核测试：在 _cpu1 / _cpu2 栏写包 id（目录名去掉 test_ 前缀）。
#   * 双核测试：在 _dual 栏写 selection_id（如 i3c），两核各自的半个包自动认领。
#   * 加/删测试：改对应一行；变量名前缀必须与应用目录名一致
#     （driver_test -> DRIVER_TEST）。

set(DRIVER_TEST_PACKS_cpu1
        rtc_timer       # 软件 RTC
        spid
        trng
        flash
        sec_iwdg
        sec_iwdg_reset  # 看门狗复位（破坏性）
        iopmp_probe     # 跨核越权功能探针（cpu2 主动触发 IOPMP 错误，手动）
        app_iwdg_reset  # app_iwdg 复位核对（破坏性）
        uart            # 链路自检
        mbedtls         # 2026-11-18 从 crypto_test 并入（OTBN ALT + 硬件 AES ALT）
        otbn_selftest   # 2026-11-18 从 crypto_test 并入（mbedtls selftest）
        otbn_scheme     # 2026-11-27 从 projects/otbn_scheme_test 并入（ECDSA/SM2 scheme）
        sm4_hw          # 2026-12-09 从 cpu2 迁入：SM4 硬件 ALT 功能面（9 例）
        )

set(DRIVER_TEST_PACKS_cpu2
        adc_temper
        i2cf
        qspi_flash
        app_iwdg
        dma
        spi_spif
        pwm
        mbedtls_hw      # hash-only（SHA/SM3 硬件 ALT）；2026-12-09 撤销 cipher 源码/AES/SM4 ALT
        # sm4_hw        # 2026-12-09 迁到 cpu1（安全核）：AES/SM4 硬件路径统一在 cpu1
        # crypto_api    # 未启用：用户 2026-11-27 决定不再测试 Zephyr crypto 驱动接口（包目录保留）
        )

# 双核测试栏：写 selection_id，不是包 id。
set(DRIVER_TEST_PACKS_dual
        i3c             # cpu1 i3c_controller  <-> cpu2 i3c_target
        i2c             # cpu1 i2c_pure_ctrl   <-> cpu2 i2c_pure_target
        mbox            # cpu1 mbox target    <-> cpu2 mbox_controller
        otbn_deleg      # 2026-11-18 从 crypto_test 并入：cpu1 server <-> cpu2 client
        crypto_conc     # 2026-12-18 新增双核并发：cpu1 OTBN/AES/SM4 + cpu2 HW SHA
        )

foreach(_dual_sid IN LISTS DRIVER_TEST_PACKS_dual)
    set(_dual_hits "")
    foreach(_dual_cpu IN ITEMS cpu1 cpu2)
        file(GLOB _dual_dirs "${CMAKE_CURRENT_LIST_DIR}/${_dual_cpu}/src/test_*")
        foreach(_dual_dir IN LISTS _dual_dirs)
            if(NOT IS_DIRECTORY "${_dual_dir}")
                continue()
            endif()
            set(_dual_yaml "${_dual_dir}/suite.yaml")
            if(NOT EXISTS "${_dual_yaml}")
                continue()
            endif()
            file(STRINGS "${_dual_yaml}" _dual_lines REGEX "^selection_id:")
            foreach(_dual_line IN LISTS _dual_lines)
                string(REGEX REPLACE "^selection_id:[ \t]*" "" _dual_val "${_dual_line}")
                string(REGEX REPLACE "^[\"']|[\"']$" "" _dual_val "${_dual_val}")
                string(STRIP "${_dual_val}" _dual_val)
                if(_dual_val STREQUAL _dual_sid)
                    get_filename_component(_dual_name "${_dual_dir}" NAME)
                    string(REGEX REPLACE "^test_" "" _dual_pid "${_dual_name}")
                    list(APPEND _dual_hits "${_dual_cpu}:${_dual_pid}")
                endif()
            endforeach()
        endforeach()
    endforeach()
    list(LENGTH _dual_hits _dual_n)
    if(NOT _dual_n EQUAL 2)
        message(FATAL_ERROR
                "packs.cmake 双核栏: '${_dual_sid}' 应恰好命中 cpu1 / cpu2 各一个包"
                "（按 suite.yaml 的 selection_id 认领），实际 ${_dual_n} 个：'${_dual_hits}'。"
                " 两半缺一不可：先适配对核那个包，或把这一行从双核栏里拿掉。")
    endif()
    foreach(_dual_hit IN LISTS _dual_hits)
        string(REPLACE ":" ";" _dual_pair "${_dual_hit}")
        list(GET _dual_pair 0 _dual_cpu)
        list(GET _dual_pair 1 _dual_pid)
        list(APPEND DRIVER_TEST_PACKS_${_dual_cpu} ${_dual_pid})
    endforeach()
endforeach()
list(REMOVE_DUPLICATES DRIVER_TEST_PACKS_cpu1)
list(REMOVE_DUPLICATES DRIVER_TEST_PACKS_cpu2)

set(DRIVER_TEST_PACKS
        ${DRIVER_TEST_PACKS_cpu1}
        ${DRIVER_TEST_PACKS_cpu2})
