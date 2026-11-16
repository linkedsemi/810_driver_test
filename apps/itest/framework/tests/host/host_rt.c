/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归底座。三件事：
 *   1. 最小内核替身（消息队列 / 线程 / 毫秒时钟 / printk），让
 *      core/itest_rsync.c 原样编译；
 *   2. 把主核与次核两个状态机接起来：itest_peer_res_send() 按调用者线程判
 *      方向，把帧放进对端真实的接收队列；
 *   3. 丢帧注入与连线追踪，供 rsync_finish_host.c 断言。
 *
 * 线程假设（只有这一条）：主核半边由测试主线程驱动，次核半边跑在它自己的
 * resync 工作线程里 —— 与板上"cpu1 主控 / cpu2 工作线程应答"的形态一致。
 */
#include "host_rt.h"

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "itest_casecap.h"
#include "itest_pair.h"
#include "itest_peer.h"
#include "itest_run.h"
#include "itest_rsync.h"
#include "zephyr/kernel.h"

/* 与 core/itest_rsync.c 同一份兜底：没有生成文件时按“未绑定”处理。
 * 主机套件用 -DITEST_PAIR_IDENTITY_FILE 注入非零身份（见 run.sh），这样
 * HELLO 的身份校验在主机上才真的是“非零对非零”。 */
#ifndef ITEST_ASSEMBLY_DIGEST
#define ITEST_ASSEMBLY_DIGEST 0u
#endif

struct host_counts host_counts;
bool host_verbose;

/* 两条接收队列都是固件对象（K_MSGQ_DEFINE 展开成外部链接的 struct k_msgq）。
 * 主核那份在编译期被改名成 host_primary_res_q，见 run.sh。 */
extern struct k_msgq itest_res_q;
extern struct k_msgq host_primary_res_q;

static pthread_t primary_tid;

void host_rt_init(void)
{
	primary_tid = pthread_self();
}

/* ------------------------------------------------------------- 毫秒时钟 */

static int64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

uint32_t k_uptime_get_32(void)
{
	return (uint32_t)now_ms();
}

int32_t k_msleep(int32_t ms)
{
	struct timespec ts = {
		.tv_sec = ms / 1000,
		.tv_nsec = (long)(ms % 1000) * 1000000L,
	};

	if (ms > 0) {
		(void)nanosleep(&ts, NULL);
	}
	return 0;
}

void printk(const char *fmt, ...)
{
	va_list ap;

	if (!host_verbose) {
		return;
	}
	va_start(ap, fmt);
	(void)vfprintf(stdout, fmt, ap);
	va_end(ap);
}

/* ------------------------------------------------------------- 消息队列 */

int k_msgq_put(struct k_msgq *q, const void *data, int32_t timeout_ms)
{
	int64_t deadline = now_ms() + (timeout_ms > 0 ? timeout_ms : 0);

	pthread_mutex_lock(&q->lock);
	while (q->used == q->max_msgs) {
		struct timespec ts;
		int64_t left;

		if (timeout_ms == K_NO_WAIT) {
			pthread_mutex_unlock(&q->lock);
			/* 与 Zephyr 的"不等就满则丢"同语义。 */
			return -ENOMSG;
		}
		left = (timeout_ms > 0) ? (deadline - now_ms()) : 1;
		if (timeout_ms > 0 && left <= 0) {
			pthread_mutex_unlock(&q->lock);
			return -EAGAIN;
		}
		ts.tv_sec = (time_t)((now_ms() + left) / 1000);
		ts.tv_nsec = (long)(((now_ms() + left) % 1000) * 1000000);
		if (timeout_ms > 0) {
			(void)pthread_cond_timedwait(&q->cond, &q->lock, &ts);
		} else {
			(void)pthread_cond_wait(&q->cond, &q->lock);
		}
	}
	memcpy(q->storage + ((q->head + q->used) % q->max_msgs) * q->msg_size,
	       data, q->msg_size);
	q->used++;
	pthread_cond_signal(&q->cond);
	pthread_mutex_unlock(&q->lock);
	return 0;
}

