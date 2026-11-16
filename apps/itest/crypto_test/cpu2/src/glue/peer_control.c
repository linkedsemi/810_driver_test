/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * itest / crypto_test cpu2 —— 最小控制面。
 *
 * 只处理本 app 真正需要的两件事：
 *   RESET_INFO  复位原因（只有本核看得到 SYSC_APP_PER）
 *   START       一次性对核批量：在本核把父组整组跑完
 * 其余控制帧一律回 -ENOTSUP：本 app 没有共享引脚切换（MODE_SET）、没有 IOPMP
 * 探针、没有 dispatch 型 target 套件（TARGET_STATS）。
 *
 * 之所以做成最小集：cpu2 的代码区只有 384 KB，完整控制面会把 .data 加载地址
 * 推过 GP 相对寻址范围（R_RISCV_GPREL_I），而关掉链接器松弛又要多花 ~12 KB
 * 代码，两边都不划算。
 */
#include <zephyr/kernel.h>

#include <errno.h>
#include <string.h>

#include "itest_peer.h"
#include "itest_run.h"
#include "itest_reset.h"

K_MSGQ_DEFINE(peer_ctrl_q, sizeof(struct itest_ctrl_msg), 4, 4);

static void peer_ctrl_isr_cb(const struct itest_ctrl_msg *msg)
{
	(void)k_msgq_put(&peer_ctrl_q, msg, K_NO_WAIT);
}

static void peer_ctrl_dispatch(struct itest_ctrl_msg *msg,
			       struct itest_ctrl_msg *ack)
{
	if (msg->type == ITEST_CTRL_RESET_INFO) {
		ack->arg0 = itest_reset_reason();
		ack->status = itest_reset_valid() ? 0u : (uint32_t)-ENODATA;
	} else if (msg->type == ITEST_CTRL_HWRESET) {
		extern void app_iwdg_reset_main(void) __attribute__((weak));

		if (app_iwdg_reset_main == NULL) {
			printk("[itest-cpu2] hwreset: not supported by this image\n");
			ack->status = (uint32_t)-ENOTSUP;
			return;
		}
		app_iwdg_reset_main();
		ack->status = (uint32_t)-EIO;
	} else if (msg->type == ITEST_CTRL_START) {
		char group[sizeof(msg->reserved)];
		uint32_t pass = 0;
		uint32_t fail = 0;
		int nsuites = 0;

		memcpy(group, msg->reserved, sizeof(group));
		group[sizeof(group) - 1] = '\0';
		ack->status = (uint32_t)itest_run_group(group);
		itest_run_last_totals(&pass, &fail, &nsuites);
		ack->arg0 = pass;
		memcpy(&ack->reserved[0], &fail, sizeof(fail));
		memcpy(&ack->reserved[4], &nsuites, sizeof(nsuites));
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
static K_THREAD_STACK_DEFINE(peer_ctrl_stack, 6144);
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
