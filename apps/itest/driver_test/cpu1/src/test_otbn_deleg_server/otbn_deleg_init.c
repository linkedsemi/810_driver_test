/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * OTBN delegation SERVER bring-up for the itest cpu1 image.
 *
 * The standalone project did this from test_main() before zt_init/zt_run_all.
 * Under itest the ztest entry point belongs to the framework (ZTEST_SHELL), so
 * the delegation channel is registered from an APPLICATION hook that runs
 * before the shell can dispatch any suite.
 */
#include <zephyr/kernel.h>

#include "ls_otbn_delegation.h"

#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_ECDSA_SLOT_MBOX)
#include "mbedtls/ecp.h"
#include "mbedtls_otbn_ecdsa_slot_mbox.h"
#include "otbn_delegation_slot_vectors.h"
#endif

static int otbn_deleg_server_boot(void)
{
#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_SERVER)
	/* Registers the otbn_crypto mbox callback and starts the delegation
	 * thread that answers cpu2's proxied ECC requests. */
	ls_otbn_delegation_server_init();
#endif

#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_ECDSA_SLOT_MBOX) && \
	defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_SERVER)
	/*
	 * Private-key slot suite (otbn_slot): publish slots 0..3 before ztest
	 * starts, so the client's first request (which may race this boot) finds
	 * them. The key buffers are static const in otbn_delegation_slot_vectors.h
	 * and therefore outlive the test run. Ported from the standalone project's
	 * test_main(); same slot ids / curves as case_slot.
	 */
	{
		int rc0 = ls_otbn_ecdsa_key_slot_register(0, MBEDTLS_ECP_DP_SECP256R1,
							  otbn_slot_key_le);
		int rc1 = ls_otbn_ecdsa_key_slot_register(1, MBEDTLS_ECP_DP_SECP384R1,
							  p384_key_le);
		int rc2 = ls_otbn_ecdsa_key_slot_register(2, MBEDTLS_ECP_DP_SM2,
							  sm2_key_le);
		int rc3 = ls_otbn_ecdsa_key_slot_register(3, MBEDTLS_ECP_DP_SECP256R1,
							  p256b_key_le);

		printk("[CPU1 OTBN_SLOT TGT] slots 0..3 register rc=%d,%d,%d,%d\n",
		       rc0, rc1, rc2, rc3);
	}
#endif
	return 0;
}

SYS_INIT(otbn_deleg_server_boot, APPLICATION, 10);
