/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Integrated test peer protocol implementation.
 *
 * Ready handshake: shared SRAM (struct itest_peer_shm), no mbox.
 * Control plane:   one dedicated 32-byte mbox consumer.
 *
 * Cache rules: cpu2 flushes after every write, cpu1 invalidates before every
 * read. magic is written last on the secondary side so a half-initialized
 * block is never accepted.
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/mbox.h>
#include <zephyr/cache.h>
#include <zephyr/logging/log.h>
#include <string.h>

#include "itest_peer.h"
#include "itest_gate.h"
#include "port.h"

/* 清单协商的版本绑定：由生成的绑定身份表提供；主机回归/最小镜像没有时
 * 退化成 0（双方都为 0 时比对照常成立）。 */
#ifndef ITEST_ASSEMBLY_DIGEST
#define ITEST_ASSEMBLY_DIGEST 0u
#endif

LOG_MODULE_REGISTER(itest_peer, LOG_LEVEL_INF);

#define ITEST_PEER_HB_PERIOD_MS   100
#define ITEST_PEER_POLL_MS        10

static const struct itest_port_caps *peer_caps;
static struct itest_peer_shm *peer_shm;
static const struct device *peer_mbox;
static itest_peer_ctrl_cb_t ctrl_handler;
static itest_peer_res_cb_t res_handler;

static void shm_flush(void)
{
	(void)sys_cache_data_flush_range(peer_shm, sizeof(*peer_shm));
}

static void shm_invalidate(void)
{
	(void)sys_cache_data_invd_range(peer_shm, sizeof(*peer_shm));
}

static void peer_bind(void)
{
	if (peer_caps != NULL) {
		return;
	}
	peer_caps = itest_port_get_caps();
	peer_shm = (struct itest_peer_shm *)(uintptr_t)peer_caps->peer_shm_addr;
}

/* ---------------------------------------------------------------- primary */

void itest_peer_init_primary(void)
{
	peer_bind();

	/* A previous boot may have left a valid-looking block in SRAM. Clear it
	 * before releasing the peer, otherwise the first poll can report READY
	 * with stale data (M0 observed a 0 ms false ready). */
	peer_shm->magic = 0;
	peer_shm->ident = 0;
	peer_shm->heartbeat = 0;
	peer_shm->boot_stage = 0;
	peer_shm->error_code = 0;
	/* 身份字也要清：否则"上一次启动里对核留下的绑定身份"会被当成本次
	 * 对核的自报，闸门就形同虚设（判 PASS 于一份不相干的镜像）。 */
	peer_shm->pair_id = 0;
	peer_shm->pair_ver = 0;
	peer_shm->selection_hash = 0;
	shm_flush();
}

int itest_peer_pair_check(enum itest_pair_verdict *verdict)
{
	enum itest_pair_verdict v = ITEST_PAIR_OK;
	uint32_t id;
	uint32_t ver;
	uint32_t selection;

	peer_bind();

	/* 本镜像没绑定双核（只装单核测试）：没有可拒绝的东西。
	 * 闸门只在"我要驱动一个双核绑定的对核"时才有意义。 */
	if (!ITEST_PAIR_BOUND) {
		v = ITEST_PAIR_NOT_BOUND;
		goto out;
	}

	shm_invalidate();
	id = peer_shm->pair_id;
	ver = peer_shm->pair_ver;
	selection = peer_shm->selection_hash;

	if (id == 0u) {
		v = ITEST_PAIR_PEER_UNBOUND;
	} else if (id != (uint32_t)ITEST_PEER_PAIR_ID_HASH) {
		v = ITEST_PAIR_ID_MISMATCH;
	} else if (ver != (uint32_t)ITEST_PEER_PAIR_VERSION) {
		v = ITEST_PAIR_VERSION_MISMATCH;
	} else if (selection != (uint32_t)ITEST_SELECTION_HASH) {
		v = ITEST_PAIR_SELECTION_MISMATCH;
	}

out:
	if (verdict != NULL) {
		*verdict = v;
	}
	return (v == ITEST_PAIR_OK || v == ITEST_PAIR_NOT_BOUND) ? 0 : -EPROTO;
}

