/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 逐 case 结果同步：会话状态机 + stop-and-wait 传输。
 * 契约见 itest_rsync.h，线格式见 itest_res_proto.h。
 */
#include "itest_rsync.h"

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>

#include "itest_casecap.h"
#include "itest_gate.h"
#include "itest_pair.h"
#include "itest_peer.h"
#include "itest_run.h"
#if defined(ITEST_PEER_SECONDARY)
/* 只有次核需要 catalog 的 selector -> 父组映射（主核的线格式里只有
 * selector，日志也不需要名字）。主机回归的 latch 目标只编主核分支，
 * 也因此不必链入整个 catalog 层。 */
#include "itest_logic.h"
#endif

/* 结果面接收队列：ISR 只入队，真正的应答都在会话线程里做。
 * 深度 8 足够覆盖"对核一口气补发几个 ACK"的突发。 */
K_MSGQ_DEFINE(itest_res_q, sizeof(struct itest_res_frame), 8, 4);

/* tx_seq 只在主控侧（发 HELLO/START/FINISH）使用；应答侧不编号。 */
static uint16_t tx_seq __maybe_unused;
static uint32_t last_run_id;  /* 本会话批号 */

/* 对核侧流式回传的整份预算。17 帧 x 3 次 x 60 ms 的尾部还有余量。 */
#define ITEST_RES_STREAM_BUDGET_MS 30000

/* 计数器：只用于诊断，判定一律走 agg。 */
static uint32_t stat_bad_crc;
static uint32_t stat_stale;

/* 收到的帧不是本次 stop-and-wait 等的那个回执时交给谁。两个核的分派不同：
 *   主核：本通道上只有自己在发请求，别的帧一律当噪声。
 *   次核：可能正是**下一轮会话**的 HELLO / START —— 就地处理会与正在发送的
 *         结果表抢 res_tbl / res_crc / built，所以受控挂起（deferred），
 *         等本轮 stop-and-wait 退出后由工作线程按到达顺序处理。
 *
 * 这是 run42 -> run43 那次"finish 成功但下一轮 HELLO -110"的修点：旧实现
 * 在等待里对这些帧只做 stat_stale++ 直接丢，新会话连一次机会都没有。 */
static void res_stray(const struct itest_res_frame *f);

/* HELLO 的重发间隔必须显著小于它的总预算（调用方给
 * ITEST_RSYNC_HELLO_BUDGET_MS）：两者相等时第一次发完就把预算等光。 */
_Static_assert(ITEST_RSYNC_HELLO_BUDGET_MS >= 2u * ITEST_RSYNC_HELLO_RETRY_MS,
	       "HELLO budget must allow at least one real retransmit");

static void res_isr_cb(const struct itest_res_frame *f)
{
	/* 满了就丢最新一帧：对端会重传，丢在这里比丢在别处安全。 */
	(void)k_msgq_put(&itest_res_q, f, K_NO_WAIT);
}

static int rsync_bind(void)
{
	/* 单一注册点：控制面与结果面各一个 handler，反复替换 handler 正是
	 * 旧实现里"迟到 ACK 认错请求"的根因之一。 */
	itest_peer_res_set_handler(res_isr_cb);
	return itest_peer_ctrl_init();
}

static uint32_t ms_left(uint32_t deadline)
{
	int32_t left = (int32_t)(deadline - k_uptime_get_32());

	return (left > 0) ? (uint32_t)left : 0u;
}

/* 收到一帧与 run_id 相符、CRC 正确的帧。
 *
 * run_id 一律按相等比较：**没有**“0 = 不限批号”的逃逸口。0 不是合法批号
 * （主控侧 itest_rsync_next_run_id() 永不为 0，次核也只接受非零 run），所以
 * 传 0 等于永远匹配不上 —— 一个“拿不到批号就把所有帧都收下”的接收器，
 * 会把上一批的迟到帧当成这一批的证据。 */
static int res_recv(uint32_t run_id, uint32_t deadline,
		    struct itest_res_frame *out)
{
	while (ms_left(deadline) > 0) {
		uint32_t slice = ms_left(deadline);
		int rc;

		if (slice > 50u) {
			slice = 50u;
		}
		rc = k_msgq_get(&itest_res_q, out, K_MSEC(slice));
		if (rc != 0) {
			continue;
		}
		if (out->magic != ITEST_RES_MAGIC) {
			continue;
		}
		if (out->payload_len > ITEST_RES_PAYLOAD_MAX) {
			continue;
		}
		if (itest_res_frame_crc(out) != out->crc16) {
			stat_bad_crc++;
			continue;
		}
		if (out->run_id != run_id) {
			/* 不是本批的帧：主核当噪声；次核可能正是下一轮会话的
			 * HELLO/START，必须交给 res_stray 受控挂起 —— 迟到帧
			 * 绝不参与本批判定，但也绝不在等待里静默消失。 */
			res_stray(out);
			continue;
		}
		return 0;
	}
	return -ETIMEDOUT;
}

static void mk_reply(struct itest_res_frame *r, uint8_t type,
		     const struct itest_res_frame *req, uint16_t payload_len)
{
	memset(r, 0, sizeof(*r));
	r->magic = ITEST_RES_MAGIC;
	r->type = type;
	r->seq = req->seq;
	r->run_id = req->run_id;
	r->payload_len = payload_len;
}

static void send_ack(const struct itest_res_frame *req, uint16_t reason)
{
	struct itest_res_frame r;

	mk_reply(&r, (reason == 0u) ? ITEST_RES_ACK : ITEST_RES_NACK, req, 0);
	if (reason != 0u) {
		r.payload_len = 2;
		itest_res_put_u16(&r.payload[0], reason);
	}
	itest_res_frame_seal(&r);
	(void)itest_peer_res_send(&r);
}

/* 发一帧并等它的回执。seq 在重传之间保持不变 —— 接收侧靠它识别重复帧。
 *
 * retry_ms 是"单轮等多久再重发"，不是总超时：总超时由 deadline 控。
 *   max_attempts = 0  不限制次数，一直重发到 deadline（用于 START_GROUP：
 *                    对核要先把整批跑完才回 START_ACK，可能好几分钟，但
 *                    它一旦跑完就只会回一个回执，所以重发只是防丢帧）。
 */
static int xfer_wait(struct itest_res_frame *f, uint8_t want_type,
		     uint32_t deadline, uint32_t retry_ms, int max_attempts,
		     struct itest_res_frame *out)
{
	int attempts = 0;
	/* 回执的 payload 宽度是帧身份的一部分（线格式见 itest_res_proto.h）：
	 * ACK 必须空，HELLO_ACK / START_ACK 必须正好 16 字节。seq/type 都对
	 * 而宽度不对，说明对面把别的帧塞进了这个位置 —— 15/16/17 字节的
	 * "ACK" 不能被当成确认，否则一条来路不明的帧就能推进 stop-and-wait。 */
	const uint16_t want_len = (want_type == ITEST_RES_ACK) ?
				  0u : (uint16_t)ITEST_RES_PAYLOAD_MAX;

