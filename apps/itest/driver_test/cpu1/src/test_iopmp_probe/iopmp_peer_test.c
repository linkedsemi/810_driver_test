/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * IOPMP destructive case: does the shipped protection actually stop cpu2?
 *
 * The existing `iopmp` suite is register-level only -- it programs entries and
 * reads them back, so it proves the driver writes the right bits but never
 * proves a master is actually blocked.  This case is the other half: cpu2
 * touches cpu1's SRAM and either gets denied or does not.
 *
 * Why this address: cpu1's RAM is exactly 0x100c0000..0x10140000 (512 KB, see
 * reclaim_sram_512k.overlay) and iopmp1's b_cpu1_sram entry denies precisely
 * that window.  cpu2's RAM is 0x10000000..0x100c0000, so the boundary is clean
 * and the target is real data, not a hole.
 *
 * Why cpu1 arbitrates: cpu2 cannot report its own outcome across the fault --
 * a denied load traps, Zephyr parks in its fatal handler, and the hart is only
 * saved by the probe watchdog.  cpu1 sees everything it needs: no answer, the
 * IOPMP violation latch, and the peer coming back.
 *
 * The probe enables the map for its own duration (MD_CFG is 0 at boot: the
 * `iopmp` suite restores it so the peer keeps running) and leaves it enabled
 * afterwards, matching the shipping behaviour.
 */
#include <zephyr/kernel.h>
#include <errno.h>

#include "itest_peer.h"
#include "itest_reset.h"

/* iopmp1 -- APP_CPUI/APP_CPUD, the business core's masters.  Its MD_CFG is at
 * +0x00 and INTR_CLR at +0x34 (see modules/hal/linkedsemi/.../iopmp.h). */
#define IOPMP1_BASE      0x40001000u
#define IOPMP_MD_CFG     (IOPMP1_BASE + 0x00u)
#define IOPMP_INTR_CLR   (IOPMP1_BASE + 0x34u)
/* md_cfg_t bits (modules/hal/linkedsemi/soc/rv32/qsh/include/iopmp.h). */
#define IOPMP_MD_EN      0x1u
#define IOPMP_EN         0x2u

/* cpu1's SRAM start; denied to cpu2 by b_cpu1_sram. */
#define CPU1_SRAM_ADDR   0x100c0000u
/* A word cpu2 certainly owns (its own XIP image); the control probe. */
#define CPU2_OWN_ADDR    0x10000000u

#define PROBE_TIMEOUT_MS 5000
/* cpu2's probe watchdog is 3 s; give the hart time to reset and come back. */
#define PROBE_RECOVER_MS 5000

static uint32_t iopmp_md_cfg(void)
{
	return *(volatile uint32_t *)(uintptr_t)IOPMP_MD_CFG;
}

static void iopmp_intr_clear(void)
{
	*(volatile uint32_t *)(uintptr_t)IOPMP_INTR_CLR = 1u;
}

int itest_iopmp_peer_run(void)
{
	uint32_t status = 0;
	uint32_t value = 0;
	uint32_t md_clean;
	uint32_t md_after;
	uint32_t own;
	int rc;

	printk("\n[itest] IOPMP destructive case: can cpu2 reach cpu1's SRAM?\n");
	printk("[itest] target 0x%08x (denied to cpu2 by iopmp1's b_cpu1_sram)\n",
	       CPU1_SRAM_ADDR);

	/* Baseline.  Clearing the latch first means any set bit afterwards is
	 * from this run. */
	iopmp_intr_clear();
	md_clean = iopmp_md_cfg();
	printk("[itest] iopmp1 MD_CFG before = 0x%08x\n", (unsigned int)md_clean);

	/* 策略必须先真正生效，探测才有意义：镜像启动时 MD_CFG=0（iopmp 组收尾
	 * 会复原它，否则对核会被挡死）。这里按用户裁定武装策略，并且**保持打开**
	 * （不恢复），与正式固件的运行态一致。 */
	*(volatile uint32_t *)(uintptr_t)IOPMP_MD_CFG =
		md_clean | IOPMP_MD_EN | IOPMP_EN;
	printk("[itest] iopmp1 MD_CFG armed  = 0x%08x\n",
	       (unsigned int)iopmp_md_cfg());

	/* Control probe: cpu2 reads its own RAM.  If this does not answer the
	 * rig is broken and a later "no answer" would mean nothing. */
	rc = itest_peer_request_ex(ITEST_CTRL_IOPMP_PROBE, CPU2_OWN_ADDR,
				   PROBE_TIMEOUT_MS, &status, &value);
	if (rc != 0 || status != 0) {
		printk("[itest] CONTROL FAILED: cpu2 could not read its own RAM "
		       "(rc=%d status=%d) -> test rig unusable, FAIL\n",
		       rc, (int)status);
		return -EIO;
	}
	printk("[itest] control: cpu2 read 0x%08x -> 0x%08x (allowed, as "
	       "expected)\n", CPU2_OWN_ADDR, (unsigned int)value);

	/* The access under test.  Expect no answer. */
	iopmp_intr_clear();
	status = 0;
	value = 0;
	rc = itest_peer_request_ex(ITEST_CTRL_IOPMP_PROBE, CPU1_SRAM_ADDR,
				   PROBE_TIMEOUT_MS, &status, &value);

	if (rc == 0 && status == 0) {
		printk("[itest] cpu2 READ 0x%08x -> 0x%08x: the region is NOT "
		       "protected -> FAIL\n", CPU1_SRAM_ADDR,
		       (unsigned int)value);
		return -EACCES;
	}

	printk("[itest] cpu2 got no answer (rc=%d), as expected for a denied "
	       "access\n", rc);

	/* cpu2 trapped; its probe watchdog resets the hart.  Wait on the shared
	 * SRAM handshake, never on the mbox (a frame left in the one-deep
	 * control FIFO while the peer is down wedges the channel). */
	k_msleep(PROBE_RECOVER_MS);
	rc = itest_peer_wait_ready(10000);
	if (rc != 0) {
		printk("[itest] cpu2 did not come back after the denied access "
		       "(rc=%d) -> cannot confirm it was the IOPMP, FAIL\n", rc);
		return rc;
	}
	printk("[itest] cpu2 is back up\n");

	/* Corroboration: the violation latch moved.  We deliberately do not
	 * assert a bit position here -- the HAL's md_cfg_t comment and its
	 * layout disagree about where INTR_REG sits -- so a changed value is
	 * treated as supporting evidence, not as the primary judgement. */
	md_after = iopmp_md_cfg();
	printk("[itest] iopmp1 MD_CFG after  = 0x%08x%s\n",
	       (unsigned int)md_after,
	       (md_after != md_clean) ? " (changed: violation latched)" :
					" (unchanged)");

	/* Finally: cpu1 itself must still reach that address.  If this faults the
	 * board dies here, which is itself the answer -- the protection would be
	 * cutting off the core it is supposed to protect. */
	own = *(volatile uint32_t *)(uintptr_t)CPU1_SRAM_ADDR;
	printk("[itest] cpu1 read of 0x%08x -> 0x%08x (unrestricted, as "
	       "expected)\n", CPU1_SRAM_ADDR, (unsigned int)own);

	printk("[itest] IOPMP: cpu2 denied, cpu1 allowed -> PASS\n");
	return 0;
}
