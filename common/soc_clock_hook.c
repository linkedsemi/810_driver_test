/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Early crypto/TRNG engine clock+reset enable for 810_driver_test projects.
 *
 * zephyr-4.0 moved the unconditional crypto-clock preparation out of
 * lsqsh soc.c into the weak soc_peripheral_clock_init_hook().  Without a
 * strong override, mbedtls hardware-ALT users busy-wait forever on the
 * engine STATUS bit (AES/SHA/SM4 clock off), and the TRNG engines return
 * invalid data.  Register-level toggles are used here so this works before
 * clock_control/reset drivers are up and is independent of CONFIG_*_CLOCK_RESET.
 *
 * Same sequence as projects/perf_test/common_perf/soc_clock_hook.c and the
 * itest platform glue.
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