	for (;;) {
		uint32_t until;

		if (ms_left(deadline) == 0u) {
			return -ETIMEDOUT;
		}
		if (max_attempts != 0 && attempts >= max_attempts) {
			return -ETIMEDOUT;
		}
		attempts++;
		itest_res_frame_seal(f);
		if (itest_peer_res_send(f) != 0) {
			k_msleep(1);
			continue;
		}
		until = k_uptime_get_32() + retry_ms;
		if ((int32_t)(until - deadline) > 0) {
			until = deadline;
		}
		for (;;) {
			struct itest_res_frame in;
			int rc = res_recv(f->run_id, until, &in);

			if (rc != 0) {
				break; /* 这一轮等满了：重发 */
			}
			if (in.seq != f->seq) {
				/* 本批其它 seq 的迟到回执，或对核的会话边界帧：
				 * 不是给这次等待的，交给 res_stray 分类。旧实现
				 * 在这里无条件 stat_stale++，新会话的 HELLO 就
				 * 是在这里被吞掉的。 */
				res_stray(&in);
				continue;
			}
			if ((in.type == ITEST_RES_ACK ||
			     in.type == ITEST_RES_NACK) &&
			    !itest_res_receipt_shape_ok(&in)) {
				/* 回执的宽度与保留段都是帧身份的一部分（契约见
				 * itest_res_proto.h 的“保留段的硬契约”）：
				 *   ACK  必须 payload_len == 0 且 16 字节全零；
				 *   NACK 必须 payload_len == 2 且其后 14 字节全零。
				 * 一条尾巴带垃圾的同形帧如果被当成确认，就能把停等
				 * 推进到下一帧（或把整批判死）。两个方向都走这一份
				 * 谓词，不在这里分主核/次核。 */
				res_stray(&in);
				continue;
			}
			if (in.type == ITEST_RES_NACK) {
				/* 回执形状已在上面的门禁校验过：走到这里就是一帧
				 * 合法的“拒收”，reason 在 payload[0..1]。 */
				return -EPROTO;
			}
			if (in.type != want_type) {
				/* 同一个 seq 但不是想要的帧：噪声/边界帧。 */
				res_stray(&in);
				continue;
			}
			if (in.payload_len != want_len) {
				/* 同一个 seq/type 但宽度不对：不是这一次等待的回执，
				 * 继续等真正的确认（或等超时）。 */
				res_stray(&in);
				continue;
			}
			if (out != NULL) {
				*out = in;
			}
			return 0;
		}
	}
}

/* 快帧：3 次 x 60 ms。BEGIN/DATA/END/ACK 这种对面立即能回的都走这里。
 * （只有发送端用；cpu1 侧只用慢帧，所以这里允许“本核未使用”。） */
static int __maybe_unused xfer(struct itest_res_frame *f, uint8_t want_type,
		uint32_t deadline, struct itest_res_frame *out)
{
	return xfer_wait(f, want_type, deadline, ITEST_RSYNC_ACK_TIMEOUT_MS,
			 ITEST_RSYNC_TX_ATTEMPTS, out);
}

/* 慢帧：每 2 s 重发一次，直到 deadline。现在只用于 START_GROUP —— 对面可能
 * 在跑整批，回执要等它跑完（幂等：同 run_id 不重跑测试）；重发间隔必须留得
 * 比整批长，否则重发帧会把对核收件箱灌满。HELLO 走 xfer_hello()。 */
static int __maybe_unused xfer_long(struct itest_res_frame *f, uint8_t want_type,
		     uint32_t deadline, struct itest_res_frame *out)
{
	return xfer_wait(f, want_type, deadline, 2000u, 0, out);
}

/* ======================================================== HELLO 身份 ======
 *
 * HELLO / HELLO_ACK 的 16 字节 payload（布局见 itest_res_proto.h）：
 *
 *   0  app_id   登记身份：pair id 哈希
 *   4  digest   装配摘要（覆盖 selection 规范串 / 包内容 / 协议版本 / 平台输入）
 *   8  proto_ver ITEST_RES_PROTO_VERSION
 *   10 pair_id  同一登记身份的低 16 位
 *   12 run_id   本次会话批号（HELLO 里由 cpu1 选定，回执必须原样回显）
 *
 * 两边都用**同一份**逐项谓词（hello_mask），不再各写一串 &&：曾经主核只查
 * 摘要/版本/回显，次核连这几项都不查 —— 于是一份版本对、摘要也“看起来对”
 * 但登记身份不同的镜像可以完成握手，然后拿到 START_GROUP 去跑真实用例。
 *
 * selection hash 在 v2 的 HELLO 里**没有独立字段**：它被装配摘要覆盖（见
 * itest_res_proto.h 的摘要说明），控制面 SHM 握手另有 itest_peer_pair_check()
 * 单独比对它。不在这里新开字段 —— 32 字节帧与 v2 线格式是硬约束。
 *
 * 对核报的是**它自己的**登记身份，所以比较目标是 ITEST_PEER_PAIR_ID_HASH
 * （生成器对同一个 pair 的两核写同一个哈希；未绑定镜像两侧都是 0）。
 */
#ifndef ITEST_ASSEMBLY_DIGEST
#define ITEST_ASSEMBLY_DIGEST 0u
#endif

#define ITEST_HELLO_APP_ID ((uint32_t)ITEST_PEER_PAIR_ID_HASH)
#define ITEST_HELLO_PAIR_ID16 \
	((uint16_t)((uint32_t)ITEST_PEER_PAIR_ID_HASH & 0xFFFFu))

/* hello_mask() 的位：一位一项，便于日志里指出到底哪一项不符。 */
enum itest_hello_bad {
	ITEST_HELLO_BAD_SHAPE  = 1u << 0, /* payload 不是正好 16 字节 */
	ITEST_HELLO_BAD_APP    = 1u << 1, /* payload[0..3]  登记身份 */
	ITEST_HELLO_BAD_DIGEST = 1u << 2, /* payload[4..7]  装配摘要 */
	ITEST_HELLO_BAD_PROTO  = 1u << 3, /* payload[8..9]  协议版本 */
	ITEST_HELLO_BAD_PAIR   = 1u << 4, /* payload[10..11] 登记身份低 16 位 */
	ITEST_HELLO_BAD_RUN    = 1u << 5, /* 帧头/payload[12..15] 与本次会话 */
};

/* 身份项（不含形状/版本）—— 这类不符回 R_IDENTITY，其余回 R_PROTO。 */
#define ITEST_HELLO_IDENTITY_BITS \
	(ITEST_HELLO_BAD_APP | ITEST_HELLO_BAD_DIGEST | ITEST_HELLO_BAD_PAIR | \
	 ITEST_HELLO_BAD_RUN)

/* 本核发出的 HELLO / HELLO_ACK 的 payload。两核共用这一份填充：
 * 发送侧与 hello_mask() 的期望值必须永远同源，否则会“自己把自己拒掉”。 */
static void fill_hello_payload(struct itest_res_frame *f, uint32_t run_id)
{
	itest_res_put_u32(&f->payload[0], (uint32_t)ITEST_PAIR_ID_HASH);
	itest_res_put_u32(&f->payload[4], (uint32_t)ITEST_ASSEMBLY_DIGEST);
	itest_res_put_u16(&f->payload[8], (uint16_t)ITEST_RES_PROTO_VERSION);
	itest_res_put_u16(&f->payload[10],
			  (uint16_t)((uint32_t)ITEST_PAIR_ID_HASH & 0xFFFFu));
	itest_res_put_u32(&f->payload[12], run_id);
}

/* 逐项比对一帧 HELLO / HELLO_ACK。返回 0 = 完全匹配；否则是
 * enum itest_hello_bad 的位或。run_id 要求非零，且帧头与 payload 两处
 * 声明必须与本次会话是同一个值 —— 0 不是合法批号。 */
static uint32_t hello_mask(const struct itest_res_frame *f, uint32_t run_id)
{
	uint32_t bad = 0;

	if (!itest_res_hello_shape_ok(f)) {
		return (uint32_t)ITEST_HELLO_BAD_SHAPE;
	}
	if (itest_res_get_u32(&f->payload[0]) != ITEST_HELLO_APP_ID) {
		bad |= (uint32_t)ITEST_HELLO_BAD_APP;
	}
	if (itest_res_get_u32(&f->payload[4]) != (uint32_t)ITEST_ASSEMBLY_DIGEST) {
		bad |= (uint32_t)ITEST_HELLO_BAD_DIGEST;
	}
	if (itest_res_get_u16(&f->payload[8]) !=
	    (uint16_t)ITEST_RES_PROTO_VERSION) {
		bad |= (uint32_t)ITEST_HELLO_BAD_PROTO;
	}
	if (itest_res_get_u16(&f->payload[10]) != ITEST_HELLO_PAIR_ID16) {
		bad |= (uint32_t)ITEST_HELLO_BAD_PAIR;
	}
	if (run_id == 0u || f->run_id != run_id ||
	    itest_res_get_u32(&f->payload[12]) != run_id) {
		bad |= (uint32_t)ITEST_HELLO_BAD_RUN;
	}
	return bad;
}