int k_msgq_get(struct k_msgq *q, void *data, int32_t timeout_ms)
{
	int64_t deadline = now_ms() + (timeout_ms > 0 ? timeout_ms : 0);

	pthread_mutex_lock(&q->lock);
	while (q->used == 0) {
		struct timespec ts;
		int64_t left;

		if (timeout_ms == K_NO_WAIT) {
			pthread_mutex_unlock(&q->lock);
			return -EAGAIN;
		}
		left = (timeout_ms > 0) ? (deadline - now_ms()) : 1;
		if (timeout_ms > 0 && left <= 0) {
			pthread_mutex_unlock(&q->lock);
			return -EAGAIN;
		}
		ts.tv_sec = (time_t)((now_ms() + left) / 1000);
		ts.tv_nsec = (long)(((now_ms() + left) % 1000) * 1000000);
		if (timeout_ms > 0) {
			(void)pthread_cond_timedwait(&q->cond, &q->lock, &ts);
		} else {
			(void)pthread_cond_wait(&q->cond, &q->lock);
		}
	}
	memcpy(data, q->storage + q->head * q->msg_size, q->msg_size);
	q->head = (q->head + 1) % q->max_msgs;
	q->used--;
	pthread_cond_signal(&q->cond);
	pthread_mutex_unlock(&q->lock);
	return 0;
}

/* ----------------------------------------------------------------- 线程 */

struct host_trampoline {
	k_thread_entry_t entry;
	void *p1, *p2, *p3;
};

static void *host_thread_main(void *arg)
{
	struct host_trampoline t = *(struct host_trampoline *)arg;

	free(arg);
	t.entry(t.p1, t.p2, t.p3);
	return NULL;
}

k_tid_t k_thread_create(struct k_thread *thr, void *stack, size_t stack_size,
			k_thread_entry_t entry, void *p1, void *p2, void *p3,
			int prio, uint32_t options, int32_t delay_ms)
{
	struct host_trampoline *t = calloc(1, sizeof(*t));
	pthread_attr_t attr;

	ARG_UNUSED(stack);
	ARG_UNUSED(stack_size);
	ARG_UNUSED(prio);
	ARG_UNUSED(options);
	ARG_UNUSED(delay_ms);
	if (t == NULL) {
		return NULL;
	}
	t->entry = entry;
	t->p1 = p1;
	t->p2 = p2;
	t->p3 = p3;
	pthread_attr_init(&attr);
	(void)pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	if (pthread_create(&thr->tid, &attr, host_thread_main, t) != 0) {
		free(t);
		pthread_attr_destroy(&attr);
		return NULL;
	}
	pthread_attr_destroy(&attr);
	thr->started = true;
	return thr;
}

int k_thread_name_set(struct k_thread *thr, const char *name)
{
	ARG_UNUSED(thr);
	ARG_UNUSED(name);
	return 0;
}

/* ------------------------------------------------------- 连线追踪/丢帧 */

static struct host_trace_ent trace[HOST_TRACE_DEPTH];
static unsigned trace_n;
static pthread_mutex_t trace_lock = PTHREAD_MUTEX_INITIALIZER;

static struct {
	bool on;
	uint8_t dir;
	uint8_t type;
	uint16_t seq;
	unsigned left; /* 0 = 不限次数（host_drop_frame），1 = 只丢下一次 */
} drop_rule;

/* 毒化规则：与丢帧规则同形，但改的是帧本身（宽度 / 摘要 / 单字节）。它必须
 * 在 trace_push() 之前生效，否则 trace 里记的就不是真正上线的那一帧。 */
static struct {
	bool on;
	uint8_t dir;
	uint8_t type;
	int payload_len;     /* < 0 = 不改 */
	uint32_t digest_xor; /* 0  = 不改 */
	int at;              /* < 0 = 不改单字节 */
	uint8_t byte_xor;    /* payload[at] ^= byte_xor */
	unsigned left;       /* 0 = 不限次数，1 = 只毒下一次 */
} poison_rule;

void host_trace_reset(void)
{
	pthread_mutex_lock(&trace_lock);
	trace_n = 0;
	pthread_mutex_unlock(&trace_lock);
}

unsigned host_trace_len(void)
{
	unsigned n;

	pthread_mutex_lock(&trace_lock);
	n = trace_n;
	pthread_mutex_unlock(&trace_lock);
	return n;
}

const struct host_trace_ent *host_trace_at(unsigned i)
{
	const struct host_trace_ent *e = NULL;

	pthread_mutex_lock(&trace_lock);
	if (i < trace_n) {
		e = &trace[i];
	}
	pthread_mutex_unlock(&trace_lock);
	return e;
}

unsigned host_trace_count(uint8_t dir, uint8_t type, uint16_t seq)
{
	unsigned n = 0;

	pthread_mutex_lock(&trace_lock);
	for (unsigned i = 0; i < trace_n; i++) {
		if (trace[i].dir != dir || trace[i].type != type) {
			continue;
		}
		if (seq != 0xFFFFu && trace[i].seq != seq) {
			continue;
		}
		n++;
	}
	pthread_mutex_unlock(&trace_lock);
	return n;
}

