/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * itest / cpu2 —— 通用 peer 控制面（与 I3C 无关）。
 *
 * 主核在这个通道上问这个核这几件事（都是 ICTL **结构帧**，不是 Shell 命令：
 * 本核不注册 itest / ztest 命令集，UART5 原生 Shell 只是调试口）：
 *   RESET_INFO    复位原因（只有本核看得到 SYSC_APP_PER）
 *   HWRESET       自复位（破坏性，armed watchdog）
 *   IOPMP_PROBE   越界探针（破坏性）
 *   START         一次性对核批量：在本核把 reserved 里那个父组整组跑完
 *   TARGET_STATS  本核派发型（I3C target）套件的累计计数
 * 外加 MODE_SET：把共享引脚对在 I3C 与 I2C 之间切换。那是被测外设的事，
 * 所以本文件只留一个弱符号缺口，由 i3c glue 提供实现；没有 I3C 的镜像
 * 明确回 -ENOTSUP，而不是假装成功。
 *
 * 这里不认识任何一个测试包的名字，也不依赖 I3C 节点是否存在。
 */
#include <zephyr/kernel.h>

#include <errno.h>
#include <string.h>

#include "itest_peer.h"
#include "itest_run.h"
#include "itest_reset.h"

/* 控制消息队列：ISR 侧入队，线程侧处理（处理里会跑整组用例，不能在回调里做）。 */
K_MSGQ_DEFINE(peer_ctrl_q, sizeof(struct itest_ctrl_msg), 4, 4);

/* 本核的"切模式"实现，由 glue/i2c_mode.c 提供；没编进来时走下面的弱符号。 */
__weak int itest_cpu2_mode_set(uint8_t mode)
{
	ARG_UNUSED(mode);
	printk("[itest-cpu2] mode switch: not supported by this image\n");
	return -ENOTSUP;
}

static void peer_ctrl_isr_cb(const struct itest_ctrl_msg *msg)
{
	(void)k_msgq_put(&peer_ctrl_q, msg, K_NO_WAIT);
}

