# SPDX-License-Identifier: Apache-2.0
#
# cpu2/src —— 框架装配 + 按清单装载本核测试包。

zephyr_include_directories(.)

# 框架本体（注意 itest/CMakeLists.txt 里的两条 EXCLUDE）
add_subdirectory(itest)

# 本核自己的包（cpu2/src/test_<id>/）。cpu1 侧的双核模板包不在这里装。
foreach(_pack IN LISTS DRIVER_TEST_PACKS_cpu2)
    itest_add_pack(${_pack})
endforeach()
unset(_pack)

# 次核 glue（控制面 / 结果面 / READY）放 glue/，E3 §3.5(b) 的五件事。
# 骨架阶段先留空目录，等核骨架那一步再填。
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/glue/CMakeLists.txt")
    add_subdirectory(glue)
endif()