unsigned host_trace_dropped(uint8_t dir, uint8_t type, uint16_t seq)
{
	unsigned n = 0;

	pthread_mutex_lock(&trace_lock);
	for (unsigned i = 0; i < trace_n; i++) {
		if (!trace[i].dropped || trace[i].dir != dir ||
		    trace[i].type != type) {
			continue;
		}
		if (seq != 0xFFFFu && trace[i].seq != seq) {
			continue;
		}
		n++;
	}
	pthread_mutex_unlock(&trace_lock);
	return n;
}

unsigned host_trace_results(uint8_t dir)
{
	unsigned n = 0;

	pthread_mutex_lock(&trace_lock);
	for (unsigned i = 0; i < trace_n; i++) {
		if (trace[i].dir != dir) {
			continue;
		}
		if (trace[i].type == ITEST_RES_RESULT_BEGIN ||
		    trace[i].type == ITEST_RES_RESULT_DATA ||
		    trace[i].type == ITEST_RES_RESULT_END) {
			n++;
		}
	}
	pthread_mutex_unlock(&trace_lock);
	return n;
}

static void trace_push(uint8_t dir, const struct itest_res_frame *f, bool dropped)
{
	pthread_mutex_lock(&trace_lock);
	if (trace_n < HOST_TRACE_DEPTH) {
		trace[trace_n].dir = dir;
		trace[trace_n].type = f->type;
		trace[trace_n].dropped = dropped;
		trace[trace_n].seq = f->seq;
		trace[trace_n].run_id = f->run_id;
		trace[trace_n].payload_len = f->payload_len;
		/* reason 只在 NACK 里有意义：payload[0..1]。 */
		trace[trace_n].reason =
			(f->type == ITEST_RES_NACK) ?
				itest_res_get_u16(&f->payload[0]) : 0u;
		trace_n++;
	}
	pthread_mutex_unlock(&trace_lock);
}

uint16_t host_trace_nack_reason(uint8_t dir, uint16_t seq)
{
	uint16_t reason = 0xFFFFu;

	pthread_mutex_lock(&trace_lock);
	for (unsigned i = trace_n; i > 0u; i--) {
		const struct host_trace_ent *e = &trace[i - 1u];

		/* 同 seq 的 ACK 与 NACK 会同时存在（重传后的好回执）：以**最后
		 * 一帧 NACK** 为准，所以从后往前找 NACK。 */
		if (e->dir != dir || e->type != ITEST_RES_NACK ||
		    e->seq != seq) {
			continue;
		}
		reason = e->reason;
		break;
	}
	pthread_mutex_unlock(&trace_lock);
	return reason;
}

void host_drop_frame(uint8_t dir, uint8_t type, uint16_t seq)
{
	drop_rule.on = true;
	drop_rule.dir = dir;
	drop_rule.type = type;
	drop_rule.seq = seq;
	drop_rule.left = 0;
}

void host_drop_next(uint8_t dir, uint8_t type, uint16_t seq)
{
	drop_rule.on = true;
	drop_rule.dir = dir;
	drop_rule.type = type;
	drop_rule.seq = seq;
	drop_rule.left = 1;
}

void host_drop_clear(void)
{
	drop_rule.on = false;
	drop_rule.left = 0;
}

static void poison_arm(uint8_t dir, uint8_t type, int payload_len,
		       uint32_t digest_xor, int at, uint8_t byte_xor,
		       unsigned left)
{
	poison_rule.on = true;
	poison_rule.dir = dir;
	poison_rule.type = type;
	poison_rule.payload_len = payload_len;
	poison_rule.digest_xor = digest_xor;
	poison_rule.at = at;
	poison_rule.byte_xor = byte_xor;
	poison_rule.left = left;
}

void host_poison_next(uint8_t dir, uint8_t type, int payload_len,
		      uint32_t digest_xor)
{
	poison_arm(dir, type, payload_len, digest_xor, -1, 0u, 1u);
}

void host_poison_frame(uint8_t dir, uint8_t type, int payload_len,
		       uint32_t digest_xor)
{
	poison_arm(dir, type, payload_len, digest_xor, -1, 0u, 0u);
}

void host_poison_xor_byte_next(uint8_t dir, uint8_t type, unsigned at,
			       uint8_t mask)
{
	poison_arm(dir, type, -1, 0u, (int)at, mask, 1u);
}

