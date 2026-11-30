/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Early crypto-engine clock/reset enable for the itest cpu1 image.
 *
 * Why this exists
 * ---------------
 * Zephyr commit 35475a9 ("move peripheral clock setup into a weak hook")
 * removed the unconditional crypto-clock preparation from lsqsh soc.c and
 * replaced it with the weak soc_peripheral_clock_init_hook().  The old
 * ls_crypto_clock_prepare() helper was deleted (dacc25e/868df97).  Apps that
 * keep a second core using the crypto engines must provide a strong override
 * and enable SHA256/SHA512/AES/SM4 clocks on the security core (cpu1) before
 * cpu2 boots.
 *
 * CPU2 cannot reach SEC_SYSC_CPU under IOPMP, so the cpu2 mbedtls hardware
 * ALT (sha*_alt.c / sm4_alt.c) cannot turn the clocks on itself: it busy-waits
 * on the engine STATUS bit and hangs forever if the clock is off.  The itest
 * app had no override, and mbedtls_hw sets CONFIG_CRYPTO=n (no Zephyr crypto
 * driver init to toggle them), which is exactly the fresh-boot sha224_kat
 * hang.
 *
 * This is the same register-level sequence used by
 * projects/perf_test/common_perf/soc_clock_hook.c.  It lives in platform glue
 * (not a test package) so any cpu2 hardware test benefits and deleting a
 * package cannot silently remove the clock setup.
 */
#include <soc.h>

#include "ls_soc_clock.h"
#include "ls_soc_reset.h"
#include "platform.h"

void soc_peripheral_clock_init_hook(void)
{
	ls_clock_control_on_reset_line_toggle_once(CALC_SHA_CLOCK, CALC_SHA_RESET);
	ls_clock_control_on_reset_line_toggle_once(SHA512_CLOCK, SHA512_RESET);
	ls_clock_control_on_reset_line_toggle_once(CRYPT_CLOCK, CRYPT_RESET);
	ls_clock_control_on_reset_line_toggle_once(CALC_SM4_CLOCK, CALC_SM4_RESET);
	ls_clock_control_on_reset_line_toggle_once(TRNG_CLOCK, TRNG_RESET);
	ls_clock_control_on_reset_line_toggle_once(NIST_TRNG_CLOCK,
						   NIST_TRNG_RESET);
}
