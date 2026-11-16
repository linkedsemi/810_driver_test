/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 810 cpu2（次核）端口：只提供能力块 —— 启动与等待都是主核的责任。
 * peer_shm_addr 与 ctrl_channel_index 必须与 cpu1 逐字相同，错一个数
 * 握手块就落在两块不同的内存上（表现为 wait_peer_ready 超时）。
 */
#include <zephyr/kernel.h>
#include <errno.h>

#include "port.h"

int itest_port_boot_peer(void)
{
	return -ENOTSUP;
}

int itest_port_wait_peer_ready(uint32_t timeout_ms)
{
	ARG_UNUSED(timeout_ms);
	return -ENOTSUP;
}

void itest_port_disable_bl2_wdt(void)
{
}

#ifndef ITEST_CTRL_CHANNEL_INDEX
#define ITEST_CTRL_CHANNEL_INDEX 9
#endif

static const struct itest_port_caps lsqsh_cpu2_caps = {
	.cpu1_xip_base = 0,
	.cpu1_image_max = 0,
	.cpu2_slot = 0,
	.cpu2_slot_is_offset = false,
	.peer_image_format = ITEST_PEER_IMAGE_RAW,
	.peer_shm_addr = 0x100BE000u,
	.ctrl_channel_index = ITEST_CTRL_CHANNEL_INDEX,
	.has_i3c_pins = false,
	.has_emmc = false,
	.spif_usable = false,
	.qspi2_vendor = "cpu2",
};

const struct itest_port_caps *itest_port_get_caps(void)
{
	return &lsqsh_cpu2_caps;
}
