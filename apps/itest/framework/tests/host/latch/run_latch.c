/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归：**超时锁存之后的远端绕过**（任务 29）。
 *
 * 被测的是“不经过 itest_run_group() 的那几条路”：
 *   一次性 START 请求  itest_peer_request_run_ex()      （低层入口，shell 已不再走它）
 *   通用控制请求      itest_peer_request_ex(CTRL_START) （任何“原生”桥接）
 *   低层 START_GROUP  itest_rsync_start()               （`run all` / 双核父组；
 *                                                       v2 起必须先有验证
 *                                                       通过的 HELLO 会话）
 *
 * 旧缺陷（任务 29 修的就是它）：锁存位只在 itest_run_group() 里判，所以
 * cpu1 本地组超时之后，Shell 对 CPU2-only 组仍然直接调
 * itest_peer_request_run_ex()，START 照样发出去 —— 板上状态已经因为那条卡住
 * 的用例不可信，对核却又跑了一整组。
 *
 * 任务 54 之后 `itest run <对核名字>` 也改走 `itest_run_group()`（与本地/双端
 * 同一条生命周期），所以这里验的是**低层兜底**：即使未来有人新增调用者忘了
 * 过闸门，帧也发不出去。真 CPU2-only 路由在 tests/host/group/run_shell.c。
 *
 * 这里全部用真实源文件（itest_peer.c / itest_rsync.c / itest_gate.c /
 * itest_watchdog.c），对核那一端由 latch_rt.c 的 mbox 替身按协议回执，
 * 所以三条断言同时成立：
 *   1. 未锁存时：请求成功返回**并且**帧真的上了通道（不是桩返回 0）；
 *   2. 锁存后：三条路径都 -EBUSY、都打印 RESET REQUIRED、**帧一帧都没发**；
 *   3. 只读请求（RESET_INFO / TARGET_STATS）在锁存后照常可用 —— list/summary
 *      这类命令必须还能看到现场。
 *
 * 锁存本身走真路径：arm 一个 50 ms 的 deadline，睡过去，由独立监督线程
 * 判越界并写锁存位（与板上本地组卡住时同一段代码）。
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>

#include "itest_gate.h"
#include "itest_peer.h"
#include "itest_rsync.h"
#include "itest_watchdog.h"
#include "latch_rt.h"

static int fails;

#define CHECK(cond, ...)                                                       \
	do {                                                                   \
		if (!(cond)) {                                                 \
			printf("  FAIL %s:%d: ", __func__, __LINE__);          \
			printf(__VA_ARGS__);                                   \
			printf("\n");                                          \
			fails++;                                               \
		}                                                              \
	} while (0)

static const char *last_refusing(void)
{
	const char *l = host_log_find_last("REFUSING");

	return (l != NULL) ? l : "(no REFUSING line)";
}

