# SPDX-License-Identifier: Apache-2.0
# otbn_deleg_server 测试包：源码、suite.yaml、私有头都在本目录。
# 源码清单由目录决定（suite.yaml 的 sources 在生成期校验完整性），
# 这里只把本核该编的 .c 与 include 目录挂到 app。
itest_pack_sources(${CMAKE_CURRENT_SOURCE_DIR})