const char *itest_peer_pair_verdict_str(enum itest_pair_verdict v)
{
	switch (v) {
	case ITEST_PAIR_OK:
		return "bound pair verified";
	case ITEST_PAIR_NOT_BOUND:
		return "this image is not bound to a dual-core peer";
	case ITEST_PAIR_PEER_UNBOUND:
		return "the peer image is not bound to any pair (pair_id=0)";
	case ITEST_PAIR_ID_MISMATCH:
		return "pair id mismatch: the two images are not the same pair";
	case ITEST_PAIR_VERSION_MISMATCH:
		return "protocol version mismatch: rebuild both cores from one selection";
	case ITEST_PAIR_SELECTION_MISMATCH:
		return "selection mismatch: the two images came from different "
		       "selection.json";
	default:
		return "unknown pair verdict";
	}
}

int itest_peer_wait_ready(uint32_t timeout_ms)
{
	uint32_t start;
	uint32_t first_hb = 0;
	bool saw_ready = false;

	peer_bind();
	start = k_uptime_get_32();

	while ((k_uptime_get_32() - start) < timeout_ms) {
		shm_invalidate();

		/* Liveness is the heartbeat, not the state word: on this board
		 * the peer's READY write-back is not reliably visible to this
		 * core afterwards (measured: peer reads back ident=00010001,
		 * this core later reads 00010000 while the heartbeat keeps
		 * advancing).  The heartbeat thread only exists after the peer
		 * announced ready, so "magic + version + heartbeat moving" is a
		 * strictly stronger signal than the state bit. */
		if (peer_shm->magic == ITEST_PEER_MAGIC &&
		    ITEST_PEER_IDENT_VERSION(peer_shm->ident) == ITEST_PEER_VERSION &&
		    ITEST_PEER_IDENT_STATE(peer_shm->ident) != ITEST_PEER_ERROR) {
			if (!saw_ready) {
				saw_ready = true;
				first_hb = peer_shm->heartbeat;
			} else if (peer_shm->heartbeat != first_hb) {
				return 0;
			}

			/* A stale READY with a frozen heartbeat must not abort the
			 * wait early: the peer may still be booting. Keep polling
			 * until the caller's overall timeout. */
		} else if (peer_shm->magic == ITEST_PEER_MAGIC &&
			   ITEST_PEER_IDENT_STATE(peer_shm->ident) == ITEST_PEER_ERROR) {
			return (int)peer_shm->error_code != 0 ?
			       (int)peer_shm->error_code : -EIO;
		}

		k_msleep(ITEST_PEER_POLL_MS);
	}

	/* LOCAL(810): one line with what was actually in the shared window, so a
	 * timeout can be attributed (peer never wrote / wrote but heartbeat froze
	 * / magic gone) instead of guessed. */
	printk("[itest] peer not ready after %u ms: magic=%08x ident=%08x "
	       "hb=%u saw_ready=%d first_hb=%u\n",
	       (unsigned int)timeout_ms, (unsigned int)peer_shm->magic,
	       (unsigned int)peer_shm->ident, (unsigned int)peer_shm->heartbeat,
	       saw_ready ? 1 : 0, (unsigned int)first_hb);

	return -ETIMEDOUT;
}

/* -------------------------------------------------------------- secondary */

