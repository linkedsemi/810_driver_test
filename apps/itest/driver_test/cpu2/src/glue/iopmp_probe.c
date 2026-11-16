/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * IOPMP probe for the business core.
 *
 * cpu1 owns the IOPMP instances; this core is the *subject* of iopmp1's
 * APP_CPUD/APP_CPUI entries, which deny the whole cpu1 SRAM window
 * (0x100c0000 + 512 KB -- exactly cpu1's RAM, see reclaim_sram_512k.overlay).
 * The test can only be done from here: somebody has to actually touch the
 * protected address.
 *
 * Two outcomes, and both are informative:
 *   - the read succeeds -> the region is NOT protected (that is the failure
 *     this case exists to catch), and we answer with the value;
 *   - the read is denied -> the hart takes a load-access fault, Zephyr parks
 *     in its fatal handler and never answers.  To make that recoverable we arm
 *     the app watchdog with a short timeout *before* touching the address, so
 *     the stalled hart resets itself and cpu1 can see it come back.
 *
 * Nothing here changes the protection map: the probe uses whatever the
 * shipped table already denies.
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/watchdog.h>
#include <errno.h>

#include "itest_peer.h"

/* Long enough that the probe itself always happens first, short enough that
 * cpu1's "wait for the peer to come back" window stays small. */
#define PROBE_WDT_MS 3000

static const struct device *const probe_wdt = DEVICE_DT_GET(DT_NODELABEL(app_iwdg));

/* Arm-and-keep-running: install + setup, then simply stop feeding.  Unlike the
 * destructive reset state machine this does not park the caller. */
static int probe_arm_watchdog(void)
{
	struct wdt_timeout_cfg cfg = {
		.flags = WDT_FLAG_RESET_CPU_CORE,
		.window.min = 0,
		.window.max = PROBE_WDT_MS,
	};
	int ch;

	if (!device_is_ready(probe_wdt)) {
		return -ENODEV;
	}

	/* A previous probe may have left one installed; that is fine, the driver
	 * rejects a second install with -EBUSY and the running one is what we
	 * want anyway. */
	ch = wdt_install_timeout(probe_wdt, &cfg);
	if (ch < 0 && ch != -EBUSY) {
		return ch;
	}

	return wdt_setup(probe_wdt, 0);
}

int itest_iopmp_probe_handle(const struct itest_ctrl_msg *msg,
			     struct itest_ctrl_msg *ack)
{
	uintptr_t addr = (uintptr_t)msg->arg0;
	uint32_t value;
	int rc;

	printk("[itest-cpu2] iopmp probe: arming %d ms watchdog, then reading "
	       "0x%08x\n", PROBE_WDT_MS, (unsigned int)addr);

	rc = probe_arm_watchdog();
	if (rc != 0) {
		printk("[itest-cpu2] iopmp probe: cannot arm watchdog (%d), "
		       "refusing to touch the address\n", rc);
		ack->status = (uint32_t)rc;
		return rc;
	}

	/* The access under test.  If the IOPMP denies it the hart traps here and
	 * control never returns; the watchdog ends the boot shortly after. */
	value = *(volatile uint32_t *)addr;

	/* Allowed after all: disarm the probe watchdog so this boot continues
	 * normally (the control probe in cpu1's flow relies on that). */
	(void)wdt_disable(probe_wdt);

	printk("[itest-cpu2] iopmp probe: read 0x%08x -> 0x%08x (NOT protected)\n",
	       (unsigned int)addr, (unsigned int)value);

	ack->status = 0;
	ack->arg0 = value;
	return 0;
}
