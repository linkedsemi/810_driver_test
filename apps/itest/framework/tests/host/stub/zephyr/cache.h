/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的最小 cache 替身（只给 tests/host/latch）。
 *
 * core/itest_peer.c 的共享握手块按“写后 flush、读前 invalidate”编码，那是
 * 板上双核 + D-cache 的需要。主机内存本来就一致，所以两个屏障都是空操作 ——
 * 但符号必须存在，否则真代码编不过。
 */
#ifndef HOST_STUB_ZEPHYR_CACHE_H_
#define HOST_STUB_ZEPHYR_CACHE_H_

#include <stddef.h>

static inline int sys_cache_data_flush_range(void *addr, size_t size)
{
	(void)addr;
	(void)size;
	return 0;
}

static inline int sys_cache_data_invd_range(void *addr, size_t size)
{
	(void)addr;
	(void)size;
	return 0;
}

#endif /* HOST_STUB_ZEPHYR_CACHE_H_ */
