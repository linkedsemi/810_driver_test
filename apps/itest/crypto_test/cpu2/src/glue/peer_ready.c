/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * itest / crypto_test cpu2 —— 通用 peer 服务启动顺序。
 *
 * 顺序：
 *   1. APPLICATION 10  关掉主核装的 BL2 看门狗、读复位原因、起通用控制面
 *                      （ICTL 结构帧：MODE_SET / RESET_INFO / HWRESET /
 *                      IOPMP_PROBE / TARGET_STATS / START）与逐 case 结果面
 *                      （协议 v2：HELLO / START / RESULT / FINISH / ACK），并挂上
 *                      结果面的接收线程（它只被动应答，不会自己跑测试）。
 *                      本核不注册 itest / ztest Shell 命令：UART5 上的原生 Shell
 *                      只是调试口，套件只由这些结构帧派发。
 *   2. APPLICATION 99  报 READY（本 app 没有 I3C target 侧初始化需要等）。
 *
 * 本核**不会**在启动时跑任何普通测试：ztest 的默认入口被下面的 test_main
 * 暂停了，套件只在收到 cpu1 的 START_GROUP 时执行。
 *
 *
 * READY 只能在"本核所有服务都就绪"之后发：cpu1 见到 READY 就开始跑用例。
 */
#include <zephyr/kernel.h>

#include "port.h"
#include "itest_peer.h"
#include "itest_reset.h"
#include "itest_rsync.h"

extern int peer_control_init(void);

/* 本核是否已经报过 READY（I3C 侧与兜底路径都可能调，必须幂等）。 */
static bool ready_announced;

/* 把"本核服务就绪"这件事报给主核。可重入、幂等。 */
void itest_peer_bringup_ready(void)
{
	if (ready_announced) {
		return;
	}
	ready_announced = true;

	itest_peer_announce_ready();
	itest_peer_heartbeat_start();
	printk("[itest-cpu2] peer ready (%s)\n", ITEST_IMAGE_ID_STR);
}

/*
 * Overrides ztest's default entry.  Without it, ztest runs EVERY registered
 * suite once at boot — with no bus traffic that is 35 guaranteed failures, and
 * their tokens were relayed into the first user-visible run (they looked like a
 * replay of back_to_back_8x8 / big_256).  The dispatcher runs each suite on
 * demand instead, so this entry only parks.
 */
void test_main(void)
{
	k_sleep(K_FOREVER);
}

static int peer_ready_early(void)
{
	/* 头一件事：关掉 APP_IWDG。它不是本核开的，是主核在 dereset 本核之前用
	 * arot_app_wdt_hw_init() 装的 10 s 窗口（再 10 s 就是硬件复位，实测每 20 s
	 * 被复位一次），cpu2_app 里靠 arot_app_wdt_init() 的喂狗线程续命，本镜像
	 * 没有那一层。关掉之后 wdt 用例仍可自己 wdt_install_timeout + wdt_setup
	 * 把它开起来。 */
	itest_port_disable_bl2_wdt();

	/* Read the reset-reason latches before anything can reset this hart again;
	 * reading them clears the hardware latches, so it has to happen once, here.
	 * cpu1 asks for the value later over the control channel. */
	itest_reset_init();
	itest_reset_print("cpu2");

	/* 通用控制面：ICTL 结构帧（MODE_SET / RESET_INFO / HWRESET /
	 * IOPMP_PROBE / TARGET_STATS / START）都从这里进来。没有旧的 LIST
	 * 清单帧 —— 日志不再跨核，也没有任何 "LIST" 子命令。 */
	(void)peer_control_init();

	/* 逐 case 结果面：建一个只收帧、只应答的线程。它不改控制面的分发器
	 * （两者各自只注册一次 handler），也不在本核自己决定跑什么。 */
	(void)itest_rsync_init_secondary();

	return 0;
}
SYS_INIT(peer_ready_early, APPLICATION, 10);

/* 兜底：没有任何 I3C 侧初始化时，服务到这里就算齐了。 */
static int peer_ready_late(void)
{
	itest_peer_bringup_ready();
	return 0;
}
SYS_INIT(peer_ready_late, APPLICATION, 99);