void itest_peer_announce_ready(void)
{
	peer_bind();

	peer_shm->heartbeat = 0;
	peer_shm->boot_stage = 1;
	peer_shm->error_code = 0;
	/* 绑定身份必须在 READY 之前写好：cpu1 看到 READY 之后就不再重复确认
	 * 这一块有没有写完整（magic 仍然是最后写的）。 */
	peer_shm->pair_id = (uint32_t)ITEST_PAIR_ID_HASH;
	peer_shm->pair_ver = (uint32_t)ITEST_PAIR_VERSION;
	peer_shm->selection_hash = (uint32_t)ITEST_SELECTION_HASH;
	peer_shm->ident = ITEST_PEER_IDENT(ITEST_PEER_VERSION, ITEST_PEER_BOOT);
	shm_flush();

	peer_shm->boot_stage = 2;
	peer_shm->ident = ITEST_PEER_IDENT(ITEST_PEER_VERSION, ITEST_PEER_READY);
	shm_flush();

	/* magic last: a reader that sees it has seen a complete block. */
	peer_shm->magic = ITEST_PEER_MAGIC;
	shm_flush();

	/* LOCAL(810) diagnostic: what this core believes it published. */
	printk("[itest-peer] shm@%p magic=%08x ident=%08x hb=%u\n",
	       (void *)peer_shm, (unsigned int)peer_shm->magic,
	       (unsigned int)peer_shm->ident, (unsigned int)peer_shm->heartbeat);
}

#if defined(ITEST_PEER_SECONDARY)
static void heartbeat_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	while (true) {
		peer_bind();
		peer_shm->heartbeat++;
		shm_flush();
		k_msleep(ITEST_PEER_HB_PERIOD_MS);
	}
}

static K_THREAD_STACK_DEFINE(hb_stack, 1024);
static struct k_thread hb_thread_data;

void itest_peer_heartbeat_start(void)
{
	k_thread_create(&hb_thread_data, hb_stack, K_THREAD_STACK_SIZEOF(hb_stack),
			heartbeat_thread, NULL, NULL, NULL,
			K_PRIO_PREEMPT(10), 0, K_NO_WAIT);
	k_thread_name_set(&hb_thread_data, "itest_peer_hb");
}
#else
void itest_peer_heartbeat_start(void)
{
}
#endif

/* ---------------------------------------------------------- control plane */

/* MODE_ACK 的收敛点定义在下面（请求/应答那一节）；分发器在它之前，
 * 所以先声明。 */
static void peer_ack_sink(const struct itest_ctrl_msg *msg);

/* 唯一的控制接收分发器。
 *
 * 两个 32 字节消息共用一条通道，靠 magic 分流：
 *   "ICTL" -> 控制面（下面这个函数）
 *   "ITRM" -> 结果面（itest_rsync 注册的 handler）
 *
 * 控制面里 MODE_ACK 只交给请求/应答筒（并比对 seq），其余类型交给业务
 * handler。请求函数不再反复 set_handler —— 旧实现每次请求都换一次回调，
 * 加上"不校验 seq"，上一批的迟到 ACK 能直接满足下一次请求。
 */
static void ctrl_dispatch(const struct itest_ctrl_msg *msg)
{
	if (msg->type == ITEST_CTRL_MODE_ACK) {
		peer_ack_sink(msg);
		return;
	}
#if defined(ITEST_PEER_SECONDARY)
	/* 注册清单是框架自己的帧：先接住，应用胶水的业务 handler 不需要知道。 */
	if (msg->type == ITEST_CTRL_INVENTORY) {
		itest_inventory_handle(msg);
		return;
	}
#endif
	if (ctrl_handler != NULL) {
		ctrl_handler(msg);
	}
}

static void ctrl_isr(const struct device *dev, mbox_channel_id_t channel,
		     void *user_data, struct mbox_msg *data)
{
	struct itest_ctrl_msg msg;
	uint32_t magic;

	ARG_UNUSED(dev);
	ARG_UNUSED(channel);
	ARG_UNUSED(user_data);

	if (data == NULL || data->data == NULL ||
	    data->size != sizeof(msg)) {
		return;
	}

	/* The handlers run in ISR context and must defer any blocking work. */
	memcpy(&msg, data->data, sizeof(msg));
	magic = msg.magic;
	if (magic == ITEST_CTRL_MAGIC) {
		ctrl_dispatch(&msg);
	} else if (magic == ITEST_RES_MAGIC && res_handler != NULL) {
		/* 帧已经过 sizeof 检查：与控制消息同宽，可以原地透传。 */
		res_handler((const struct itest_res_frame *)&msg);
	}
}