/* 日志用：把位掩码翻成可读的一项或几项（只进日志，不参与判定）。 */
static const char *hello_bad_str(uint32_t bad)
{
	switch (bad) {
	case 0:
		return "ok";
	case ITEST_HELLO_BAD_SHAPE:
		return "shape(payload_len!=16)";
	case ITEST_HELLO_BAD_APP:
		return "app_id(registration)";
	case ITEST_HELLO_BAD_DIGEST:
		return "assembly_digest";
	case ITEST_HELLO_BAD_PROTO:
		return "proto_ver";
	case ITEST_HELLO_BAD_PAIR:
		return "pair_id16(registration)";
	case ITEST_HELLO_BAD_RUN:
		return "run_id";
	default:
		return "multiple";
	}
}

/* ================================================================ CPU1 */

#if !defined(ITEST_PEER_SECONDARY)

/* 主核侧：本通道上只有自己在发请求，收到的"不是我要的回执"一律是噪声
 * （上一批的迟到结果帧、对核的迟到 ACK）。会话边界的受控挂起只发生在次核
 * —— 主核不会收到 HELLO/START。 */
static void res_stray(const struct itest_res_frame *f)
{
	ARG_UNUSED(f);
	stat_stale++;
}

uint32_t itest_rsync_next_run_id(void)
{
	/* 时间戳 + 本核常量：同一块板子重启后也不会与上一批撞号，跨板也不
	 * 需要全局协调（run_id 只在本通道的两端之间有约束）。 */
	uint32_t id = (uint32_t)k_uptime_get_32() ^ 0x5A17C0DEu;

	id &= 0x7FFFFFFFu;
	return (id == 0u) ? 1u : id;
}

/* 主核侧的已验证会话。
 *
 * 为什么不是“发过 HELLO 就算”：HELLO 的职责是确认对面是同一对、同一份
 * 选择面、同一版协议。身份对不上却仍然发 START_GROUP，等于让一份**不确定
 * 是谁**的固件开始跑整组测试，而 cpu1 还会把它的结果并进同一个结论。
 *
 * 会话只由三件事驱动：HELLO 验证通过（置位）、START 失败 / ABORT /
 * 新一轮 HELLO（清零）。run_id 永远按相等比较，且 0 不是合法批号。 */
static struct {
	bool verified;
	uint32_t run_id;
} hello_sess;

static void hello_sess_clear(void)
{
	hello_sess.verified = false;
	hello_sess.run_id = 0u;
}

/* HELLO 单独一档重发间隔：不能沿用 xfer_long() 的 2 s（那是给 START_GROUP
 * 的——它的回执要等对核把整批跑完，重发只为了补丢帧，间隔短了会把队列灌满）。
 * HELLO 的回执是立即的，间隔必须远小于预算，才真的还有下一次机会。 */
static int xfer_hello(struct itest_res_frame *f, uint32_t deadline,
		      struct itest_res_frame *out)
{
	return xfer_wait(f, ITEST_RES_HELLO_ACK, deadline,
			 ITEST_RSYNC_HELLO_RETRY_MS, 0, out);
}

int itest_rsync_hello(uint32_t run_id, uint32_t timeout_ms,
		      struct itest_rsync_info *info)
{
	struct itest_res_frame f;
	struct itest_res_frame r;
	uint32_t deadline;
	uint32_t bad;
	int rc;

	if (run_id == 0u) {
		/* 0 不是合法批号：一个“没有批号”的会话无法被后续 START /
		 * FINISH 区分，也就不可能被验证。 */
		return -EINVAL;
	}
	if (info != NULL) {
		memset(info, 0, sizeof(*info));
		info->run_id = run_id;
	}
	hello_sess_clear();
	if (rsync_bind() != 0) {
		return -ENODEV;
	}
	tx_seq = 0;
	last_run_id = run_id;
	deadline = k_uptime_get_32() + timeout_ms;

	memset(&f, 0, sizeof(f));
	f.magic = ITEST_RES_MAGIC;
	f.type = ITEST_RES_HELLO;
	f.run_id = run_id;
	f.seq = ++tx_seq;
	f.payload_len = ITEST_RES_PAYLOAD_MAX;
	fill_hello_payload(&f, run_id);

	rc = xfer_hello(&f, deadline, &r);
	if (rc != 0) {
		return rc;
	}
	if (r.payload_len != ITEST_RES_PAYLOAD_MAX) {
		/* 严格 16 字节：短/长都是版本不对（或另一份协议）的强信号，
		 * 不做“够用就行”的兼容解析。 */
		return -EPROTO;
	}

	/* 逐项验证回执：登记身份（app_id / pair_id16）、装配摘要、协议版本、
	 * run_id 回显。跟次核 handle_hello 走**同一个谓词**，两侧的期望值只
	 * 写一份（fill_hello_payload 与 hello_mask 同源）。 */
	bad = hello_mask(&r, run_id);

	/* 会话只在身份全部对上时置位：之后 START_GROUP 才能发出去。
	 * 身份不符也返回 0（由 info->identity_ok 告诉调用方），但会话**不**
	 * 建立 —— “握手有回复”与“握手可信”是两件事。 */
	if (bad != 0u) {
		printk("[itest] HELLO_ACK rejected: %s (mask=0x%02x run=%08x)\n",
		       hello_bad_str(bad), (unsigned int)bad,
		       (unsigned int)run_id);
	} else {
		hello_sess.verified = true;
		hello_sess.run_id = run_id;
	}
	if (info != NULL) {
		info->proto_ver = itest_res_get_u16(&r.payload[8]);
		info->pair_id = itest_res_get_u32(&r.payload[0]);
		info->digest = itest_res_get_u32(&r.payload[4]);
		info->run_id = itest_res_get_u32(&r.payload[12]);
		info->flags = r.flags;
		info->identity_ok = (bad == 0u);
	}
	return 0;
}

int itest_rsync_start(uint16_t selector, uint8_t flags, uint32_t timeout_ms,
		      struct itest_rsync_info *info)
{
	const char *name;
	struct itest_res_frame f;
	struct itest_res_frame r;
	uint32_t deadline;
	uint32_t run_id;
	int rc;

	/* 只有日志用名字：线格式里只有 selector。 */
	name = (selector == ITEST_RES_SEL_BATCH) ? "batch" : "parent group";

	/* 公共门禁：这是 `run all` / 单个双核父组向对核发 START_GROUP 的**最后一道**。
	 * run_group_impl 已经拦了一次，这里再拦一次是有意为之：帧一旦发出去，
	 * cpu2 就会真的开始跑一整组，而 cpu1 这边已经因为超时不确定板级状态。
	 * 未来新增的调用者忘了过门禁时，也只能在这里被拦住。 */
	rc = itest_gate_check("peer START", name);
	if (rc != ITEST_GATE_OK) {
		return rc;
	}

	/* 没有验证通过的 HELLO 会话：一帧都不发。
	 *
	 * START_GROUP 是“让对核开始跑测试”的唯一入口，它携带的 selector 决定
	 * 对核会执哪一组。在身份未确认的通道上发它，等于拿一份不确定是谁的
	 * 固件的执行结果去拼本核的结论。且必须**同 run**：换批就是换会话。 */
	if (!hello_sess.verified || hello_sess.run_id == 0u ||
	    hello_sess.run_id != last_run_id) {
		printk("[itest] REFUSING peer START '%s': no verified HELLO "
		       "session for run %08x\n", name,
		       (unsigned int)last_run_id);
		hello_sess_clear();
		return -EPROTO;
	}
	run_id = hello_sess.run_id;

