/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 810（lsqsh_evb，2os：cpu1 XIP + cpu2 RAM）的端口实现。
 *
 * 值全部来自已上板验证的旧套件（integrated/port/port_lsqsh_evb.c）：
 *   cpu1 XIP 入口  0x08010100（0x08000000 起始，头部 0x10100 字节）
 *   cpu2 镜像      0x08100000（boot_cpu2 按绝对地址搬：flash → 0x10000000）
 *   共享握手区     0x100BE000（两核 sram 末尾的保留 4 KB shmem 窗）
 *   控制面通道     9（板级 mbox 子节点占 0..4，本镜像 rlog=5、perf=6/7/8、mode=9，
 *                  32 字节帧；两核必须同值，错位是静默串道）
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <errno.h>

#include "port.h"
#include "itest_peer.h"

/* zephyr/soc/linkedsemi/lsqsh/soc.c */
extern int boot_cpu2(const struct device *flash_dev, uint32_t cpu2_boot_addr);

#if defined(CONFIG_CPU2_BOOT_ADDR)
int itest_port_boot_peer(void)
{
	const struct device *flash_dev =
		DEVICE_DT_GET(DT_CHOSEN(zephyr_flash_controller));

	return boot_cpu2(flash_dev, CONFIG_CPU2_BOOT_ADDR);
}
#else
int itest_port_boot_peer(void)
{
	return -ENOTSUP;
}
#endif

int itest_port_wait_peer_ready(uint32_t timeout_ms)
{
	return itest_peer_wait_ready(timeout_ms);
}

void itest_port_disable_bl2_wdt(void)
{
	/* EVB 的 bootrom 没有长 BL2 SEC_IWDG；有这类平台的移植在这里关掉。 */
}

#ifndef ITEST_CTRL_CHANNEL_INDEX
#define ITEST_CTRL_CHANNEL_INDEX 9
#endif

static const struct itest_port_caps lsqsh_caps = {
	.cpu1_xip_base = 0x08010100u,
	/* a_sec_image 分区 384 KB（板级 a_sec_image_partition）。 */
	.cpu1_image_max = 384u * 1024u,
	.cpu2_slot = 0x08100000u,
	.cpu2_slot_is_offset = false,
	.peer_image_format = ITEST_PEER_IMAGE_RAW,
	.peer_shm_addr = 0x100BE000u,
	.ctrl_channel_index = ITEST_CTRL_CHANNEL_INDEX,
	.has_i3c_pins = true,
	.has_emmc = true,
	.spif_usable = true,
	.qspi2_vendor = "EVB on-board NOR",
};

const struct itest_port_caps *itest_port_get_caps(void)
{
	return &lsqsh_caps;
}
