/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * spi 包公共定义（cpu1）：spi1 / spi2（linkedsemi,ls-spi）。
 * 2026-11-13 从 spi_spif_test.h 拆出（spif/spi3-4 已移到 cpu2）。
 */

#ifndef SPI_TEST_H_
#define SPI_TEST_H_

#include <zephyr/device.h>
#include <stdint.h>

/* spi_ls 被测实例数（spi1/spi2） */
#define SPI_INST_NUM 2

/* idx 0..1 → spi1/spi2；越界返回 NULL */
const struct device *spi_dev(int idx);

/* idx 0..1 → spiN 寄存器基址（reg_spi_t）；越界返回 0 */
uintptr_t spi_reg_base(int idx);

#endif /* SPI_TEST_H_ */