void host_poison_clear(void)
{
	poison_rule.on = false;
	poison_rule.left = 0;
}

static bool poison_match(uint8_t dir, struct itest_res_frame *f)
{
	if (!poison_rule.on || poison_rule.dir != dir ||
	    poison_rule.type != f->type) {
		return false;
	}
	if (poison_rule.left != 0u) {
		poison_rule.left--;
		if (poison_rule.left == 0u) {
			poison_rule.on = false;
		}
	}
	if (poison_rule.payload_len >= 0) {
		f->payload_len = (uint16_t)poison_rule.payload_len;
	}
	if (poison_rule.digest_xor != 0u) {
		itest_res_put_u32(&f->payload[4],
				  itest_res_get_u32(&f->payload[4]) ^
					  poison_rule.digest_xor);
	}
	if (poison_rule.at >= 0 &&
	    (unsigned)poison_rule.at < ITEST_RES_PAYLOAD_MAX) {
		f->payload[poison_rule.at] ^= poison_rule.byte_xor;
	}
	/* 重新封 CRC：对端必须把它当成"格式合法但内容/宽度不对"，而不是坏帧。 */
	itest_res_frame_seal(f);
	return true;
}

static bool drop_match(uint8_t dir, const struct itest_res_frame *f)
{
	if (!drop_rule.on || drop_rule.dir != dir || drop_rule.type != f->type ||
	    drop_rule.seq != f->seq) {
		return false;
	}
	if (drop_rule.left != 0u) {
		drop_rule.left--;
		if (drop_rule.left == 0u) {
			drop_rule.on = false; /* 一次性规则：用过就关 */
		}
	}
	return true;
}

/* ------------------------------------------------------------- 连线 */

static void deliver(uint8_t dir, const struct itest_res_frame *f)
{
	struct k_msgq *inbox = (dir == HOST_DIR_P2S) ? &itest_res_q
						    : &host_primary_res_q;

	/* 与板上 ISR 的"满了就丢最新"一致：对端会重传。 */
	(void)k_msgq_put(inbox, f, K_NO_WAIT);
}

/* ---------------------------------------------- 合法帧构造 / 原始注入 */

void host_build_hello(struct itest_res_frame *f, uint16_t seq, uint32_t run_id)
{
	memset(f, 0, sizeof(*f));
	f->magic = ITEST_RES_MAGIC;
	f->type = ITEST_RES_HELLO;
	f->seq = seq;
	f->run_id = run_id;
	f->payload_len = ITEST_RES_PAYLOAD_MAX; /* 严格 16 字节 */
	/* 与 core/itest_rsync.c 的 fill_hello_payload() 同源：登记身份（pair id
	 * 哈希及其低 16 位）、装配摘要、协议版本、run_id 回显。手工填 0 会造出
	 * 一帧“另一份镜像”的 HELLO，那正是被拒绝的那一类。 */
	itest_res_put_u32(&f->payload[0], (uint32_t)ITEST_PAIR_ID_HASH);
	itest_res_put_u32(&f->payload[4], (uint32_t)ITEST_ASSEMBLY_DIGEST);
	itest_res_put_u16(&f->payload[8], (uint16_t)ITEST_RES_PROTO_VERSION);
	itest_res_put_u16(&f->payload[10],
			  (uint16_t)((uint32_t)ITEST_PAIR_ID_HASH & 0xFFFFu));
	itest_res_put_u32(&f->payload[12], run_id);
	itest_res_frame_seal(f);
}

void host_build_start(struct itest_res_frame *f, uint16_t selector, uint8_t flags,
		      uint16_t seq, uint32_t run_id)
{
	memset(f, 0, sizeof(*f));
	f->magic = ITEST_RES_MAGIC;
	f->type = ITEST_RES_START_GROUP;
	f->seq = seq;
	f->run_id = run_id;
	f->payload_len = ITEST_RES_PAYLOAD_MAX; /* 严格 16 字节 */
	/* selector@0 flags@2 reserved@3 budget@4 reserved@8..15
	 * （见 itest_res_proto.h）：保留段全 0 才是合法帧。 */
	itest_res_put_u16(&f->payload[0], selector);
	f->payload[2] = flags;
	itest_res_frame_seal(f);
}

void host_frame_xor_byte(struct itest_res_frame *f, unsigned at, uint8_t mask)
{
	if (f == NULL || at >= ITEST_RES_PAYLOAD_MAX) {
		return;
	}
	f->payload[at] ^= mask;
	/* 重新封 CRC：对端必须把它当成“格式合法、内容不同”，而不是坏帧。 */
	itest_res_frame_seal(f);
}

