/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的最小 mbox 替身（只给 tests/host/latch）。
 *
 * 与板上同参：注册接收回调、按通道发 32 字节消息。实现在 latch_rt.c，
 * 收发的另一端是 fixture 里那个“对核”——它按协议回 MODE_ACK / START_ACK，
 * 于是 core/itest_peer.c 的请求/应答筒整段是真代码。
 */
#ifndef HOST_STUB_ZEPHYR_DRIVERS_MBOX_H_
#define HOST_STUB_ZEPHYR_DRIVERS_MBOX_H_

#include <stddef.h>
#include <stdint.h>

#include <zephyr/device.h>

typedef uint32_t mbox_channel_id_t;

struct mbox_msg {
	const void *data;
	size_t size;
};

typedef void (*mbox_callback_t)(const struct device *dev,
				mbox_channel_id_t channel, void *user_data,
				struct mbox_msg *data);

int mbox_register_callback(const struct device *dev, mbox_channel_id_t channel,
			   mbox_callback_t cb, void *user_data);
int mbox_send(const struct device *dev, mbox_channel_id_t channel,
	      const struct mbox_msg *msg);

#endif /* HOST_STUB_ZEPHYR_DRIVERS_MBOX_H_ */