int itest_peer_ctrl_init(void)
{
#if DT_NODE_EXISTS(DT_NODELABEL(mbox))
	int ret;

	peer_bind();

	peer_mbox = DEVICE_DT_GET(DT_NODELABEL(mbox));
	if (!device_is_ready(peer_mbox)) {
		return -ENODEV;
	}

	ret = mbox_register_callback(peer_mbox, peer_caps->ctrl_channel_index,
				     ctrl_isr, NULL);
	if (ret != 0) {
		LOG_ERR("ctrl callback register failed: %d", ret);
	} else {
		/* B1 candidate fix: explicitly enable the control channel after
		 * the callback is registered.  A fresh image may leave the
		 * channel un-enabled; -EALREADY is a benign double-enable.
		 *
		 * ctrl_init() runs once per request, and every mbox_set_enabled()
		 * on an already-enabled channel logs a driver warning.  Those
		 * warnings flooded the 16 KiB log buffer during run-all (100
		 * "messages dropped" per round), so enable exactly once. */
		static bool ctrl_enabled;

		if (!ctrl_enabled) {
			int erc = mbox_set_enabled(peer_mbox,
						   peer_caps->ctrl_channel_index,
						   true);

			if (erc == 0 || erc == -EALREADY) {
				ctrl_enabled = true;
			} else {
				ret = erc;
				LOG_ERR("ctrl channel enable failed: %d", erc);
			}
		}
	}
	return ret;
#else
	return -ENODEV;
#endif
}

/* Bounded retry for the depth-1 control channel.
 *
 * The peer's RX FIFO is often still full when the next frame is sent: it is
 * busy printing a result table or rejecting a frame.  Without a retry the
 * frame is simply dropped and the caller (stop-and-wait layer) has to time
 * out and resend, which on a busy run shows up as bursts of
 * "mbox: fifo full, channel N" and occasional lost groups. */
static int peer_mbox_send(const struct mbox_msg *m)
{
	int rc = 0;

	/* 200 x 2 ms: the peer drains the depth-1 control channel from its ISR,
	 * but a burst of result frames can queue up behind a busy peer.  The old
	 * 20 x 1 ms window dropped frames (48-case otbn_deleg lost 34/37 results
	 * and the group ended INCOMPLETE), so give the peer enough time to
	 * drain instead of failing the transfer. */
	for (int i = 0; i < 200; i++) {
		rc = mbox_send(peer_mbox, peer_caps->ctrl_channel_index, m);
		if (rc == 0 || (rc != -ENOSPC && rc != -EAGAIN && rc != -EBUSY)) {
			return rc;
		}
		if (k_is_in_isr()) {
			return rc;
		}
		k_msleep(2);
	}
	return rc;
}

int itest_peer_ctrl_send(const struct itest_ctrl_msg *msg)
{
	struct mbox_msg m = {
		.data = msg,
		.size = sizeof(*msg),
	};

	peer_bind();
	if (peer_mbox == NULL || !device_is_ready(peer_mbox)) {
		return -ENODEV;
	}
	if (msg == NULL || msg->magic != ITEST_CTRL_MAGIC) {
		return -EINVAL;
	}

	return peer_mbox_send(&m);
}

void itest_peer_ctrl_set_handler(itest_peer_ctrl_cb_t cb)
{
	ctrl_handler = cb;
}

void itest_peer_res_set_handler(itest_peer_res_cb_t cb)
{
	res_handler = cb;
}

int itest_peer_res_send(const struct itest_res_frame *f)
{
	struct mbox_msg m = {
		.data = f,
		.size = sizeof(*f),
	};

	peer_bind();
	if (peer_mbox == NULL || !device_is_ready(peer_mbox)) {
		return -ENODEV;
	}
	if (f == NULL || f->magic != ITEST_RES_MAGIC ||
	    f->payload_len > ITEST_RES_PAYLOAD_MAX) {
		return -EINVAL;
	}

	return peer_mbox_send(&m);
}

/* ---------------------------------------------------- request / response */

