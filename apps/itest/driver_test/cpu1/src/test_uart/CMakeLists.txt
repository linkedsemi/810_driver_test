# SPDX-License-Identifier: Apache-2.0
# 每个测试包的 CMakeLists.txt 只有这一行：按 ITEST_GEN_ROLE 挂本核该编的 .c 与 -I。
# 不要在这里写包名、套件名或清单——那三样分别属于 packs.cmake 与 suite.yaml。
itest_pack_sources(${CMAKE_CURRENT_SOURCE_DIR})
