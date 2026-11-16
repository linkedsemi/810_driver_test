/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的 sys/byteorder.h 替身（只给 tests/host/devmem）。
 *
 * 主机（x86-64）与目标（RISC-V）都是小端，所以 sys_le{16,32}_to_cpu 是
 * 恒等；BSWAP_* 是真交换 —— `devmem load` 在收到 ctrl-x ctrl-q 之后正是
 * 用它们把“大端书写的字符流”翻成主机的字序，回归把它一起钉住。
 */
#ifndef HOST_STUB_DEVMEM_SYS_BYTEORDER_H_
#define HOST_STUB_DEVMEM_SYS_BYTEORDER_H_

#include <stdint.h>

#define sys_le16_to_cpu(value) (value)
#define sys_le32_to_cpu(value) (value)
#define sys_cpu_to_le16(value) (value)
#define sys_cpu_to_le32(value) (value)

#define BSWAP_16(value)                                                            \
	((uint16_t)((((uint16_t)(value) & 0x00ffU) << 8) |                         \
		    (((uint16_t)(value) & 0xff00U) >> 8)))

#define BSWAP_24(value)                                                            \
	((uint32_t)((((uint32_t)(value) & 0x0000ffU) << 16) |                      \
		    (((uint32_t)(value) & 0x00ff00U)) |                            \
		    (((uint32_t)(value) & 0xff0000U) >> 16)))

#define BSWAP_32(value)                                                            \
	((uint32_t)((((uint32_t)(value) & 0x000000ffU) << 24) |                    \
		    (((uint32_t)(value) & 0x0000ff00U) << 8) |                     \
		    (((uint32_t)(value) & 0x00ff0000U) >> 8) |                     \
		    (((uint32_t)(value) & 0xff000000U) >> 24)))

#endif /* HOST_STUB_DEVMEM_SYS_BYTEORDER_H_ */
