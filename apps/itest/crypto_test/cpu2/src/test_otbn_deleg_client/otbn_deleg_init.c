/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * OTBN delegation CLIENT bring-up for the itest cpu2 image.
 *
 * 2026-11-13（并入 crypto_test 后）：框架胶水（cpu2/src/glue/peer_ready.c）
 * 已经负责停泊 ztest、初始化结果面、上报 READY/心跳；原独立 app 里的
 * test_main()/rsync/READY 钩子必须删掉，否则会与胶水的同名符号冲突
 * （test_main 重复定义）。这里只保留本包真正需要的一件事：
 * 在 cpu1 发来请求之前把 otbn_crypto mbox 通道注册好。
 */
#include <zephyr/kernel.h>

#include "ls_otbn_delegation.h"

static int otbn_deleg_client_boot(void)
{
#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_CLIENT)
	ls_otbn_delegation_client_init();
#endif
	return 0;
}

SYS_INIT(otbn_deleg_client_boot, APPLICATION, 10);
