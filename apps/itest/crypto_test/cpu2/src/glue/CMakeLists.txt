# SPDX-License-Identifier: Apache-2.0
#
# crypto_test cpu2 平台胶水（与 driver_test 同构）：
#   peer_ready.c   停泊 ztest 默认入口 + READY 上报/心跳
#   peer_control.c 控制面（START / RESET_INFO / HWRESET / IOPMP_PROBE / TARGET_STATS / MODE_SET）
#
# 回环服务不在这里：crypto 的 64 B echo 由 test_perf_peer 包自带。
zephyr_include_directories(${CMAKE_CURRENT_SOURCE_DIR})
zephyr_library_sources(peer_ready.c peer_control.c)