static K_SEM_DEFINE(req_sem, 0, 1);
static struct itest_ctrl_msg req_ack;
/* 请求序号：单调递增。只有"当前这一号"的 ACK 算数。 */
static uint16_t req_seq;
static bool req_pending;
/* 一次只能有一个请求在途：启动阶段的清单协商与 Shell 的 run/探针请求可能
 * 来自不同线程，没有这把锁时后到的请求会改写 req_seq/pending，两个调用方
 * 都可能读到对方的 ACK。 */
static K_MUTEX_DEFINE(req_lock);

static void peer_ack_sink(const struct itest_ctrl_msg *msg)
{
	if (!req_pending || msg->seq != req_seq) {
		/* 无主或过期的 ACK：丢掉。旧实现把它当成当前请求的答案，
		 * 于是调用方读到的是上一个请求的载荷（实测 2026-10-28）。 */
		return;
	}
	req_ack = *msg;
	k_sem_give(&req_sem);
}

/* 发一条请求并等它**自己的** ACK。msg 的 seq 由这里分配。 */
static int req_xfer(struct itest_ctrl_msg *msg, uint32_t timeout_ms)
{
	int rc;

	if (k_mutex_lock(&req_lock, K_MSEC(timeout_ms + 100u)) != 0) {
		return -EBUSY;
	}

	msg->seq = ++req_seq;
	req_pending = true;
	memset(&req_ack, 0, sizeof(req_ack));
	k_sem_reset(&req_sem);

	rc = itest_peer_ctrl_init();
	if (rc != 0) {
		req_pending = false;
		k_mutex_unlock(&req_lock);
		return rc;
	}
	rc = itest_peer_ctrl_send(msg);
	if (rc == 0) {
		rc = (k_sem_take(&req_sem, K_MSEC(timeout_ms)) == 0) ? 0
							     : -ETIMEDOUT;
	}
	req_pending = false;
	k_mutex_unlock(&req_lock);
	return rc;
}

int itest_peer_request_run_ex(const char *group, uint32_t timeout_ms,
			      uint32_t *status, uint32_t *pass, uint32_t *fail,
			      uint32_t *suites)
{
	struct itest_ctrl_msg msg = {
		.magic = ITEST_CTRL_MAGIC,
		.type = ITEST_CTRL_START,
	};
	uint32_t peer_fail = 0;
	uint32_t peer_suites = 0;
	int rc;

	if (group == NULL) {
		return -EINVAL;
	}

	/* 公共门禁：低层一次性 START（request_run_ex / request_ex）不经过
	 * itest_run_group()，所以必须在这里再判一次 —— 旧实现漏了这一道，
	 * 锁存后仍能把一整组送给对核。这一道必须在**构帧之前**：被拒时
	 * 连一帧 START 都不应该出现在通道上。 */
	rc = itest_gate_check("cpu2 run", group);
	if (rc != ITEST_GATE_OK) {
		return rc;
	}

	strncpy((char *)msg.reserved, group, sizeof(msg.reserved) - 1);

	rc = req_xfer(&msg, timeout_ms);
	if (rc != 0) {
		return rc;
	}

	/* The peer packs its totals alongside the status: pass in arg0, fail in
	 * payload word 0, executed suite count in word 1.  Anything that does
	 * not use the START layout just leaves them zero. */
	memcpy(&peer_fail, req_ack.reserved, sizeof(peer_fail));
	memcpy(&peer_suites, &req_ack.reserved[sizeof(peer_fail)],
	       sizeof(peer_suites));

	if (status != NULL) {
		*status = req_ack.status;
	}
	if (pass != NULL) {
		*pass = req_ack.arg0;
	}
	if (fail != NULL) {
		*fail = peer_fail;
	}
	if (suites != NULL) {
		*suites = peer_suites;
	}
	return req_ack.type == ITEST_CTRL_MODE_ACK ? 0 : -EIO;
}

int itest_peer_request_run(const char *group, uint32_t timeout_ms,
			   uint32_t *status)
{
	return itest_peer_request_run_ex(group, timeout_ms, status, NULL, NULL,
					 NULL);
}