	if (rsync_bind() != 0) {
		return -ENODEV;
	}
	deadline = k_uptime_get_32() + timeout_ms;

	memset(&f, 0, sizeof(f));
	f.magic = ITEST_RES_MAGIC;
	f.type = ITEST_RES_START_GROUP;
	f.run_id = run_id;
	f.seq = ++tx_seq;
	f.payload_len = ITEST_RES_PAYLOAD_MAX;
	/* START_GROUP（严格 16 字节）：selector@0 flags@2 reserved@3 budget@4。
	 * 名字不参与线格式 —— 父组是唯一可执行单元，selector 是它稳定的
	 * 16 位身份（重排不变，也没有“截断/补零/前缀比较”这类边角）。 */
	itest_res_put_u16(&f.payload[0], selector);
	f.payload[2] = flags;
	f.payload[3] = 0u; /* reserved：接收侧强制为 0 */
	/* 整组执行预算（catalog 父组 budget + 运输余量）。NO_RUN 批次对核一个
	 * 用例都不跑，写 0 更有信息量（= 本批不承诺任何执行时间）。 */
	itest_res_put_u32(&f.payload[4],
			  ((flags & ITEST_RES_F_NO_RUN) != 0u) ? 0u : timeout_ms);

	rc = xfer_long(&f, ITEST_RES_START_ACK, deadline, &r);
	if (rc != 0) {
		/* 这一批的会话不可再用：对核可能已经在跑，也可能根本没收到。
		 * 无论哪种，下一次 START 都必须重新握手。 */
		hello_sess_clear();
		return rc;
	}
	/* START_ACK（严格 16 字节）：selector@0 flags@2 status@3
	 * pass@4 fail@8 cases@12，reserved@14..15 必须为 0。回显不对就是另一批/
	 * 另一个父组的回执；保留段非零则是一条“同形但不是本协议回执”的帧，
	 * 两者都不能当成对本批的受理（否则会对核已经跑完/未跑完的结论错位）。 */
	if (!itest_res_start_ack_shape_ok(&r) ||
	    itest_res_get_u16(&r.payload[0]) != selector ||
	    r.payload[2] != flags) {
		hello_sess_clear();
		return -EPROTO;
	}
	if (info != NULL) {
		info->run_id = run_id;
		info->selector = selector;
		info->status = (int32_t)r.payload[3];
		info->pass = itest_res_get_u32(&r.payload[4]);
		info->fail = itest_res_get_u32(&r.payload[8]);
		info->group_cases = itest_res_get_u16(&r.payload[12]);
	}
	return 0;
}

int itest_rsync_finish(uint32_t run_id, uint32_t timeout_ms,
		       struct itest_res_agg *agg)
{
	struct itest_res_frame fin;
	uint32_t deadline;
	uint16_t expect = 1;
	bool begun = false;
	bool ended = false;
	uint32_t last_finish_ms = 0;

	if (agg == NULL) {
		return -EINVAL;
	}
	if (rsync_bind() != 0) {
		return -ENODEV;
	}
	deadline = k_uptime_get_32() + timeout_ms;

	memset(&fin, 0, sizeof(fin));
	fin.magic = ITEST_RES_MAGIC;
	fin.type = ITEST_RES_FINISH;
	fin.run_id = run_id;
	fin.seq = ++tx_seq;

	while (ms_left(deadline) > 0) {
		struct itest_res_frame in;
		uint32_t now = k_uptime_get_32();
		uint32_t until;
		int rc;

		/* FINISH 是幂等的：对核已经建过结果就只重发缓存，不重跑。
		 * 200 ms 没动静就再发一次，直到整组预算用完。 */
		if (now - last_finish_ms >= 200u) {
			last_finish_ms = now;
			itest_res_frame_seal(&fin);
			(void)itest_peer_res_send(&fin);
		}
		until = now + 200u;
		if ((int32_t)(until - deadline) > 0) {
			until = deadline;
		}
		rc = res_recv(run_id, until, &in);
		if (rc != 0) {
			continue;
		}
		if ((in.type == ITEST_RES_ACK || in.type == ITEST_RES_NACK) &&
		    !itest_res_receipt_shape_ok(&in)) {
			/* 回执形状不符（保留段非零 / NACK 不是 2 字节）：不是本协议
			 * 的回执，按噪声跳过。本循环不靠 ACK 推进任何状态，但把
			 * 判定门禁留在同一处，避免出现“换了发送方就没人看保留段”。 */
			stat_stale++;
			continue;
		}

		switch (in.type) {
		case ITEST_RES_ACK:
			break; /* FINISH 的回执 */
		case ITEST_RES_RESULT_BEGIN:
			if (begun) {
				send_ack(&in, 0);
				break;
			}
			if (itest_res_agg_begin(agg, &in) != 0) {
				send_ack(&in, ITEST_RES_R_PROTO);
				break;
			}
			begun = true;
			/* 紧接 BEGIN 的那一帧必须能接上：整份 (重新) 发送时 BEGIN
			 * 恒为 seq=1 而首个 DATA 是 seq=2，写死成 2 才不会在首片
			 * 上误判中间缺片。 */
			expect = (uint16_t)(in.seq + 1u);
			send_ack(&in, 0);
			break;
		case ITEST_RES_RESULT_DATA:
			if (!begun) {
				send_ack(&in, ITEST_RES_R_PROTO);
				break;
			}
			if (in.seq < expect) {
				/* 重传的旧片：只补 ACK，不重复入账。 */
				send_ack(&in, 0);
				break;
			}
			if (in.seq > expect) {
				/* 中间缺片：记账后照常往下收，END 的条数/CRC
				 * 会对不上，判定必然不是 PASS。 */
				agg->reason = ITEST_RES_R_AGG;
			}
			(void)itest_res_agg_data(agg, &in);
			expect = (uint16_t)(in.seq + 1u);
			send_ack(&in, 0);
			break;
		case ITEST_RES_RESULT_END:
			(void)itest_res_agg_end(agg, &in);
			send_ack(&in, 0);
			ended = true;
			break;
		case ITEST_RES_NACK:
			return -EPROTO;
		default:
			break;
		}
		if (ended) {
			break;
		}
	}

	return ended ? 0 : -ETIMEDOUT;
}

void itest_rsync_abort(uint32_t run_id)
{
	struct itest_res_frame f;

	/* 本批放弃 → 会话作废：下一个 START 必须重新握手。 （ABORT 是
	 * fire-and-forget，不等回执，所以这里只改本地状态。） */
	hello_sess_clear();

	if (rsync_bind() != 0) {
		return;
	}
	memset(&f, 0, sizeof(f));
	f.magic = ITEST_RES_MAGIC;
	f.type = ITEST_RES_ABORT;
	f.run_id = run_id;
	f.seq = ++tx_seq;
	itest_res_frame_seal(&f);
	(void)itest_peer_res_send(&f);
}

bool itest_rsync_session_open(void)
{
	return false;
}

#else /* ITEST_PEER_SECONDARY ============================================ */

static bool sess_open;
static bool built;     /* 结果表已按本批定稿 */
static bool delivered; /* 整份 BEGIN + DATA* + END 都被 cpu1 逐帧确认过 */
static uint16_t res_n;

/* 已验证的 HELLO 会话。START_GROUP 只在这个会话成立、且 _run_id 与帧
 * 一致时受理 —— “先握手再开工”是协议层的不变量，不是调用者的纪律。 */
static bool hello_verified;
static uint32_t hello_run_id;

/* 诊断：整份回传没走完的次数。这类重试必须能在日志里看见，否则"只回 ACK
 * 不重发"的旧缺陷在板上只会表现成 cpu1 侧 60 s 后的一条超时。 */
static uint32_t stat_stream_retry;

/* 诊断：ABORT 生效（收口了本批）/ 被安全忽略（旧批、未来批、未知批、重复）
 * 的次数。判定只看状态与帧，这两个数只为了在板上日志里讲清"那帧 ABORT 到底
 * 干了什么"。 */
