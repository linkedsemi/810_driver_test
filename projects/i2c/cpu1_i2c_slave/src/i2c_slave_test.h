/*
 * Copyright (c) 2026 LinkedSemi
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef I2C_SLAVE_TEST_H
#define I2C_SLAVE_TEST_H

#include <zephyr/device.h>
#include <stdint.h>

extern const struct device *slave_i2c_dev;
extern uint8_t tgt_tx_buf[256];

/* 注册 i2c6 target 回调并初始化记账槽位（test_main 里调用一次）。 */
void target_test_init(void);

/* 启动 dispatcher 线程并永不返回（test_main 末行调用，§4.1）。 */
void target_dispatcher_run(void);

#endif /* I2C_SLAVE_TEST_H */