int itest_peer_request_target_stats(uint32_t timeout_ms, uint32_t *pass,
				    uint32_t *fail, uint32_t *cases,
				    uint32_t *total)
{
	struct itest_ctrl_msg msg = {
		.magic = ITEST_CTRL_MAGIC,
		.type = ITEST_CTRL_TARGET_STATS,
	};
	uint32_t peer_fail = 0;
	uint32_t peer_cases = 0;
	uint32_t peer_total = 0;
	int rc = req_xfer(&msg, timeout_ms);

	if (rc != 0) {
		return rc;
	}

	memcpy(&peer_fail, req_ack.reserved, sizeof(peer_fail));
	memcpy(&peer_cases, &req_ack.reserved[sizeof(peer_fail)],
	       sizeof(peer_cases));
	memcpy(&peer_total, &req_ack.reserved[sizeof(peer_fail) + sizeof(peer_cases)],
	       sizeof(peer_total));

	if (pass != NULL) {
		*pass = req_ack.arg0;
	}
	if (fail != NULL) {
		*fail = peer_fail;
	}
	if (cases != NULL) {
		*cases = peer_cases;
	}
	if (total != NULL) {
		*total = peer_total;
	}
	return req_ack.type == ITEST_CTRL_MODE_ACK ? 0 : -EIO;
}

int itest_peer_request_inventory(uint32_t start, uint32_t timeout_ms,
				 uint32_t *total,
				 uint32_t ids[ITEST_INVENTORY_CHUNK])
{
	struct itest_ctrl_msg msg = {
		.magic = ITEST_CTRL_MAGIC,
		.type = ITEST_CTRL_INVENTORY,
		.arg0 = start,
	};
	uint32_t digest = (uint32_t)ITEST_ASSEMBLY_DIGEST;
	int rc;

	/* 请求带上本镜像的装配摘要：对核拿它和自己的比，防止“只重烧一核”时
	 * 清单被当成本批的真实注册（运行期一致性检查，prot 反馈 3.1）。 */
	memcpy(msg.reserved, &digest, sizeof(digest));

	rc = req_xfer(&msg, timeout_ms);

	if (rc != 0) {
		return rc;
	}
	if (req_ack.type != ITEST_CTRL_MODE_ACK) {
		return -EIO;
	}
	if (req_ack.status != 0u) {
		/* 对核明确拒绝（摘要不一致 / 清单超容量）：不能拿半张表裁剪。
		 * status 里是负 errno（-EPROTO / -ENOSPC），原样带回给调用方。 */
		int st = (int)req_ack.status;

		return (st < 0) ? st : -EIO;
	}
	if (total != NULL) {
		*total = req_ack.arg0;
	}
	if (ids != NULL) {
		memcpy(ids, req_ack.reserved,
		       sizeof(uint32_t) * ITEST_INVENTORY_CHUNK);
	}
	return 0;
}

int itest_peer_request_ex(uint8_t type, uint32_t arg0, uint32_t timeout_ms,
			  uint32_t *status, uint32_t *peer_arg)
{
	struct itest_ctrl_msg msg = {
		.magic = ITEST_CTRL_MAGIC,
		.type = type,
		.arg0 = arg0,
	};
	int rc;

	/* 通用控制请求的兜底：任何直接拿 ITEST_CTRL_START 发请求的调用者
	 * （包括以后新增的“原生”桥接）也要过同一道闸。其他控制帧
	 * （RESET_INFO / TARGET_STATS 等）不受影响。 */
	if (type == ITEST_CTRL_START) {
		rc = itest_gate_check("peer START", NULL);
		if (rc != ITEST_GATE_OK) {
			return rc;
		}
	}

	rc = req_xfer(&msg, timeout_ms);

	if (rc != 0) {
		return rc;
	}
	if (status != NULL) {
		*status = req_ack.status;
	}
	if (peer_arg != NULL) {
		*peer_arg = req_ack.arg0;
	}
	return req_ack.type == ITEST_CTRL_MODE_ACK ? 0 : -EIO;
}

int itest_peer_request(uint8_t type, uint32_t arg0, uint32_t timeout_ms,
		       uint32_t *status)
{
	return itest_peer_request_ex(type, arg0, timeout_ms, status, NULL);
}