static uint32_t stat_abort_ok;
static uint32_t stat_abort_ignored;
static uint16_t res_crc;
static uint32_t res_counts[4];
static bool res_truncated;

/* ------------------------------------------------------ 受控 deferred 帧 */
/*
 * 次核在等旧会话的 ACK 时，收件箱里唯一消费者就是这个工作线程；而新会话的
 * HELLO / START 会和 ACK 排在同一个队列里（同一个 run 也在同一条通道）。
 *
 * 就地处理它们是不行的：handle_hello / handle_start 会重置 sess_open /
 * start_ack_ok / built / delivered 和结果表，而正在发送的那份结果表
 * （res_tbl / res_crc）还要继续用 —— 混在一起就是"用新会话的状态发旧会话
 * 的数据"。
 *
 * 所以只做**受控挂起**：原帧抄一份进环，等本轮 stop-and-wait 退出后由工作
 * 线程先清环、再回到收件箱，语义等价于"晚几十毫秒才收到"；旧会话快照的
 * delivered 不会被碰（仍是 false，因为它确实没被确认过），也不会重跑任何
 * 用例。环只由工作线程写，不需加锁；重传帧按 (type, run_id, seq) 去重。
 */
#define RES_DEFER_DEPTH 8
static struct itest_res_frame defer_ring[RES_DEFER_DEPTH];
static uint8_t defer_head;
static uint8_t defer_cnt;
static uint32_t stat_defer;
static uint32_t stat_defer_full;

static bool res_same_req(const struct itest_res_frame *a,
			 const struct itest_res_frame *b)
{
	return (a->type == b->type) && (a->run_id == b->run_id) &&
	       (a->seq == b->seq);
}

static void res_defer(const struct itest_res_frame *f)
{
	for (uint8_t i = 0; i < defer_cnt; i++) {
		if (res_same_req(&defer_ring[(defer_head + i) % RES_DEFER_DEPTH],
				 f)) {
			return; /* 重传：同一条请求只排一次（幂等） */
		}
	}
	if (defer_cnt >= RES_DEFER_DEPTH) {
		stat_defer_full++;
		printk("[itest-cpu2] defer ring full, dropped type=%u run=%08x\n",
		       (unsigned int)f->type, (unsigned int)f->run_id);
		return;
	}
	defer_ring[(defer_head + defer_cnt) % RES_DEFER_DEPTH] = *f;
	defer_cnt++;
	stat_defer++;
	printk("[itest-cpu2] defer type=%u seq=%u run=%08x (busy acking old)\n",
	       (unsigned int)f->type, (unsigned int)f->seq,
	       (unsigned int)f->run_id);
}

static bool res_defer_pop(struct itest_res_frame *out)
{
	if (defer_cnt == 0u) {
		return false;
	}
	*out = defer_ring[defer_head];
	defer_head = (uint8_t)((defer_head + 1u) % RES_DEFER_DEPTH);
	defer_cnt--;
	return true;
}

/* 次核的"不是给我等的那个回执"分类。优先级与幂等规则：
 *
 *   1. 会话边界帧 HELLO / START_GROUP / ABORT —— 一律挂起，退出等待后立即
 *      处理。HELLO 是解锁下一轮的唯一入口，优先级最高。ABORT 也走这里，但
 *      "这帧 ABORT 是否受理"不在这里判：必须按**处理时刻**的会话状态判，见
 *      handle_abort()。
 *   2. 错批 FINISH（run_id 与本批不同）—— 也挂起：dispatch 会按协议回
 *      NACK(R_PROTO)，明确"错批不碰快照"，不在这里偷偷答应或拒绝。
 *   3. 本批 FINISH 的重传 —— 就是本轮正在服务的那个请求（结果流已经在发），
 *      丢掉。它每 200 ms 一帧，挂起只会把环灌满。
 *   4. 其余（ACK / NACK / 结果帧）—— 迟到噪声，丢弃并计数。
 *
 * 重复 HELLO / 重复 START 由 res_defer() 的去重 + dispatch 侧的幂等处理
 * （同 run_id 只重发缓存的回执、不重跑）共同保证。
 */
static void res_stray(const struct itest_res_frame *f)
{
	switch (f->type) {
	case ITEST_RES_HELLO:
	case ITEST_RES_START_GROUP:
	case ITEST_RES_ABORT:
		res_defer(f);
		return;
	case ITEST_RES_FINISH:
		if (f->run_id == last_run_id) {
			stat_stale++;
			return;
		}
		res_defer(f);
		return;
	default:
		stat_stale++;
		return;
	}
}

/* START_ACK 的定稿副本。
 *
 * 为什么要缓存：cpu1 的 START_GROUP 是逐帧确认 + 有限重传的，同一个 run_id
 * 的重传必须**只重发回执**，既不能重跑测试，也不能拿 `itest_run_last_totals()`
 * 重新取值 —— 那个函数返回的是“本核最近一次别人跑的组”，NO_RUN 批次里重读
 * 会把上一轮的累计值当成本轮结果。 */
static struct itest_res_frame start_ack;
static bool start_ack_ok;
/* 定稿回执回应的 selector：重传幂等必须同时看 (run_id, selector)，
 * 否则同一批里两个父组的 START 会互相“已经跑过了”。 */
static uint16_t start_ack_sel;

static struct itest_casecap_entry res_tbl[ITEST_RES_AGG_MAX_CASES];

uint32_t itest_rsync_next_run_id(void)
{
	return 0;
}

int itest_rsync_hello(uint32_t run_id, uint32_t timeout_ms,
		      struct itest_rsync_info *info)
{
	ARG_UNUSED(run_id);
	ARG_UNUSED(timeout_ms);
	ARG_UNUSED(info);
	return -ENOTSUP;
}

int itest_rsync_start(uint16_t selector, uint8_t flags, uint32_t timeout_ms,
		      struct itest_rsync_info *info)
{
	/* 次核不开会话：它只应答（handle_hello / handle_start / handle_finish）。
	 * 参数类型与头文件一致：线上只有父组的 16 位 selector。 */
	ARG_UNUSED(selector);
	ARG_UNUSED(flags);
	ARG_UNUSED(timeout_ms);
	ARG_UNUSED(info);
	return -ENOTSUP;
}

int itest_rsync_finish(uint32_t run_id, uint32_t timeout_ms,
		       struct itest_res_agg *agg)
{
	ARG_UNUSED(run_id);
	ARG_UNUSED(timeout_ms);
	ARG_UNUSED(agg);
	return -ENOTSUP;
}

void itest_rsync_abort(uint32_t run_id)
{
	ARG_UNUSED(run_id);
}

bool itest_rsync_session_open(void)
{
	return sess_open;
}

static uint16_t table_crc(void)
{
	uint16_t crc = 0xFFFFu;

	for (uint16_t i = 0; i < res_n; i++) {
		uint8_t buf[ITEST_RES_RECORD_SIZE];

		itest_res_put_u32(&buf[0], res_tbl[i].rec.case_id);
		buf[4] = res_tbl[i].rec.status;
		buf[5] = res_tbl[i].rec.flags;
		itest_res_put_u16(&buf[6], res_tbl[i].rec.reason);
		crc = itest_res_crc16(crc, buf, sizeof(buf));
	}
	return crc;
}

static uint32_t counts_word(void)
{
	return (uint32_t)res_counts[ITEST_RES_PASS] |
	       ((uint32_t)res_counts[ITEST_RES_FAIL] << 8) |
	       ((uint32_t)res_counts[ITEST_RES_SKIP] << 16) |
	       ((uint32_t)res_counts[ITEST_RES_NOT_RUN] << 24);
}

