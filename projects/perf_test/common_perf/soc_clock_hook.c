/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Early engine-clock enable for perf_test.
 *
 * The SoC provides a weak soc_peripheral_clock_init_hook() called before
 * POST_KERNEL init (soc.c), when clock_control/reset drivers are not up yet.
 * Both perf cores need the crypto engines clocked unconditionally: the
 * hardware matrix on cpu1 and the peer on cpu2.  Using the register-level
 * toggle keeps this independent of CONFIG_*_CLOCK_RESET and of driver init
 * order.  OTBN is left to its own driver, matching the sample hook.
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
