/*
 * Copyright (c) 2021 Nordic Semiconductor ASA
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的 mpsc 包头（逐行取自 zephyr/include/zephyr/sys/mpsc_packet.h）。
 * 这个头只定义第 4 个字段的位域布局，不依赖内核，可以原样搬到主机上；
 * 之所以复制而不是 include，是因为主机回归的 include 路径里没有 zephyr/ 树。
 */
#ifndef ZEPHYR_INCLUDE_SYS_MPSC_PACKET_H_
#define ZEPHYR_INCLUDE_SYS_MPSC_PACKET_H_

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/** @brief Number of bits in the first word which are used by the buffer. */
#define MPSC_PBUF_HDR_BITS 2

/** @brief Header that must be added to the first word in each packet. */
#define MPSC_PBUF_HDR                                                          \
        uint32_t valid : 1;                                                    \
        uint32_t busy : 1

/** @brief Generic packet header. */
struct mpsc_pbuf_hdr {
        MPSC_PBUF_HDR;
        uint32_t data : 32 - MPSC_PBUF_HDR_BITS;
};

/** @brief Skip packet used internally by the packet buffer. */
struct mpsc_pbuf_skip {
        MPSC_PBUF_HDR;
        uint32_t len : 32 - MPSC_PBUF_HDR_BITS;
};

/** @brief Generic packet header. */
union mpsc_pbuf_generic {
        struct mpsc_pbuf_hdr hdr;
        struct mpsc_pbuf_skip skip;
        uint32_t raw;
};

#endif /* ZEPHYR_INCLUDE_SYS_MPSC_PACKET_H_ */