static void handle_hello(const struct itest_res_frame *f)
{
	struct itest_res_frame r;
	uint32_t run_id = itest_res_get_u32(&f->payload[12]);
	uint32_t bad = hello_mask(f, run_id);

	/* 逐项验证：16 字节宽度、登记身份（app_id / pair_id16）、装配摘要、
	 * 协议版本、run_id（非零且帧头/payload 两处一致）。任何一项不符就是
	 * “另一份镜像 / 另一份选择 / 另一版协议”，回 NACK 并把原因码分开
	 * （身份类 R_IDENTITY，形状/版本类 R_PROTO）—— 对核能直接从 reason
	 * 看出是“不是同一份镜像”而不是“帧发了”。
	 *
	 * 失败路径**不碰任何会话状态**（hello_verified / hello_run_id /
	 * last_run_id / sess_open / start_ack / built / delivered / casecap）：
	 * 一帧垃圾 HELLO 既不能建立新会话，也不能把已经验证过的会话和快照
	 * 打掉 —— 那就是“污染会话”（旧实现会在这里清零 hello_verified，并用
	 * 伪造的 run_id 去 disarm 当前批的快照）。
	 *
	 * “arm”同样只跟在完全匹配后面：本函数只在验证通过换批时释放旧快照，
	 * casecap_arm 仍然只由 handle_start 在受理后做。 */
	if (bad != 0u) {
		uint16_t reason = ((bad & ITEST_HELLO_IDENTITY_BITS) != 0u) ?
					  ITEST_RES_R_IDENTITY :
					  ITEST_RES_R_PROTO;

		printk("[itest-cpu2] resync HELLO rejected: %s (mask=0x%02x "
		       "run=%08x frame=%08x), session kept %s\n",
		       hello_bad_str(bad), (unsigned int)bad,
		       (unsigned int)run_id, (unsigned int)f->run_id,
		       hello_verified ? "verified" : "none");
		send_ack(f, reason);
		return;
	}

	if (last_run_id != run_id) {
		/* 换批：上一批的快照与会话一律作废（不重跑、不强杀）。 */
		if (sess_open) {
			itest_casecap_disarm();
		}
		sess_open = false;
		start_ack_ok = false;
		start_ack_sel = 0u;
		built = false;
		delivered = false;
	}
	last_run_id = run_id;
	/* 本批的会话从这里开始“已验证”；之后的 START_GROUP 必须同 run。 */
	hello_verified = true;
	hello_run_id = run_id;

	mk_reply(&r, ITEST_RES_HELLO_ACK, f, ITEST_RES_PAYLOAD_MAX);
	/* 回执的五个字段与主核的 hello_mask() 同源（fill_hello_payload）。 */
	fill_hello_payload(&r, run_id);
	r.flags = ITEST_PAIR_BOUND ? 0u : ITEST_RES_F_NOT_BOUND;
	itest_res_frame_seal(&r);
	(void)itest_peer_res_send(&r);
}

static void send_start_ack(const struct itest_res_frame *f)
{
	start_ack.seq = f->seq; /* 回执原样回显请求的 seq，cpu1 靠它拒绝迟到帧 */
	start_ack.run_id = f->run_id;
	itest_res_frame_seal(&start_ack);
	(void)itest_peer_res_send(&start_ack);
}

/* 整组结论 → START_ACK 的 status 字节（enum itest_res_status）。
 * 负数错误码（1 个用例也没跑成）不能当成 PASS。 */
static uint8_t group_status_byte(int rc)
{
	switch (rc) {
	case ITEST_RUN_PASS:
		return ITEST_RES_PASS;
	case ITEST_RUN_FAIL:
		return ITEST_RES_FAIL;
	case ITEST_RUN_INCOMPLETE:
		/* 没跑全：既不是 PASS 也不是“跑了但错”。 */
		return ITEST_RES_SKIP;
	default:
		return ITEST_RES_NOT_RUN;
	}
}

/* 本父组在**最近一次整组快照**里的分数（PASS / FAIL 按**逻辑 case** 数）。
 *
 * 只读冻结后的快照：run_group_impl 在末尾调 itest_logic_freeze()，所以
 * 这里不可能把上一轮的数字冒充成这一轮的回执。group < 0 表示整批。
 * cases 是本核在该父组里的**执行端**条数（catalog 直接数，不靠累计量）。 */
static void group_totals(int group, uint32_t *pass, uint32_t *fail,
			 uint32_t *cases)
{
	uint32_t p = 0;
	uint32_t f = 0;
	uint32_t c = 0;

#if defined(ITEST_PEER_SECONDARY)
	/* 次核上没有逻辑快照：itest_logic_freeze() 在这里是空实现，snap_logical[]
	 * 永远是零初始化值 —— 而 ITEST_LOGIC_PASS 正好是 0，直接读它等于把“从没
	 * 跑过”报成“全部通过”。所以这两个数在这里只能是 0；本核的整组结论由
	 * START_ACK 的 status 字节（itest_run_group() 的三态）承载，不在这里冒充。 */
	ARG_UNUSED(p);
	ARG_UNUSED(f);
#else
	for (uint16_t i = 0; i < itest_logic_logical_count(); i++) {
		const struct itest_logical *l = itest_logic_logical(i);
		const struct itest_logic_logical_state *st;

		if (group >= 0 && (int)l->group != group) {
			continue;
		}
		st = itest_logic_logical_latest(i);
		if (st == NULL) {
			continue;
		}
		if (st->verdict == ITEST_LOGIC_PASS) {
			p++;
		} else if (st->verdict == ITEST_LOGIC_FAIL) {
			f++;
		}
	}
#endif
	for (uint16_t i = 0; i < itest_logic_case_count(); i++) {
		if (group < 0 || (int)itest_logic_case(i)->group == group) {
			c++;
		}
	}

	if (pass != NULL) {
		*pass = p;
	}
	if (fail != NULL) {
		*fail = f;
	}
	if (cases != NULL) {
		*cases = c;
	}
}

/* START_GROUP 的受理与执行。
 *
 * 受理条件（按顺序，全部不过就 NACK）：
 *   1. payload 严格 16 字节，且保留段 payload[3] 与 payload[8..15] 全为 0
 *      （itest_res_start_shape_ok）；
 *   2. 本批 HELLO 已验证且身份逐项匹配，帧的 run_id 与那个会话**同一个**
 *      （非零）；
 *   3. selector 能在本核 catalog 里解析成父组（0 = 整批）。
 *
 * 条件 1 必须在最前面：它同时盖住幂等路径（非法帧不许拿到缓存回执）
 * 和“arm / 取基线 / 跑组”三条侧效应。
 *
 * 幂等：同 (run_id, selector) 的重传只重发已定稿的回执，不重跑测试、
 * 不重新取数（`itest_run_last_totals()` 那类“读最近一次”的值不能重读）。
 */
