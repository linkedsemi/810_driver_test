# SPDX-License-Identifier: Apache-2.0
#
# crypto_test 装配清单：决定两核镜像各自编译哪些测试包。
#
# 用法：
#   * 单核测试：在 _cpu1 / _cpu2 栏写包 id（目录名去掉 test_ 前缀）。
#   * 双核测试：在 _dual 栏写 selection_id（如 perf），两核各自的半个包自动认领。
#   * 加/删测试：改对应一行；变量名前缀必须与应用目录名一致
#     （crypto_test -> CRYPTO_TEST）。

set(CRYPTO_TEST_PACKS_cpu1
        mbedtls         # mbedtls 库测试
        otbn            # OTBN 直连测试
        otbn_selftest   # OTBN 自检
        # crypto_api    # 暂不启用
        )

set(CRYPTO_TEST_PACKS_cpu2
        mbedtls         # mbedtls 库测试（硬件引擎/代理）
        )

# 双核测试栏：写 selection_id，不是包 id。
set(CRYPTO_TEST_PACKS_dual
        perf            # 加密/驱动吞吐
        otbn_deleg      # OTBN 代理
        )

foreach(_dual_sid IN LISTS CRYPTO_TEST_PACKS_dual)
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
        list(APPEND CRYPTO_TEST_PACKS_${_dual_cpu} ${_dual_pid})
    endforeach()
endforeach()
list(REMOVE_DUPLICATES CRYPTO_TEST_PACKS_cpu1)
list(REMOVE_DUPLICATES CRYPTO_TEST_PACKS_cpu2)

set(CRYPTO_TEST_PACKS
        ${CRYPTO_TEST_PACKS_cpu1}
        ${CRYPTO_TEST_PACKS_cpu2})
