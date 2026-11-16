/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 对核用例清单的运行期协商。契约见 itest_inventory.h。
 *
 * 次核：从 ztest 注册表实时枚举本镜像的 case_id（与 itest_casecap 的结果行
 *       同源同规则），按主核请求分片应答。清单只构建一次，之后是常量。
 * 主核：READY 之后一次性取回，排序后供逻辑清单做候选行裁剪。
 */
#include "itest_inventory.h"

#include <errno.h>
#include <string.h>

#include "itest_peer.h"

#if defined(ITEST_PEER_SECONDARY)

#include "itest_casecap.h"

static uint32_t inv_ids[ITEST_INVENTORY_MAX];
static uint16_t inv_n;
static uint16_t inv_total;
static bool inv_built;

static void inventory_build(void)
{
	if (inv_built) {
		return;
	}
	inv_n = itest_casecap_inventory_ids(inv_ids, ITEST_INVENTORY_MAX,
					    &inv_total);
	inv_built = true;
	/* 不在这里打印：应答发生在 mbox ISR 里。条数由主核在收完后打印。 */
}

void itest_inventory_handle(const struct itest_ctrl_msg *req)
{
	struct itest_ctrl_msg ack = {
		.magic = ITEST_CTRL_MAGIC,
		.type = ITEST_CTRL_MODE_ACK,
		.seq = req->seq,
	};
	uint32_t start;

	inventory_build();

	/* 版本绑定：请求里带主核的装配摘要；与本镜像不一致（典型：只重烧了
	 * 一核）就拒绝，让主核把候选行保持“存在”并打 ERR，而不是拿错批清单
	 * 裁行。 */
	{
		uint32_t peer_digest = 0;

		memcpy(&peer_digest, req->reserved, sizeof(peer_digest));
		if (peer_digest != (uint32_t)ITEST_ASSEMBLY_DIGEST) {
			ack.status = (uint32_t)(-EPROTO);
			(void)itest_peer_ctrl_send(&ack);
			return;
		}
	}
	/* 清单超过本地容量：明确告诉主核“这张表不可信”，不要拿半张表裁剪。 */
	if (inv_total > ITEST_INVENTORY_MAX) {
		ack.status = (uint32_t)(-ENOSPC);
	}
	ack.arg0 = inv_total;
	start = req->arg0;
	for (uint8_t k = 0; k < ITEST_INVENTORY_CHUNK; k++) {
		uint32_t id = 0;

		if (start + k < inv_n) {
			id = inv_ids[start + k];
		}
		memcpy(&ack.reserved[k * sizeof(id)], &id, sizeof(id));
	}
	(void)itest_peer_ctrl_send(&ack);
}

#else /* 主核 */

static uint32_t host_ids[ITEST_INVENTORY_MAX];
static uint16_t host_n;
static bool host_ready;

/* 插入排序：清单只在启动时整理一次，至多 ITEST_INVENTORY_MAX 条。 */
static void ids_sort(uint32_t *a, uint16_t n)
{
	for (uint16_t i = 1; i < n; i++) {
		uint32_t v = a[i];
		uint16_t j = i;

		while (j > 0u && a[j - 1u] > v) {
			a[j] = a[j - 1u];
			j--;
		}
		a[j] = v;
	}
}

int itest_inventory_fetch(uint32_t timeout_ms)
{
	uint32_t total = 0;
	uint32_t start = 0;
	uint16_t stored = 0;

	host_ready = false;
	host_n = 0;

	do {
		uint32_t chunk[ITEST_INVENTORY_CHUNK] = { 0 };
		int rc = itest_peer_request_inventory(start, timeout_ms, &total,
						      chunk);

		if (rc != 0) {
			return rc;
		}
		/* 清单比本地容量大：不当裁剪依据，保持“未知”（候选行全存在）。
		 * 这只会让图上多出几条候选，不会误删真实用例。 */
		if (total > ITEST_INVENTORY_MAX) {
			return -ENOSPC;
		}
		for (uint8_t k = 0; k < ITEST_INVENTORY_CHUNK; k++) {
			if (start + k < total) {
				host_ids[stored++] = chunk[k];
			}
		}
		start += ITEST_INVENTORY_CHUNK;
	} while (start < total);

	host_n = stored;
	ids_sort(host_ids, host_n);
	host_ready = true;
	return 0;
}

bool itest_inventory_ready(void)
{
	return host_ready;
}

bool itest_inventory_has(uint32_t case_id)
{
	uint16_t lo = 0;
	uint16_t hi;

	if (!host_ready) {
		return false;
	}
	hi = host_n;
	while (lo < hi) {
		uint16_t mid = (uint16_t)(lo + (hi - lo) / 2u);

		if (host_ids[mid] == case_id) {
			return true;
		}
		if (host_ids[mid] < case_id) {
			lo = (uint16_t)(mid + 1u);
		} else {
			hi = mid;
		}
	}
	return false;
}

uint16_t itest_inventory_count(void)
{
	return host_ready ? host_n : 0u;
}

#endif /* ITEST_PEER_SECONDARY */