static void handle_start(const struct itest_res_frame *f)
{
	uint16_t selector;
	uint8_t flags;
	uint32_t budget;
	uint32_t pass = 0;
	uint32_t fail = 0;
	uint32_t cases = 0;
	int group = -1;
	const char *what;
	bool ran_here;
	int status = 0;

	/* 形状门禁：严格 16 字节，且保留段（payload[3] 与 payload[8..15]）必须
	 * 全为 0（契约见 itest_res_proto.h）。必须在幂等判断 / arm / 取基线 /
	 * itest_run_group() **之前**拒掉 —— 一帧尾巴带垃圾的 START_GROUP 既不许
	 * 拿到缓存回执（那等于把非法帧当成本批的法定重传），也不许让对核开工。 */
	if (!itest_res_start_shape_ok(f)) {
		printk("[itest-cpu2] resync START rejected: shape/len=%u "
		       "res3=0x%02x res8..15=%02x%02x%02x%02x%02x%02x%02x%02x "
		       "(run %08x)\n",
		       (unsigned int)f->payload_len, (unsigned int)f->payload[3],
		       (unsigned int)f->payload[8], (unsigned int)f->payload[9],
		       (unsigned int)f->payload[10], (unsigned int)f->payload[11],
		       (unsigned int)f->payload[12], (unsigned int)f->payload[13],
		       (unsigned int)f->payload[14], (unsigned int)f->payload[15],
		       (unsigned int)f->run_id);
		send_ack(f, ITEST_RES_R_PROTO);
		return;
	}
	selector = itest_res_get_u16(&f->payload[0]);
	flags = f->payload[2];
	budget = itest_res_get_u32(&f->payload[4]);

	if (start_ack_ok && last_run_id == f->run_id &&
	    start_ack_sel == selector) {
		/* 重传的 START_GROUP：本批这个父组已经跑过（或正在跑），只重发
		 * 定稿回执，绝不重跑测试，也绝不重新取值。 */
		send_start_ack(f);
		return;
	}

	if (!hello_verified || hello_run_id == 0u ||
	    f->run_id != hello_run_id) {
		/* 未握手 / 错批：NACK，并作废会话 —— 下一批必须重新握手。 */
		printk("[itest-cpu2] resync START without a verified HELLO "
		       "session (run %08x) -> NACK\n", (unsigned int)f->run_id);
		hello_verified = false;
		hello_run_id = 0u;
		send_ack(f, ITEST_RES_R_PROTO);
		return;
	}

	/* selector -> 本核的可执行单元。0 是整批；非 0 必须在本核 catalog 里
	 * 解析得到 —— 解析不到不是“空批量”，是两份镜像的 catalog 不一致。 */
	if (selector == ITEST_RES_SEL_BATCH) {
		what = "all-local";
	} else {
		group = itest_logic_group_by_selector(selector);
		if (group < 0) {
			printk("[itest-cpu2] resync START selector 0x%04x is not in "
			       "this image's catalog -> NACK\n", selector);
			send_ack(f, ITEST_RES_R_PROTO);
			return;
		}
		what = itest_logic_group((uint16_t)group)->label;
	}

	last_run_id = f->run_id;
	sess_open = true;
	start_ack_ok = false;
	start_ack_sel = selector;
	built = false;
	delivered = false;
	res_n = 0;
	res_crc = 0;
	res_truncated = false;
	memset(res_counts, 0, sizeof(res_counts));

	/* 基线必须在跑之前取：之后所有增量都相对它。 */
	(void)itest_casecap_arm(f->run_id);

	ran_here = ((flags & ITEST_RES_F_NO_RUN) == 0u);
	if (ran_here) {
		/* CPU1 给的整组预算应当与本核 catalog 的父组预算同源。不一致
		 * 只可能是两份镜像的生成输入不同 —— 说出来，但不篡改本核预算。 */
		uint32_t own = (group >= 0) ?
			itest_logic_group_budget((uint16_t)group) : 0u;

		if (budget != 0u && own != 0u && own > budget) {
			printk("[itest-cpu2] resync budget %u ms < local %u ms "
			       "for '%s'\n", (unsigned int)budget,
			       (unsigned int)own, what);
		}
		printk("[itest-cpu2] resync start '%s' (selector 0x%04x, run "
		       "%08x)\n", what, selector, (unsigned int)f->run_id);
		status = itest_run_group(what);
		group_totals(group, &pass, &fail, &cases);
	}
	/* NO_RUN：本批一个用例也不跑（用例由 cpu1 的 controller 按 test-id
	 * 触发），所以回执里的三个数就是 0 —— 不读本核上一轮的累计值。 */

	memset(&start_ack, 0, sizeof(start_ack));
	start_ack.magic = ITEST_RES_MAGIC;
	start_ack.type = ITEST_RES_START_ACK;
	start_ack.payload_len = ITEST_RES_PAYLOAD_MAX;
	itest_res_put_u16(&start_ack.payload[0], selector);
	start_ack.payload[2] = flags;
	start_ack.payload[3] = ran_here ? group_status_byte(status) :
					 ITEST_RES_NOT_RUN;
	itest_res_put_u32(&start_ack.payload[4], pass);
	itest_res_put_u32(&start_ack.payload[8], fail);
	itest_res_put_u16(&start_ack.payload[12], (uint16_t)cases);
	start_ack_ok = true;
	send_start_ack(f);
}

static void build_table(void)
{
	bool truncated = false;

	res_n = itest_casecap_collect(res_tbl, ITEST_RES_AGG_MAX_CASES,
				      &truncated);
	res_truncated = truncated;
	memset(res_counts, 0, sizeof(res_counts));
	for (uint16_t i = 0; i < res_n; i++) {
		res_counts[res_tbl[i].rec.status]++;
	}
	res_crc = table_crc();
	built = true;
}

/* 分片回传。失败只影响"这批没送达"，绝不重跑测试：重发用的是同一张
 * 已定稿的表。 */
static int stream_table(uint32_t deadline)
{
	struct itest_res_frame f;

	memset(&f, 0, sizeof(f));
	f.magic = ITEST_RES_MAGIC;
	f.run_id = last_run_id;

	/* BEGIN */
	f.type = ITEST_RES_RESULT_BEGIN;
	f.seq = 1;
	f.payload_len = ITEST_RES_PAYLOAD_MAX;
	itest_res_put_u16(&f.payload[0], res_n);
	itest_res_put_u16(&f.payload[2], res_crc);
	itest_res_put_u32(&f.payload[4], counts_word());
	f.payload[8] = res_truncated ? ITEST_RES_F_TRUNCATED : 0u;
	if (xfer(&f, ITEST_RES_ACK, deadline, NULL) != 0) {
		return -ETIMEDOUT;
	}

	/* DATA：每帧两条。序号从 1 开始，重传保持不变。 */
	uint16_t idx = 0;
	uint16_t seq = 1;

	while (idx < res_n) {
		uint16_t n = (uint16_t)(res_n - idx);

		if (n > ITEST_RES_CASES_PER_FRAME) {
			n = ITEST_RES_CASES_PER_FRAME;
		}
		memset(f.payload, 0, sizeof(f.payload));
		for (uint16_t i = 0; i < n; i++) {
			const struct itest_res_case *rec = &res_tbl[idx + i].rec;
			uint8_t *p = &f.payload[i * ITEST_RES_RECORD_SIZE];

			itest_res_put_u32(&p[0], rec->case_id);
			p[4] = rec->status;
			p[5] = rec->flags;
			itest_res_put_u16(&p[6], rec->reason);
		}
		f.type = ITEST_RES_RESULT_DATA;
		f.seq = ++seq;
		f.payload_len = (uint16_t)(n * ITEST_RES_RECORD_SIZE);
		if (xfer(&f, ITEST_RES_ACK, deadline, NULL) != 0) {
			return -ETIMEDOUT;
		}
		idx = (uint16_t)(idx + n);
	}

	/* END */
	memset(f.payload, 0, sizeof(f.payload));
	f.type = ITEST_RES_RESULT_END;
	f.seq = ++seq;
	f.payload_len = ITEST_RES_PAYLOAD_MAX;
	itest_res_put_u16(&f.payload[0], res_n);
	itest_res_put_u16(&f.payload[2], res_crc);
	itest_res_put_u32(&f.payload[4], counts_word());
	f.payload[8] = res_truncated ? ITEST_RES_F_TRUNCATED : 0u;
	if (xfer(&f, ITEST_RES_ACK, deadline, NULL) != 0) {
		return -ETIMEDOUT;
	}

	printk("[itest-cpu2] resync sent %u case(s) pass=%u fail=%u skip=%u "
	       "notrun=%u%s\n", (unsigned int)res_n,
	       (unsigned int)res_counts[ITEST_RES_PASS],
	       (unsigned int)res_counts[ITEST_RES_FAIL],
	       (unsigned int)res_counts[ITEST_RES_SKIP],
	       (unsigned int)res_counts[ITEST_RES_NOT_RUN],
	       res_truncated ? " (truncated)" : "");
	return 0;
}

