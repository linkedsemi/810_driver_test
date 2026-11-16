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

static int otbn_deleg_server_boot(void)
{
#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_SERVER)
	/* Registers the otbn_crypto mbox callback and starts the delegation
	 * thread that answers cpu2's proxied ECC requests. */
	ls_otbn_delegation_server_init();
#endif
	return 0;
}

SYS_INIT(otbn_deleg_server_boot, APPLICATION, 10);