void host_inject_to_secondary(const struct itest_res_frame *f)
{
	trace_push(HOST_DIR_P2S, f, false);
	/* 收件箱满则丢最新的（与板上 ISR 同语义）。 */
	(void)k_msgq_put(&itest_res_q, f, K_NO_WAIT);
}

void host_inject_to_primary(const struct itest_res_frame *f)
{
	trace_push(HOST_DIR_S2P, f, false);
	(void)k_msgq_put(&host_primary_res_q, f, K_NO_WAIT);
}

int itest_peer_res_send(const struct itest_res_frame *f)
{
	/* 毒化改的是"上线的帧"，所以先拷一份本地副本再动它 —— 发送方的
	 * 原帧（与它的 seq/type 记账）不受影响。 */
	struct itest_res_frame wire = *f;
	uint8_t dir = pthread_equal(pthread_self(), primary_tid) != 0
			      ? HOST_DIR_P2S
			      : HOST_DIR_S2P;
	bool dropped;

	(void)poison_match(dir, &wire);
	dropped = drop_match(dir, &wire);

	if (dir == HOST_DIR_P2S) {
		host_counts.frames_p2s++;
	} else {
		host_counts.frames_s2p++;
	}
	trace_push(dir, &wire, dropped);
	if (dropped) {
		host_counts.dropped++;
		return 0; /* 发送方看到"发出去了"，对端没收到：正是丢帧 */
	}
	deliver(dir, &wire);
	return 0;
}

void host_post_to_secondary(uint8_t type, uint16_t seq, uint32_t run_id)
{
	struct itest_res_frame f;

	memset(&f, 0, sizeof(f));
	f.magic = ITEST_RES_MAGIC;
	f.type = type;
	f.seq = seq;
	f.run_id = run_id;
	itest_res_frame_seal(&f);
	trace_push(HOST_DIR_P2S, &f, false);
	(void)k_msgq_put(&itest_res_q, &f, K_NO_WAIT);
}

void host_post_to_primary(uint8_t type, uint16_t seq, uint32_t run_id)
{
	struct itest_res_frame f;

	memset(&f, 0, sizeof(f));
	f.magic = ITEST_RES_MAGIC;
	f.type = type;
	f.seq = seq;
	f.run_id = run_id;
	itest_res_frame_seal(&f);
	trace_push(HOST_DIR_S2P, &f, false);
	(void)k_msgq_put(&host_primary_res_q, &f, K_NO_WAIT);
}

void host_post_hello_to_secondary(uint16_t seq, uint32_t run_id)
{
	struct itest_res_frame f;

	host_build_hello(&f, seq, run_id);
	host_inject_to_secondary(&f);
}

void host_post_start_to_secondary(uint16_t selector, uint8_t flags, uint16_t seq,
				  uint32_t run_id)
{
	struct itest_res_frame f;

	host_build_start(&f, selector, flags, seq, run_id);
	host_inject_to_secondary(&f);
}

void host_post_hello_raw_to_secondary(uint16_t seq, uint32_t run_id,
				      uint16_t payload_len)
{
	struct itest_res_frame f;

	/* 内容照合法帧填，只把宽度换成调用方要的那个值：这样对端看到的是
	 * “16 字节以外的 HELLO”，而不是一帧空 payload。 */
	host_build_hello(&f, seq, run_id);
	f.payload_len = payload_len;
	itest_res_frame_seal(&f);
	host_inject_to_secondary(&f);
}

void host_post_start_raw_to_secondary(uint16_t selector, uint8_t flags,
				      uint16_t seq, uint32_t run_id,
				      uint16_t payload_len)
{
	struct itest_res_frame f;

	host_build_start(&f, selector, flags, seq, run_id);
	f.payload_len = payload_len;
	itest_res_frame_seal(&f);
	host_inject_to_secondary(&f);
}

void host_post_ack_raw_to_secondary(uint8_t type, uint16_t seq, uint32_t run_id,
				    uint16_t payload_len)
{
	struct itest_res_frame f;

	memset(&f, 0, sizeof(f));
	f.magic = ITEST_RES_MAGIC;
	f.type = type;
	f.seq = seq;
	f.run_id = run_id;
	if (type == ITEST_RES_NACK) {
		/* NACK 是唯一带非空 payload 的回执（2 字节 reason）。 */
		itest_res_put_u16(&f.payload[0], ITEST_RES_R_PROTO);
	}
	f.payload_len = payload_len;
	itest_res_frame_seal(&f);
	trace_push(HOST_DIR_P2S, &f, false);
	(void)k_msgq_put(&itest_res_q, &f, K_NO_WAIT);
}

