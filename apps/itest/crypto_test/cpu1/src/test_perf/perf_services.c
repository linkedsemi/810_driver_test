/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * cpu1 perf services.
 *
 * The flash proxy server answers the secondary core's proxy client, and the
 * telemetry relay prints the secondary core's PERF lines on this console.
 * Both must be listening before the secondary core can dispatch a case, and
 * before the shell becomes usable, so they are started from an APPLICATION
 * init hook rather than from a suite setup.
 */
#include <zephyr/kernel.h>

extern int perf_proxy_server_init(void);
extern int perf_telemetry_init(void);

static int perf_services_init(void)
{
	(void)perf_proxy_server_init();
	(void)perf_telemetry_init();
	return 0;
}

SYS_INIT(perf_services_init, APPLICATION, 60);
