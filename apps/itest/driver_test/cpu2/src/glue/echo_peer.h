/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cpu2 glue: perf_ch5 -> perf_ch6 的 64 B 回环服务。
 *
 * stop/resume 供需要独占 perf_ch5/perf_ch6 的测试组（mbox 的 4 KB/RTC 用例）
 * 在组内临时让路；两者都是幂等的，失败路径也必须能恢复。
 */
#ifndef ECHO_PEER_H
#define ECHO_PEER_H

int echo_peer_start(void);
int echo_peer_stop(void);
int echo_peer_resume(void);

#endif /* ECHO_PEER_H */
