/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Integrated test port layer.
 *
 * This is the only file a customer platform needs to adapt. The core never
 * assumes a raw image, an absolute address, or a particular boot chain.
 *
 * Call order (demo firmware, where ztest owns main()):
 *   SYS_INIT(prio 0)   itest_port_disable_bl2_wdt()
 *   SYS_INIT(prio 99)  itest_port_boot_peer()
 *                      itest_port_wait_peer_ready(5000)
 *   shell available    itest list / itest run ...
 *
 * A customer that owns main() calls the same hooks at the start of main.
 */
#ifndef ITEST_PORT_H
#define ITEST_PORT_H

#include <stdbool.h>
#include <stdint.h>

#include <itest_peer.h>

enum itest_peer_image_format {
	ITEST_PEER_IMAGE_RAW = 0,
	ITEST_PEER_IMAGE_FIP_SIGNED = 1,
};

struct itest_port_caps {
	/* Absolute XIP base of the cpu1 image. */
	uint32_t cpu1_xip_base;

	/* Hard upper bound for the cpu1 XIP image, in bytes. This is an
	 * explicit platform value, not derived from cpu2_slot.
	 */
	uint32_t cpu1_image_max;

	/* cpu2 image location. When cpu2_slot_is_offset is true this is a
	 * physical flash offset (BL2 packaging convention); otherwise it is an
	 * absolute address understood by the platform boot code.
	 */
	uint32_t cpu2_slot;
	bool cpu2_slot_is_offset;

	enum itest_peer_image_format peer_image_format;

	/* Shared-SRAM address of struct itest_peer_shm. */
	uint32_t peer_shm_addr;

	/* Ordinal of the dedicated 32-byte mbox control consumer. */
	uint8_t ctrl_channel_index;

	bool has_i3c_pins;
	bool has_emmc;
	bool spif_usable;

	/* Informational, for itest info. */
	const char *qspi2_vendor;
};

/*
 * Boot the peer core.
 * Returns 0 on success, negative errno on failure. The error is propagated to
 * the harness (FAIL_TOKEN) instead of being swallowed.
 */
int itest_port_boot_peer(void);

/*
 * Wait until the peer reports READY with a live heartbeat.
 * Returns 0 on success, -ETIMEDOUT on timeout, other negative errno on error.
 * A timeout must not panic: the core marks the peer unavailable and continues
 * in single-core mode (needs_peer groups report SKIP(peer)).
 */
int itest_port_wait_peer_ready(uint32_t timeout_ms);

/*
 * Disable the BL2 watchdog as early as possible. Some platforms have a ~32 s
 * BL2 SEC_IWDG that a full integrated run would exceed. No-op on EVB.
 */
void itest_port_disable_bl2_wdt(void);

/*
 * 板级初始化：在 shell 可用之前、各驱动 SYS_INIT 之后（APPLICATION, 50）。
 * 板上独有的东西只放这里——片上 i2c target、性能遥测接收端、额外看门狗……
 * core（framework/core 下的 .c）不认识任何具体板级节点。
 *
 * 默认实现是空函数（itest_stage.c 里的 __weak），新板不写也能编过。
 */
void itest_port_init_stage(void);

/* Platform capabilities and budgets. Must never return NULL. */
const struct itest_port_caps *itest_port_get_caps(void);

#endif /* ITEST_PORT_H */
