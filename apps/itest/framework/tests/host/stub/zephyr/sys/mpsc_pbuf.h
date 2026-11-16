/*
 * Copyright (c) 2021 Nordic Semiconductor ASA
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的 mpsc_pbuf 头（结构体字段、标志位、原型逐条取自
 * zephyr/include/zephyr/sys/mpsc_pbuf.h）。字段顺序必须与真头一致：
 * mpsc_pbuf_init() 用 offsetof(struct mpsc_pbuf_buffer, buf) 做清零边界，
 * 布局一错，主机上跑的就不再是固件那段逻辑了。
 *
 * 复制而不 include 的原因同 mpsc_packet.h：主机回归的 include 路径里没有
 * 整棵 zephyr/ 树。被编译的 .c 是仓库里那份真源码（zephyr/lib/os/mpsc_pbuf.c）。
 */
#ifndef ZEPHYR_INCLUDE_SYS_MPSC_PBUF_H_
#define ZEPHYR_INCLUDE_SYS_MPSC_PBUF_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/mpsc_packet.h>

/* 缓冲大小是 2 的幂时的优化。 */
#define MPSC_PBUF_SIZE_POW2 BIT(0)

/* 满时策略：置位 = 覆盖最旧（丢老数据）；不置位 = 分配返回 NULL（丢新的）。 */
#define MPSC_PBUF_MODE_OVERWRITE BIT(1)

/* 记录最大占用率。 */
#define MPSC_PBUF_MAX_UTILIZATION BIT(2)

/* 当前已满。 */
#define MPSC_PBUF_FULL BIT(3)

struct mpsc_pbuf_buffer;

typedef uint32_t (*mpsc_pbuf_get_wlen)(const union mpsc_pbuf_generic *packet);

typedef void (*mpsc_pbuf_notify_drop)(const struct mpsc_pbuf_buffer *buffer,
				      const union mpsc_pbuf_generic *packet);

struct mpsc_pbuf_buffer {
	uint32_t tmp_wr_idx;
	uint32_t wr_idx;
	uint32_t tmp_rd_idx;
	uint32_t rd_idx;
	uint32_t flags;
	struct k_spinlock lock;
	mpsc_pbuf_notify_drop notify_drop;
	mpsc_pbuf_get_wlen get_wlen;
	uint32_t *buf;
	uint32_t size;
	uint32_t max_usage;
	struct k_sem sem;
};

struct mpsc_pbuf_buffer_config {
	uint32_t *buf;
	uint32_t size;
	mpsc_pbuf_notify_drop notify_drop;
	mpsc_pbuf_get_wlen get_wlen;
	uint32_t flags;
};

void mpsc_pbuf_init(struct mpsc_pbuf_buffer *buffer,
		    const struct mpsc_pbuf_buffer_config *config);

union mpsc_pbuf_generic *mpsc_pbuf_alloc(struct mpsc_pbuf_buffer *buffer,
					 size_t wlen, k_timeout_t timeout);

void mpsc_pbuf_commit(struct mpsc_pbuf_buffer *buffer,
		      union mpsc_pbuf_generic *packet);

void mpsc_pbuf_put_word(struct mpsc_pbuf_buffer *buffer,
			const union mpsc_pbuf_generic word);

void mpsc_pbuf_put_word_ext(struct mpsc_pbuf_buffer *buffer,
			    const union mpsc_pbuf_generic word,
			    const void *data);

void mpsc_pbuf_put_data(struct mpsc_pbuf_buffer *buffer,
			const uint32_t *data, size_t wlen);

const union mpsc_pbuf_generic *mpsc_pbuf_claim(struct mpsc_pbuf_buffer *buffer);

void mpsc_pbuf_free(struct mpsc_pbuf_buffer *buffer,
		    const union mpsc_pbuf_generic *packet);

bool mpsc_pbuf_is_pending(struct mpsc_pbuf_buffer *buffer);

void mpsc_pbuf_get_utilization(struct mpsc_pbuf_buffer *buffer,
			       uint32_t *size, uint32_t *now);

int mpsc_pbuf_get_max_utilization(struct mpsc_pbuf_buffer *buffer,
				  uint32_t *max);

#endif /* ZEPHYR_INCLUDE_SYS_MPSC_PBUF_H_ */
