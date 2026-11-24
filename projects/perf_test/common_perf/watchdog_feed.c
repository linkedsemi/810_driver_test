/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Feed the SEC_IWDG that bootram leaves running before Zephyr starts.
 *
 * The boot log shows "SEC_IWDG Open, time : 32": a 32 s hardware watchdog is
 * already enabled when the application begins.  CONFIG_WDT_DISABLE_AT_BOOT
 * is also set, but a long perf run (OTBN RSA, XIP flash sweeps) must not rely
 * on that alone.  Feeding from a k_timer expiry callback runs in interrupt
 * context, so it keeps working while a cooperative ztest thread is inside a
 * long bignum loop.  wdt_feed() is spinlock based and ignores the channel.
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/watchdog.h>

#if defined(CONFIG_WATCHDOG) && DT_NODE_EXISTS(DT_NODELABEL(sec_iwdg))

static const struct device *const wdt_dev =
	DEVICE_DT_GET(DT_NODELABEL(sec_iwdg));
static struct k_timer wdt_feed_timer;

static void wdt_feed_cb(struct k_timer *timer)
{
	ARG_UNUSED(timer);
	(void)wdt_feed(wdt_dev, 0);
}

static int wdt_feed_start(void)
{
	if (!device_is_ready(wdt_dev)) {
		return 0;
	}

	k_timer_init(&wdt_feed_timer, wdt_feed_cb, NULL);
	k_timer_start(&wdt_feed_timer, K_MSEC(1000), K_MSEC(1000));
	return 0;
}

SYS_INIT(wdt_feed_start, APPLICATION, 0);

#endif /* CONFIG_WDT && sec_iwdg */
