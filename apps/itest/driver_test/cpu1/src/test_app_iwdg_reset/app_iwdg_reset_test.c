/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * app_iwdg_reset —— 由 cpu1 驱动、核对 cpu2 的 app_iwdg 复位。
 *
 * 1) 发 ITEST_CTRL_HWRESET(APP_IWDG)：cpu2 装 1 s 看门狗后停喂，被
 *    APP_IWDT 复位 → 对请求**不应答**；
 * 2) 等对核重新 READY（复位后的新会话）；
 * 3) 发 ITEST_CTRL_RESET_INFO 取它这次启动的复位原因，
 *    必须是 APP_IWDT_HART_RESET。
 *
 * cpu2 的 HART 复位会清 SRAM，__noinit 自证跨不过去（KNOWN_ISSUES #150），
 * 所以判据放在 cpu1 侧；单核组，destructive、不进 run all。
 */
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include "itest_peer.h"
#include "itest_reset.h"
#include "soc_reset.h"

#define HWRESET_TIMEOUT_MS 5000
#define RECOVER_TIMEOUT_MS 15000
#define INFO_TIMEOUT_MS    5000

ZTEST_SUITE(app_iwdg_reset, NULL, NULL, NULL, NULL, NULL);

ZTEST(app_iwdg_reset, peer_hart_reset)
{
	uint32_t status = 0;
	uint32_t value = 0;
	int rc;

	/* 1) Ask the peer to reset itself.  It dies while handling the
	 * request, so an answer would mean the watchdog never expired. */
	rc = itest_peer_request_ex(ITEST_CTRL_HWRESET, ITEST_HWRESET_APP_IWDG,
				   HWRESET_TIMEOUT_MS, &status, &value);
	zassert_true(rc != 0,
		     "peer answered the HWRESET request (status=%u) -> the "
		     "watchdog did not reset it", (unsigned int)status);
	printk("[itest] peer did not answer HWRESET (rc=%d), as expected for a "
	       "hart reset\n", rc);

	/* 2) The hart must come back by itself. */
	rc = itest_peer_wait_ready(RECOVER_TIMEOUT_MS);
	zassert_ok(rc, "cpu2 did not come back after the app watchdog reset: %d",
		   rc);
	printk("[itest] cpu2 is back up\n");

	/* 3) Ask the fresh boot which reset it latched. */
	rc = itest_peer_request_ex(ITEST_CTRL_RESET_INFO, 0, INFO_TIMEOUT_MS,
				   &status, &value);
	zassert_equal(rc, 0, "RESET_INFO request failed: %d", rc);
	zassert_equal(status, 0, "RESET_INFO returned status %d",
		      (int)status);

	printk("[itest] cpu2 reset reason = %u (%s)\n", (unsigned int)value,
	       itest_reset_name(value));
	zassert_equal(value, (uint32_t)APP_IWDT_HART_RESET,
		      "expected APP_IWDT_HART_RESET(%d), got %u (%s)",
		      (int)APP_IWDT_HART_RESET, (unsigned int)value,
		      itest_reset_name(value));
}
