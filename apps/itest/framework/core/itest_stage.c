/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Framework-owned cpu1 boot stage (shared by every set).
 *
 * ztest owns main() when CONFIG_ZTEST_SHELL is enabled, so the peer bring-up
 * runs from APPLICATION SYS_INIT hooks: disable any BL2 watchdog first, clear
 * stale SHMEM state, boot cpu2 and wait for READY. The shell becomes usable
 * after these hooks return.
 */
#include <errno.h>

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/logging/log.h>

#include "port.h"
#include "itest_inventory.h"
#include "itest_peer.h"
#include "itest_reset.h"
#include "itest_run.h"

LOG_MODULE_REGISTER(itest_stage, LOG_LEVEL_INF);

/* 默认的板级初始化：新平台不覆盖这个弱符号也能正常编译。 */
__weak void itest_port_init_stage(void)
{
}


static int itest_early_init(void)
{
	/* Before the BL2 watchdog is touched: reset_reason_init() clears the
	 * hardware source latches, so it must be the first thing to read them. */
	itest_reset_init();
	itest_reset_print("cpu1");

	itest_port_disable_bl2_wdt();
	return 0;
}
SYS_INIT(itest_early_init, APPLICATION, 0);

/* 板级外设（片上 i2c target、性能遥测接收端……）全部由 port 层完成，
 * core 不再包含任何具体节点/别名。 */
static int board_stage_init(void)
{
	itest_port_init_stage();
	return 0;
}
SYS_INIT(board_stage_init, APPLICATION, 50);

static void peer_wait_thread(void *a, void *b, void *c)
{
	int rc;

	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	rc = itest_port_wait_peer_ready(5000);
	printk("[itest] peer %s (rc=%d)\n",
	       rc == 0 ? "READY" : "NOT ready", rc);

	/* 对核清单协商：问一次，才有资格裁剪编译期静态枚举的候选行。
	 * 失败不阻塞 Shell——候选行保持“存在”，缺片仍由结果流兜底。 */
	if (rc == 0) {
		int irc = -EAGAIN;

		/* 对核的控制通道在其 APPLICATION 10 就绪、READY 在 99 ——
		 * 正常情况下一次就成。这里仍重试几次，防止 READY 刚置位时
		 * 第一次请求撞在 FIFO/中断尚未稳定的窗口里。 */
		for (int attempt = 0; attempt < 3 && irc != 0; attempt++) {
			irc = itest_inventory_fetch(500);
			if (irc != 0) {
				k_msleep(100);
			}
		}
		if (irc == 0) {
			printk("[itest] peer inventory: %u case(s)\n",
			       (unsigned int)itest_inventory_count());
		} else if (irc == -EPROTO) {
			/* 对核装配摘要与本镜像不一致：两核不是同一批镜像，清单
			 * 不能作为裁剪依据。大声报出来，别让“只重烧一核”变成
			 * 后面难以定位的 unknown/missing。 */
			LOG_ERR("peer inventory rejected: assembly digest mismatch "
				"(mixed images) -- reflash both cores");
		} else {
			/* prot 反馈 3.2：失败要 ERR 级、显眼可见。 */
			LOG_ERR("peer inventory unavailable (%d); compiled "
				"candidates stay active", irc);
		}
	}
}

/* 这个线程除了等 READY，还要在这个栈上跑一次分片清单协商（mbox 发送、
 * 信号量等待、memcpy），1024 偏紧；给到 1536。 */
static K_THREAD_STACK_DEFINE(peer_wait_stack, 1536);
static struct k_thread peer_wait_td;

static int itest_stage_init(void)
{
	int rc;

	/* Clear stale SHMEM before releasing cpu2 (prevents a false ready). */
	itest_peer_init_primary();

	rc = itest_port_boot_peer();
	printk("[itest] boot_peer rc=%d\n", rc);

	/* Never block the shell on the idle peer: local suites must be usable
	 * while the peer is still booting. */
	if (rc == 0) {
		k_thread_create(&peer_wait_td, peer_wait_stack,
				K_THREAD_STACK_SIZEOF(peer_wait_stack),
				peer_wait_thread, NULL, NULL, NULL,
				K_PRIO_PREEMPT(9), 0, K_NO_WAIT);
		k_thread_name_set(&peer_wait_td, "itest_peer_wait");
	}

	/* 只列真实存在的命令：`safe` 从来不是合法的组名，写进提示只会把
	 * 人手引到一条 `itest run safe` 上（它既不是父组 selection_id，也不
	 * 再按套件名前缀兜底，只会得到 NOT AVAILABLE）。不带参数 = 本核批量，
	 * `all` = 双核并出合并结论。 */
	printk("[itest] shell ready: 'itest list' / 'itest run' / "
	       "'itest run all' / 'itest summary'\n");

	return 0;
}
SYS_INIT(itest_stage_init, APPLICATION, 99);
