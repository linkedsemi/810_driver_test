/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * itest_all / cpu2 — mbox echo for cpu1's perf_mbox suite.
 *
 * cpu1 sends 64-byte frames on perf_ch5 and expects each one back on
 * perf_ch6 (the perf_test contract).  This used to come from perf_test's cpu2
 * main.c; that file also owns an entry point and the OTBN half, so the
 * integrated driver image carries this small echo instead, and crypto's echo
 * lives in the itest_crypto set.
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/mbox.h>
#include <string.h>

#define ECHO_FRAME_SIZE 64

static const struct mbox_dt_spec echo_rx = MBOX_DT_SPEC_GET(DT_NODELABEL(perf_ch5), mbox);
static const struct mbox_dt_spec echo_tx = MBOX_DT_SPEC_GET(DT_NODELABEL(perf_ch6), mbox);

K_MSGQ_DEFINE(echo_q, ECHO_FRAME_SIZE, 16, 4);

static void echo_rx_cb(const struct device *dev, mbox_channel_id_t channel,
		       void *user_data, struct mbox_msg *msg)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(channel);
	ARG_UNUSED(user_data);

	if (msg == NULL || msg->data == NULL || msg->size < ECHO_FRAME_SIZE) {
		return;
	}
	(void)k_msgq_put(&echo_q, msg->data, K_NO_WAIT);
}

static void echo_thread(void *a, void *b, void *c)
{
	uint8_t frame[ECHO_FRAME_SIZE];

	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	for (;;) {
		struct mbox_msg out = {
			.data = frame,
			.size = sizeof(frame),
		};

		if (k_msgq_get(&echo_q, frame, K_FOREVER) != 0) {
			continue;
		}

		for (int retry = 0; retry < 10; retry++) {
			if (mbox_send_dt(&echo_tx, &out) == 0) {
				break;
			}
			k_msleep(1);
		}
	}
}

static K_THREAD_STACK_DEFINE(echo_stack, 1024);
static struct k_thread echo_td;

int echo_peer_start(void)
{
	int ret;

	if (!device_is_ready(echo_rx.dev) || !device_is_ready(echo_tx.dev)) {
		return -ENODEV;
	}

	ret = mbox_register_callback(echo_rx.dev, echo_rx.channel_id, echo_rx_cb, NULL);
	if (ret != 0) {
		return ret;
	}
	(void)mbox_set_enabled(echo_rx.dev, echo_rx.channel_id, 1);

	k_thread_create(&echo_td, echo_stack, K_THREAD_STACK_SIZEOF(echo_stack),
			echo_thread, NULL, NULL, NULL, K_PRIO_PREEMPT(7), 0, K_NO_WAIT);
	k_thread_name_set(&echo_td, "echo_peer");
	return 0;
}