unsigned host_drain_primary_inbox(void)
{
	struct itest_res_frame f;
	unsigned n = 0;

	while (k_msgq_get(&host_primary_res_q, &f, K_NO_WAIT) == 0) {
		n++;
	}
	return n;
}

/* 次核不认识这个类型（固件里 default 分支回 NACK），用来做队列栅栏。 */
#define HOST_FENCE_TYPE 0x7Fu

bool host_fence(unsigned timeout_ms)
{
	int64_t end = now_ms() + (int64_t)timeout_ms;

	while (now_ms() < end) {
		static uint16_t fence_seq = 0xF000u;
		uint16_t seq = fence_seq++;
		int64_t slice = now_ms() + 200;

		/* 收件箱是满则丢最新的（与板上 ISR 同语义），丢了的栅栏自己重投。 */
		host_post_to_secondary(HOST_FENCE_TYPE, seq, 0xFEEFu);
		while (now_ms() < slice) {
			if (host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, seq) >= 1) {
				return true;
			}
			k_msleep(5);
		}
	}
	if (host_verbose) {
		printf("    fence timeout: s2p inbox used=%zu\n",
		       itest_res_q.used);
	}
	return false;
}

void itest_peer_res_set_handler(itest_peer_res_cb_t cb)
{
	/* 两条队列直接相连，ISR 那一层不需要；留着是为了满足固件里的注册点。 */
	ARG_UNUSED(cb);
}

int itest_peer_ctrl_init(void)
{
	return 0;
}

/* ------------------------------------------------------- 固件外部依赖替身 */

/* 5 条定稿的结果记录：4 PASS + 1 SKIP。transport 完整、有真结论、没有 FAIL，
 * 正确判定是 PASS —— 重发之后仍然是这 5 条（不重复、不缺片）才算对。 */
const struct itest_casecap_entry host_casecap_tbl[] = {
	{ .rec = { .case_id = 0x1001u, .status = ITEST_RES_PASS, .flags = 0,
		   .reason = ITEST_RES_R_NONE }, .suite = "host_s", .test = "a" },
	{ .rec = { .case_id = 0x1002u, .status = ITEST_RES_PASS, .flags = 0,
		   .reason = ITEST_RES_R_NONE }, .suite = "host_s", .test = "b" },
	{ .rec = { .case_id = 0x1003u, .status = ITEST_RES_PASS, .flags = 0,
		   .reason = ITEST_RES_R_NONE }, .suite = "host_s", .test = "c" },
	{ .rec = { .case_id = 0x1004u, .status = ITEST_RES_SKIP, .flags = 0,
		   .reason = ITEST_RES_R_SKIPPED }, .suite = "host_s", .test = "d" },
	{ .rec = { .case_id = 0x1005u, .status = ITEST_RES_PASS, .flags = 0,
		   .reason = ITEST_RES_R_NONE }, .suite = "host_s", .test = "e" },
};

const unsigned host_casecap_n = sizeof(host_casecap_tbl) / sizeof(host_casecap_tbl[0]);

int itest_casecap_arm(uint32_t run_id)
{
	ARG_UNUSED(run_id);
	host_counts.casecap_arm++;
	return 0;
}

uint16_t itest_casecap_collect(struct itest_casecap_entry *out, uint16_t max,
			       bool *truncated)
{
	uint16_t n = (uint16_t)host_casecap_n;

	host_counts.casecap_collect++;
	if (n > max) {
		n = max;
		*truncated = true;
	} else {
		*truncated = false;
	}
	memcpy(out, host_casecap_tbl, (size_t)n * sizeof(out[0]));
	return n;
}

void itest_casecap_disarm(void)
{
	host_counts.casecap_disarm++;
}

uint32_t itest_casecap_registered_tests(void)
{
	return (uint32_t)host_casecap_n;
}

int itest_run_group(const char *group)
{
	ARG_UNUSED(group);
	host_counts.run_group++;
	return 0;
}

void itest_run_last_totals(uint32_t *pass, uint32_t *fail, int *suites)
{
	if (pass != NULL) {
		*pass = 4u;
	}
	if (fail != NULL) {
		*fail = 0u;
	}
	if (suites != NULL) {
		*suites = 1;
	}
}
