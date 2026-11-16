/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Boot reset reason, latched once per boot.
 *
 * Why a wrapper: `reset_reason_init()` (soc/linkedsemi/lsqsh/soc_reset_reason.c)
 * is DESTRUCTIVE -- it clears the hardware source latches after reading them,
 * so a second call only ever reports NO_RESET_REASON.  It also has to run
 * before anything can reset this hart again.  This module owns the single call
 * and caches the answer, so the shell, the summary and the cross-reset test
 * state machines can all ask for the reason later in the boot.
 *
 * Which sources are visible depends on the DTS, not on a runtime check:
 *   cpu1 image -> &cpu1 is okay      -> SEC_PMU / SEC_PER (sec iwdg, sys iwdg)
 *   cpu2 image -> &cpu1 is disabled  -> SYSC_APP_PER       (app iwdg)
 * See lsqsh_evb_cpu{1,2}.dts.
 */
#ifndef ITEST_RESET_H
#define ITEST_RESET_H

#include <stdbool.h>
#include <stdint.h>

/* Reason values: enum reset_reason in soc_reset.h. Redeclared as plain
 * numbers here so consumers do not have to pull the SoC header. */
#define ITEST_RST_NONE              0u
#define ITEST_RST_SYS_IWDT_FULL     4u
#define ITEST_RST_SEC_IWDT_HART     6u
#define ITEST_RST_SEC_WWDT_HART     7u
#define ITEST_RST_APP_IWDT_HART     9u
#define ITEST_RST_APP_WWDT_HART     10u

/* Read the hardware latches and cache the result. Idempotent; the second and
 * later calls are no-ops (the latches are already gone by then).
 *
 * Call this from the earliest application hook of each core. Everything else
 * in this header is safe to call afterwards. */
void itest_reset_init(void);

/* Cached reason. ITEST_RST_NONE when itest_reset_init() has not run yet. */
uint32_t itest_reset_reason(void);

/* True once itest_reset_init() has read the latches in this boot. */
bool itest_reset_valid(void);

/* Stable short name, never NULL. */
const char *itest_reset_name(uint32_t reason);

/* True for the five watchdog sources: SYS_IWDT_FULL_RESET,
 * SEC_IWDT_HART_RESET, SEC_WWDT_HART_RESET, APP_IWDT_HART_RESET,
 * APP_WWDT_HART_RESET. */
bool itest_reset_is_watchdog(uint32_t reason);

/* One line on the local console:
 *   [itest] cpu1 boot: reset_reason=6 (SEC_IWDT_HART_RESET, watchdog)
 * Prints regardless of the cached state, using whatever was latched. */
void itest_reset_print(const char *core);

#endif /* ITEST_RESET_H */