/* FINISH 的语义（幂等，但"送达"只在真的送达之后才成立）：
 *
 *   已送达(delivered)  只补 ACK。不重发整份结果、不重新采集、不重跑测试。
 *   未送达             从缓存的结果表整份重发（BEGIN + DATA* + END 的 seq
 *                      从 1 重新开始）。重发用的是 build_table() 定稿的那张表：
 *                      既不重跑用例，也不再读一次 casecap 快照。
 *   run_id 不符/无会话   回 NACK(R_PROTO)，不碰快照。
 *
 * 关键点：delivered 只在 stream_table() 返回 0（每一帧都被对核 ACK 过）时
 * 才置位。流在中途失败时若无条件置位，后续 FINISH 就只剩 ACK —— cpu1 永远
 * 收不齐结果，最后退化成"超时/INCOMPLETE"的空结论。
 */
static void handle_finish(const struct itest_res_frame *f)
{
	uint32_t deadline = k_uptime_get_32() + ITEST_RES_STREAM_BUDGET_MS;
	int rc;

	if (!sess_open || f->run_id != last_run_id) {
		send_ack(f, ITEST_RES_R_PROTO);
		return;
	}
	/* The controller keeps the bus busy while this core's per-item suites
	 * run; FINISH can arrive mid-suite.  Let the counters settle first. */
	itest_casecap_settle(300);
	if (!built) {
		build_table();
	}
	if (delivered) {
		/* 已经送达成定局：只补 ACK，不重发整份结果。 */
		send_ack(f, 0);
		return;
	}
	rc = stream_table(deadline);
	if (rc == 0) {
		delivered = true;
		return;
	}
	/* 没送达：delivered 保持 false，快照（res_tbl / res_counts / res_crc /
	 * built）原样保留，等下一次 FINISH（含对核的重传）整份重发。 */
	stat_stream_retry++;
	printk("[itest-cpu2] resync stream incomplete (%d), retry #%u; %u case(s) "
	       "kept, deferred=%u\n", rc, (unsigned int)stat_stream_retry,
	       (unsigned int)res_n, (unsigned int)stat_defer);
}

/* ABORT 的受理条件 —— 会话层唯一的校验点，直接收件箱与 deferred 环补出来的
 * 帧都经过 handle_abort()，两条分派路径因此语义完全一致：
 *
 *   有活动会话（sess_open）且这一帧指的正是当前批（run_id == last_run_id）。
 *
 * 为什么必须比 run_id：cpu1 的 ABORT 是 fire-and-forget（只发一帧、不等回执），
 * 而新旧两批的帧排在同一个收件箱里，ABORT 还可能被 deferred 环押后几十毫秒
 * 才被处理。若按"收到 ABORT 就收口"处理，旧批的 ABORT 会正好落在新会话
 * 建立**之后**：实测 run42 的 ABORT 打在 run43 的 HELLO/START 窗口里，
 * sess_open 1->0、disarm +1，紧接着 run43 的 FINISH 只拿到 NACK(-EPROTO)，
 * 结果是 0/5。
 *
 * 校验必须按处理时刻判、而不是在 res_stray 里按到达时刻判：挂起期间新会话
 * 可能已经建立（那时 last_run_id 已变，旧帧自然不再匹配），而本轮自己的
 * ABORT 仍是匹配的 —— 它必须能等到结果流退出后再收口，否则会与正在发送的
 * 快照（res_tbl / res_crc / built）抢状态。
 *
 * 不受理时**安全忽略**（不回 NACK）：ABORT 没有等待回执的一方，多回一帧
 * 只会给深度 1 通道添噪声，还可能被正在停等的一方看到；"不改任何状态"
 * 本身就是最安全的答复。于是下面四类 ABORT 全部无副作用：旧批、未来批、
 * 未知批、以及会话已收口后的重复 ABORT。
 *
 * 不变量：casecap 快照 armed 与 sess_open 一一对应 —— 只有 handle_start
 * （置 true + arm）与 handle_hello / handle_abort（置 false + disarm）动它们，
 * 所以"没有活动会话"时不可能存在需要释放的快照，重复 ABORT 也就天然幂等。
 */
static bool abort_accepted(const struct itest_res_frame *f)
{
	return sess_open && (f->run_id == last_run_id);
}

static void handle_abort(const struct itest_res_frame *f)
{
	if (!abort_accepted(f)) {
		/* 旧批 / 未来批 / 未知批 / 已收口批：不碰快照、不动会话、不回帧。 */
		stat_abort_ignored++;
		printk("[itest-cpu2] resync abort run %08x ignored #%u (session %s, "
		       "cur %08x)\n", (unsigned int)f->run_id,
		       (unsigned int)stat_abort_ignored,
		       sess_open ? "open" : "closed",
		       (unsigned int)last_run_id);
		return;
	}

	/* 唯一一处释放快照的地方：disarm 至多一次（下面把 sess_open 清零，重复
	 * ABORT 与旧批 ABORT 都过不了上面的受理条件），也不会把状态带进下一会话
	 * —— 下一会话的 HELLO/START 各自重新 arm。 */
	itest_casecap_disarm();
	sess_open = false;
	start_ack_ok = false;
	start_ack_sel = 0u;
	built = false;
	delivered = false;
	/* ABORT 是“本批作废”的最终声明：已验证的 HELLO 会话一并清掉，
	 * 下一个 START 必须重新握手（不能拿旧批的身份继续开工）。 */
	hello_verified = false;
	hello_run_id = 0u;
	stat_abort_ok++;
	printk("[itest-cpu2] resync abort (run %08x) #%u\n",
	       (unsigned int)f->run_id, (unsigned int)stat_abort_ok);
}

/* 唯一的会话入口：收件箱里直接取到的帧与 deferred 环里补出来的帧都走这里，
 * 两边的语义与幂等规则因此完全一致。 */
static void resync_dispatch(struct itest_res_frame *f)
{
	switch (f->type) {
	case ITEST_RES_HELLO:
		handle_hello(f);
		break;
	case ITEST_RES_START_GROUP:
		handle_start(f);
		break;
	case ITEST_RES_FINISH:
		handle_finish(f);
		break;
	case ITEST_RES_ABORT:
		handle_abort(f);
		break;
	case ITEST_RES_ACK:
	case ITEST_RES_NACK:
		/* 本核主动流式发送时才等它；走到这里说明是迟到回执。 */
		stat_stale++;
		break;
	default:
		send_ack(f, ITEST_RES_R_PROTO);
		break;
	}
}

static void resync_worker(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	for (;;) {
		struct itest_res_frame f;

		/* 先清 deferred：它们是本线程在等旧会话 ACK 期间收下的新会话
		 * 边界帧，顺序即到达顺序。环只由本线程写，所以这里不需要锁；
		 * 也不能把这一步放到 k_msgq_get 之后 —— 那会把新会话的 HELLO
		 * 埋在收件箱里，让停等循环再多吞一帧。 */
		if (res_defer_pop(&f)) {
			resync_dispatch(&f);
			continue;
		}
		if (k_msgq_get(&itest_res_q, &f, K_FOREVER) != 0) {
			continue;
		}
		if (f.magic != ITEST_RES_MAGIC) {
			continue;
		}
		if (f.payload_len > ITEST_RES_PAYLOAD_MAX) {
			continue;
		}
		if (itest_res_frame_crc(&f) != f.crc16) {
			stat_bad_crc++;
			continue;
		}
		resync_dispatch(&f);
	}
}

static K_THREAD_STACK_DEFINE(resync_stack, 4096);
static struct k_thread resync_td;
static int resync_started;

int itest_rsync_init_secondary(void)
{
	int rc;

	if (resync_started) {
		return 0;
	}
	rc = rsync_bind();
	if (rc != 0) {
		printk("[itest-cpu2] result channel unavailable: %d\n", rc);
		return rc;
	}
	k_thread_create(&resync_td, resync_stack,
			K_THREAD_STACK_SIZEOF(resync_stack), resync_worker,
			NULL, NULL, NULL, K_PRIO_PREEMPT(9), 0, K_NO_WAIT);
	k_thread_name_set(&resync_td, "itest_res");
	resync_started = 1;
	return 0;
}

#endif /* ITEST_PEER_SECONDARY */
