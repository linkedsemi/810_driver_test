# SPDX-License-Identifier: Apache-2.0
#
# cpu2 平台胶水（E3 §3.5(b)）：
#   peer_ready.c   停泊 ztest 默认入口 + 服务就绪上报（否则 cpu2 上电自跑全部套件）
#   peer_control.c 通用控制面（START / RESET_INFO / IOPMP_PROBE / TARGET_STATS / MODE_SET）
#   echo_peer.c    perf_mbox 的 64 B 回环服务
zephyr_include_directories(${CMAKE_CURRENT_SOURCE_DIR})
zephyr_library_sources(peer_ready.c peer_control.c echo_peer.c iopmp_probe.c app_iwdg_reset.c)
