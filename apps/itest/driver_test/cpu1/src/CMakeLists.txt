# SPDX-License-Identifier: Apache-2.0
#
# cpu1/src —— 框架装配 + 按清单装载测试包。
# 本文件不认识任何包名：装哪些只由 <app>/packs.cmake 决定。

zephyr_include_directories(.)

# 框架本体（core / common / 本核 port 实现）+ 权威表 + ELF 校验
add_subdirectory(itest)

# 测试包：目录名就是包 id。双核模板包（core: [primary, secondary]）只在
# cpu1/src 放一份，cpu2 侧由 itest_add_pack() 回落到这里。
foreach(_pack IN LISTS DRIVER_TEST_PACKS_cpu1)
    itest_add_pack(${_pack})
endforeach()
unset(_pack)

# 平台胶水（公共头 / 板级公共源）。包目录之外，删包不影响它。
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/glue/CMakeLists.txt")
    add_subdirectory(glue)
endif()
