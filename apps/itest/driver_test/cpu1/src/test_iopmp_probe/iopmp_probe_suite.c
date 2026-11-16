/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * IOPMP 触发错误的 cpu1 侧入口。
 *
 * 流程见 iopmp_peer_test.c：先让 cpu2 读它自己的地址（放行，必须成功），
 * 再让它读 cpu1 SRAM（iopmp1 本应拒绝）——被拒绝时 cpu2 trap，包内 3 s
 * app_iwdg 复位该核，cpu1 通过共享握手看到它回来后再核对失败原因。
 * 该用例会让 cpu2 复位，归 manual：批量 `itest run all` 不会自动触发。
 */
#include <zephyr/ztest.h>

extern int itest_iopmp_peer_run(void);

ZTEST_SUITE(iopmp_probe_peer, NULL, NULL, NULL, NULL, NULL);

ZTEST(iopmp_probe_peer, denied_access)
{
	zassert_ok(itest_iopmp_peer_run(), "iopmp probe failed (see console)");
}