static void peer_ctrl_dispatch(struct itest_ctrl_msg *msg,
			       struct itest_ctrl_msg *ack)
{
	if (msg->type == ITEST_CTRL_MODE_SET) {
		ack->status = (uint32_t)itest_cpu2_mode_set((uint8_t)msg->arg0);
	} else if (msg->type == ITEST_CTRL_RESET_INFO) {
		/* Only this core can see SYSC_APP_PER (its DTS disables the
		 * cpu1 node), so cpu1 asks rather than reads. */
		ack->arg0 = itest_reset_reason();
		ack->status = itest_reset_valid() ? 0u : (uint32_t)-ENODATA;
	} else if (msg->type == ITEST_CTRL_HWRESET) {
		/* Destructive: arm this core's watchdog and never feed it.
		 * The state machine parks in k_sleep(), the watchdog resets
		 * the hart, and the verdict comes from the next boot. */
		if (msg->arg0 == ITEST_HWRESET_APP_IWDG) {
			/* Weak, not a compile-time gate: the reset state
			 * machine lives in test_app_iwdg, which this image may
			 * or may not contain.  When it is absent the symbol
			 * resolves to NULL. */
			extern void app_iwdg_reset_main(void)
				__attribute__((weak));

			if (app_iwdg_reset_main == NULL) {
				printk("[itest-cpu2] app_iwdg reset: not "
				       "supported by this image\n");
				ack->status = (uint32_t)-ENOTSUP;
				return;
			}

			printk("[itest-cpu2] arming app_iwdg, this hart will "
			       "reset\n");
			app_iwdg_reset_main();
			/* Practically unreachable: the watchdog takes the
			 * hart.  If it ever does return, say so instead of
			 * leaving cpu1 to interpret the silence. */
			ack->status = (uint32_t)-EIO;
		} else {
			/* Unknown reset target: never a silent success. */
			ack->status = (uint32_t)-ENOTSUP;
		}
	} else if (msg->type == ITEST_CTRL_IOPMP_PROBE) {
		/* Touches an address iopmp1 may deny.  If it is denied we
		 * never return here; the watchdog armed inside resets the
		 * hart and cpu1 sees the reason on the way back up.
		 *
		 * Weak for the same reason as app_iwdg_reset_main: the probe
		 * state machine ships with test_iopmp_probe_target, which not
		 * every image contains. */
		extern int itest_iopmp_probe_handle(
			const struct itest_ctrl_msg *msg,
			struct itest_ctrl_msg *ack) __attribute__((weak));

		if (itest_iopmp_probe_handle == NULL) {
			/* No probe state machine on this core.  Falling
			 * through to the unconditional ACK with status 0
			 * would fabricate a successful read of an address
			 * that was never touched. */
			printk("[itest-cpu2] iopmp probe: not supported by "
			       "this image\n");
			ack->status = (uint32_t)-ENOTSUP;
		} else {
			(void)itest_iopmp_probe_handle(msg, ack);
		}
	} else if (msg->type == ITEST_CTRL_TARGET_STATS) {
		/* Cumulative counts of the dispatcher-driven target suites.
		 * cpu1 samples this before and after its i3c_controller phase
		 * and folds the delta into the combined `run all` verdict.
		 *
		 * Packing (same as START, plus one more word): pass in arg0,
		 * fail in payload word 0, executed cases in word 1, and the
		 * number of target suites THIS image registered in word 2 --
		 * cpu1 compares the case delta against it, so a round that
		 * only half-triggered the targets reads as INCOMPLETE.
		 * 一个 target 都没有的镜像这里全是 0，cpu1 看到的是"对核没有
		 * 可派发套件"，不是"对核挂了"。 */
		uint32_t pass = 0;
		uint32_t fail = 0;
		uint32_t cases = 0;
		uint32_t total = 0;

		itest_run_dispatcher_totals(&pass, &fail, &cases);
		total = itest_run_dispatcher_suite_count();
		ack->status = 0;
		ack->arg0 = pass;
		memcpy(&ack->reserved[0], &fail, sizeof(fail));
		memcpy(&ack->reserved[4], &cases, sizeof(cases));
		memcpy(&ack->reserved[8], &total, sizeof(total));
	} else if (msg->type == ITEST_CTRL_START) {
		/* 低层一次性对核批量（itest_peer_request_run_ex）：reserved 里是父组
		 * selection_id，本核把这一组整组跑完。Shell 的 `itest run <selection_id>`
		 * 不走这条路径（它走结果面协议 v2 的 START），因此 ACK 只在整组结束后发出。 */
		char group[sizeof(msg->reserved)];
		uint32_t pass = 0;
		uint32_t fail = 0;
		uint32_t suites = 0;
		int nsuites = 0;

		memcpy(group, msg->reserved, sizeof(group));
		group[sizeof(group) - 1] = '\0';
		ack->status = (uint32_t)itest_run_group(group);

		/* Hand the totals back so cpu1 can print one summary for both
		 * cores: pass in arg0, fail in payload word 0, executed suite
		 * count in word 1.  The count is not decoration: a group that
		 * selected nothing returns 0 here, and cpu1 uses it to refuse
		 * to print PASS for a run that never happened. */
		itest_run_last_totals(&pass, &fail, &nsuites);
		suites = (uint32_t)nsuites;
		ack->arg0 = pass;
		memcpy(&ack->reserved[0], &fail, sizeof(fail));
		memcpy(&ack->reserved[4], &suites, sizeof(suites));
	} else {
		ack->status = (uint32_t)-ENOTSUP;
	}
}

static void peer_ctrl_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	for (;;) {
		struct itest_ctrl_msg msg;
		struct itest_ctrl_msg ack = {
			.magic = ITEST_CTRL_MAGIC,
			.type = ITEST_CTRL_MODE_ACK,
		};

		if (k_msgq_get(&peer_ctrl_q, &msg, K_FOREVER) != 0) {
			continue;
		}
		if (msg.magic != ITEST_CTRL_MAGIC) {
			continue;
		}

		ack.seq = msg.seq;
		ack.arg0 = msg.arg0;
		peer_ctrl_dispatch(&msg, &ack);
		(void)itest_peer_ctrl_send(&ack);
	}
}

/* 线程会跑整组用例并打印，给它足够栈。 */
static K_THREAD_STACK_DEFINE(peer_ctrl_stack, 8192);
static struct k_thread peer_ctrl_td;

int peer_control_init(void)
{
	int rc;

	itest_peer_ctrl_set_handler(peer_ctrl_isr_cb);
	rc = itest_peer_ctrl_init();
	if (rc != 0) {
		printk("[itest-cpu2] control channel unavailable: %d\n", rc);
		return rc;
	}

	k_thread_create(&peer_ctrl_td, peer_ctrl_stack,
			K_THREAD_STACK_SIZEOF(peer_ctrl_stack),
			peer_ctrl_thread, NULL, NULL, NULL, K_PRIO_PREEMPT(9), 0,
			K_NO_WAIT);
	k_thread_name_set(&peer_ctrl_td, "peer_ctrl");
	return 0;
}
