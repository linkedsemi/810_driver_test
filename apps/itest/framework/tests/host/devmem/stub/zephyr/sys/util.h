/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的 sys/util.h 替身（只给 tests/host/devmem）。
 *
 * devmem_service.c 在这套回归里只碰“受控 RAM”：sys_read* / sys_write* 一律
 * 落到 devmem_parse_test.c 里的 ram[]，越界访问返回哨兵值而不是真去解引用。
 * 这样 `devmem <addr>` 的读写路径与 `devmem load` 的解析路径都能在不碰
 * 任何真实物理地址的前提下跑起来。
 */
#ifndef HOST_STUB_DEVMEM_SYS_UTIL_H_
#define HOST_STUB_DEVMEM_SYS_UTIL_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef BITS_PER_BYTE
#define BITS_PER_BYTE 8
#endif

#ifndef MIN
#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#endif

/* 真实 Zephyr 里来自 sys_io.h / arch 头；这里只需要类型本身。 */
typedef uintptr_t mem_addr_t;
typedef uintptr_t mm_reg_t;

/* 受控 RAM 后端（devmem_parse_test.c 实现）。 */
uint8_t host_devmem_ram_read8(uintptr_t addr);
uint16_t host_devmem_ram_read16(uintptr_t addr);
uint32_t host_devmem_ram_read32(uintptr_t addr);
void host_devmem_ram_write8(uint8_t value, uintptr_t addr);
void host_devmem_ram_write16(uint16_t value, uintptr_t addr);
void host_devmem_ram_write32(uint32_t value, uintptr_t addr);

static inline uint8_t sys_read8(mm_reg_t addr)
{
	return host_devmem_ram_read8(addr);
}

static inline uint16_t sys_read16(mm_reg_t addr)
{
	return host_devmem_ram_read16(addr);
}

static inline uint32_t sys_read32(mm_reg_t addr)
{
	return host_devmem_ram_read32(addr);
}

static inline void sys_write8(uint8_t value, mm_reg_t addr)
{
	host_devmem_ram_write8(value, addr);
}

static inline void sys_write16(uint16_t value, mm_reg_t addr)
{
	host_devmem_ram_write16(value, addr);
}

static inline void sys_write32(uint32_t value, mm_reg_t addr)
{
	host_devmem_ram_write32(value, addr);
}

#endif /* HOST_STUB_DEVMEM_SYS_UTIL_H_ */