int main(void)
{
	if (host_latch_init() != 0) {
		printf("FAIL: cannot set up the host runtime\n");
		return 2;
	}

	/* ---- A. 未锁存：远端两条路径 + 只读请求都正常 ------------------ */
	printf("[1] before any timeout the remote paths work end to end\n");
	host_log_reset();

	uint32_t status = 0xFFFFFFFFu;
	uint32_t pass = 0;
	uint32_t fail = 0;
	uint32_t suites = 0;
	int rc = itest_peer_request_run_ex("i2c", 1000, &status, &pass, &fail,
					   &suites);

	CHECK(rc == 0, "cpu2-only run -> %d (expected 0)", rc);
	CHECK(host_latch_ctrl_tx(ITEST_CTRL_START) == 1u,
	      "the START frame must really reach the channel (%u)",
	      host_latch_ctrl_tx(ITEST_CTRL_START));
	/* 回执载荷是从对核的 MODE_ACK 里解出来的：证明整条请求/应答真的走了
	 * 一趟 mbox，而不是某个桩就地返回 0。 */
	CHECK(status == 0u && pass == 7u && fail == 0u && suites == 1u,
	      "the ACK payload must be parsed (status=%u pass=%u fail=%u "
	      "suites=%u)", status, pass, fail, suites);

	struct itest_rsync_info info;

	/* v2 的会话顺序是硬的：先 HELLO（回执回显 run_id → 置会话），再 START。
	 * 没有验证过的会话时 START 一帧都不发（返回 -EPROTO），所以这里必须先
	 * 走完握手，才测得到“帧真的上了通道”。 */
	rc = itest_rsync_hello(0x5A5A0001u, 1000, NULL);
	CHECK(rc == 0, "HELLO -> %d (expected 0)", rc);
	CHECK(host_latch_res_tx(ITEST_RES_HELLO) == 1u,
	      "the HELLO frame must really reach the channel (%u)",
	      host_latch_res_tx(ITEST_RES_HELLO));

	memset(&info, 0, sizeof(info));
	rc = itest_rsync_start(0xB903u, 0, 1000, &info);
	CHECK(rc == 0, "peer START_GROUP -> %d (expected 0)", rc);
	CHECK(host_latch_res_tx(ITEST_RES_START_GROUP) == 1u,
	      "the START_GROUP frame must really reach the channel (%u)",
	      host_latch_res_tx(ITEST_RES_START_GROUP));
	/* START_ACK 现在带 selector/flags 回显 + 逻辑 PASS/FAIL + 执行端条数。 */
	CHECK(info.status == 0 && info.pass == 7u && info.fail == 0u &&
	      info.group_cases == 1u && info.selector == 0xB903u,
	      "the START_ACK payload must be parsed (status=%d pass=%u fail=%u "
	      "cases=%u sel=0x%04x)", info.status, (unsigned)info.pass,
	      (unsigned)info.fail, (unsigned)info.group_cases,
	      (unsigned)info.selector);

	uint32_t st = 0xFFFFFFFFu;
	uint32_t arg = 0;

	rc = itest_peer_request_ex(ITEST_CTRL_RESET_INFO, 0, 1000, &st, &arg);
	CHECK(rc == 0, "read-only request -> %d (expected 0)", rc);
	CHECK(!host_log_has("REFUSING"), "nothing may be refused before a latch");

	/* ---- B. 真超时路径：监督线程越界 -> 公共门禁锁存 ---------------- */
	printf("[2] a real deadline overrun latches the gate\n");
	host_log_reset();
	itest_watchdog_arm("stuck_suite", 50);
	k_msleep(400);
	itest_watchdog_disarm();

	CHECK(itest_gate_blocked(), "the deadline monitor must latch the gate");
	CHECK(host_log_has("TIMEOUT suite 'stuck_suite'"),
	      "the monitor must report the overrun on its own");
	CHECK(host_log_has("RESET REQUIRED"),
	      "the latch must say the board has to be reset");

	/* ---- C. 一次性 START 请求（低层入口，shell 已不再走它） --------- */
	printf("[3] a latched board refuses the one-shot cpu2 run request\n");
	host_log_reset();
	unsigned ctrl_before = host_latch_ctrl_tx(ITEST_CTRL_START);

	status = 0xFFFFFFFFu;
	rc = itest_peer_request_run_ex("i2c", 1000, &status, &pass, &fail,
				       &suites);
	CHECK(rc == -EBUSY, "cpu2-only run -> %d (expected -EBUSY)", rc);
	CHECK(host_log_has("REFUSING cpu2 run 'i2c'"), "the refusal must name the "
	      "entry and the group: %s", last_refusing());
	CHECK(host_log_has("RESET REQUIRED"), "the refusal must repeat the reason");
	CHECK(host_log_has("RESET the board"), "the refusal must ask for a reset");
	CHECK(host_latch_ctrl_tx(ITEST_CTRL_START) == ctrl_before,
	      "no START frame may leave the board (%u -> %u)", ctrl_before,
	      host_latch_ctrl_tx(ITEST_CTRL_START));

	/* ---- D. 通用控制请求里的 START（未来“原生”桥接的兜底） -------- */
	printf("[4] a bare CTRL_START request is refused by the same gate\n");
	host_log_reset();
	st = 0xFFFFFFFFu;
	rc = itest_peer_request_ex(ITEST_CTRL_START, 0, 1000, &st, NULL);
	CHECK(rc == -EBUSY, "CTRL_START -> %d (expected -EBUSY)", rc);
	CHECK(host_log_has("REFUSING peer START"), "the refusal must name the "
	      "low-level entry: %s", last_refusing());
	CHECK(host_latch_ctrl_tx(ITEST_CTRL_START) == ctrl_before,
	      "no START frame may leave the board (%u -> %u)", ctrl_before,
	      host_latch_ctrl_tx(ITEST_CTRL_START));

	/* ---- E. 低层 START_GROUP（itest_rsync.c 主核发送前） ----------- */
	printf("[5] the low-level START_GROUP send is refused as well\n");
	host_log_reset();
	unsigned res_before = host_latch_res_tx(ITEST_RES_START_GROUP);

	memset(&info, 0, sizeof(info));
	rc = itest_rsync_start(0xB903u, 0, 1000, &info);
	CHECK(rc == -EBUSY, "START_GROUP -> %d (expected -EBUSY)", rc);
	/* 线格式里没有名字：日志只能说出它是哪种选择器（父组 / 批量）。 */
	CHECK(host_log_has("REFUSING peer START 'parent group'"),
	      "the refusal must name the entry and the selector shape: %s",
	      last_refusing());
	CHECK(host_latch_res_tx(ITEST_RES_START_GROUP) == res_before,
	      "no START_GROUP frame may leave the board (%u -> %u)", res_before,
	      host_latch_res_tx(ITEST_RES_START_GROUP));

	/* ---- F. 只读命令仍然可用（list / summary 的底座） -------------- */
	printf("[6] read-only requests still work while latched\n");
	host_log_reset();
	st = 0xFFFFFFFFu;
	arg = 0;
	rc = itest_peer_request_ex(ITEST_CTRL_RESET_INFO, 0, 1000, &st, &arg);
	CHECK(rc == 0, "RESET_INFO -> %d (expected 0)", rc);
	/* 对核统计（TARGET_STATS）是 list/summary 唯一还需要对核的只读请求：
	 * 旧的 LIST 清单帧已随 RLOG 中继一起删除（日志不再跨核），通道上没有
	 * 任何叫 LIST 的控制帧或命令。 */
	{
		uint32_t tp = 0, tf = 0, tc = 0, tt = 0;

		rc = itest_peer_request_target_stats(1000, &tp, &tf, &tc, &tt);
		CHECK(rc == 0, "TARGET_STATS -> %d (expected 0)", rc);
	}
	CHECK(host_latch_ctrl_tx(ITEST_CTRL_TARGET_STATS) == 1u,
	      "the read-only target-stats request must still go out (%u)",
	      host_latch_ctrl_tx(ITEST_CTRL_TARGET_STATS));
	CHECK(!host_log_has("REFUSING"),
	      "read-only commands must not be routed through the run gate");

	if (fails != 0) {
		printf("\n--- log of the last scenario ---\n");
		host_log_dump();
	}
	printf("%s: %d failure(s)\n", fails == 0 ? "PASS" : "FAIL", fails);
	return fails == 0 ? 0 : 1;
}
