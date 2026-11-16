/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归（超时锁存后的远端绕过）的运行时替身。
 *
 * 这里没有第二份被测逻辑：门禁、peer 请求/应答筒、结果面 START_GROUP 发送、
 * deadline 监督线程全部来自真实源文件
 *   core/itest_gate.c / core/itest_peer.c / core/itest_rsync.c /
 *   core/itest_watchdog.c
 * 本文件只提供它们的外部世界 —— 内核面（时钟/线程/队列/信号量/printk）、
 * 平台面（port caps 里的共享握手块地址）、以及一条 mbox 通道的另一端。
 *
 * 通道另一端（fixture 里的“对核”）按协议回执：
 *   ICTL START / TARGET_STATS / RESET_INFO ...  -> MODE_ACK（带 status/arg0/载荷）
 *   ITRM START_GROUP                    -> START_ACK（带 pass/fail/suites/status）
 * 于是“请求成功返回”与“帧真的上了通道”两件事都能被断言，而“被门禁拒掉”
 * 时两个计数都不许动 —— 那正是任务 29 要封住的那条路。
 */
#include "latch_rt.h"

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

#include "itest_peer.h"
#include "itest_res_proto.h"
#include "port.h"

#include <zephyr/drivers/mbox.h>
#include <zephyr/kernel.h>

/* ----------------------------------------------------------------- 时钟 */

static int64_t host_now_ms(void)
{
	struct timespec ts;

	(void)clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

uint32_t k_uptime_get_32(void)
{
	return (uint32_t)host_now_ms();
}

int32_t k_msleep(int32_t ms)
{
	struct timespec req;

	if (ms <= 0) {
		return 0;
	}
	req.tv_sec = ms / 1000;
	req.tv_nsec = (long)(ms % 1000) * 1000000L;
	while (nanosleep(&req, &req) != 0 && errno == EINTR) {
	}
	return 0;
}

/* ----------------------------------------------------------------- 日志 */

#define HLOG_LINES 800
#define HLOG_TEXT 200

struct host_log_line {
	char text[HLOG_TEXT];
};

static struct host_log_line hlog[HLOG_LINES];
static int hlog_n;
/* 监督线程与测试线程会同时 printk（RESET REQUIRED 就是这么来的）。 */
static pthread_mutex_t hlog_lock = PTHREAD_MUTEX_INITIALIZER;

void printk(const char *fmt, ...)
{
	char buf[HLOG_TEXT];
	va_list ap;

	va_start(ap, fmt);
	(void)vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);

	pthread_mutex_lock(&hlog_lock);
	if (hlog_n < HLOG_LINES) {
		(void)snprintf(hlog[hlog_n].text, HLOG_TEXT, "%s", buf);
		hlog_n++;
	}
	pthread_mutex_unlock(&hlog_lock);

	if (getenv("HOST_VERBOSE") != NULL) {
		printf("%s", buf);
	}
}

void host_log_reset(void)
{
	pthread_mutex_lock(&hlog_lock);
	hlog_n = 0;
	pthread_mutex_unlock(&hlog_lock);
}

const char *host_log_find_last(const char *needle)
{
	const char *hit = NULL;

	pthread_mutex_lock(&hlog_lock);
	for (int i = hlog_n - 1; i >= 0; i--) {
		if (strstr(hlog[i].text, needle) != NULL) {
			hit = hlog[i].text;
			break;
		}
	}
	pthread_mutex_unlock(&hlog_lock);
	return hit;
}

bool host_log_has(const char *needle)
{
	return host_log_find_last(needle) != NULL;
}

void host_log_dump(void)
{
	pthread_mutex_lock(&hlog_lock);
	for (int i = 0; i < hlog_n; i++) {
		printf("    %s", hlog[i].text);
	}
	pthread_mutex_unlock(&hlog_lock);
}

/* ----------------------------------------------------------------- 线程 */

struct host_thread_arg {
	k_thread_entry_t entry;
	void *p1;
	void *p2;
	void *p3;
};

static void *host_thread_tramp(void *p)
{
	struct host_thread_arg *a = (struct host_thread_arg *)p;

	a->entry(a->p1, a->p2, a->p3);
	free(a);
	return NULL;
}

k_tid_t k_thread_create(struct k_thread *thr, void *stack, size_t stack_size,
			k_thread_entry_t entry, void *p1, void *p2, void *p3,
			int prio, uint32_t options, int32_t delay_ms)
{
	struct host_thread_arg *a = malloc(sizeof(*a));
	pthread_t tid;

	ARG_UNUSED(stack);
	ARG_UNUSED(stack_size);
	ARG_UNUSED(prio);
	ARG_UNUSED(options);
	ARG_UNUSED(delay_ms);

	if (a == NULL) {
		return NULL;
	}
	a->entry = entry;
	a->p1 = p1;
	a->p2 = p2;
	a->p3 = p3;
	if (pthread_create(&tid, NULL, host_thread_tramp, a) != 0) {
		free(a);
		return NULL;
	}
	thr->tid = tid;
	thr->started = true;
	(void)pthread_detach(tid);
	return thr;
}

int k_thread_name_set(struct k_thread *thr, const char *name)
{
	ARG_UNUSED(thr);
	ARG_UNUSED(name);
	return 0;
}

/* ------------------------------------------------------------- 消息队列 */

int k_msgq_put(struct k_msgq *q, const void *data, int32_t timeout_ms)
{
	int64_t deadline = host_now_ms() + (timeout_ms > 0 ? timeout_ms : 0);

	pthread_mutex_lock(&q->lock);
	while (q->used == q->max_msgs) {
		struct timespec ts;
		int64_t left;

		if (timeout_ms == K_NO_WAIT) {
			pthread_mutex_unlock(&q->lock);
			/* 与 Zephyr 的“不等就满则丢”同语义。 */
			return -ENOMSG;
		}
		left = (timeout_ms > 0) ? (deadline - host_now_ms()) : 1;
		if (timeout_ms > 0 && left <= 0) {
			pthread_mutex_unlock(&q->lock);
			return -EAGAIN;
		}
		ts.tv_sec = (time_t)((host_now_ms() + left) / 1000);
		ts.tv_nsec = (long)(((host_now_ms() + left) % 1000) * 1000000);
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
	int64_t deadline = host_now_ms() + (timeout_ms > 0 ? timeout_ms : 0);

	pthread_mutex_lock(&q->lock);
	while (q->used == 0) {
		struct timespec ts;
		int64_t left;

		if (timeout_ms == K_NO_WAIT) {
			pthread_mutex_unlock(&q->lock);
			return -EAGAIN;
		}
		left = (timeout_ms > 0) ? (deadline - host_now_ms()) : 1;
		if (timeout_ms > 0 && left <= 0) {
			pthread_mutex_unlock(&q->lock);
			return -EAGAIN;
		}
		ts.tv_sec = (time_t)((host_now_ms() + left) / 1000);
		ts.tv_nsec = (long)(((host_now_ms() + left) % 1000) * 1000000);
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

/* ------------------------------------------------------------ 平台面 */

/* 共享握手块：peer_shm_addr 是 uint32_t，所以必须拿一个低位地址。
 * 固件里它是固定 SRAM；主机上只要“地址装得下且可写”就够了。 */
#define HOST_SHM_BYTES 4096

static void *shm_block;
static struct itest_port_caps caps;

int host_latch_init(void)
{
	int flags = MAP_PRIVATE | MAP_ANONYMOUS;

#ifdef MAP_32BIT
	flags |= MAP_32BIT;
#endif
	shm_block = mmap(NULL, HOST_SHM_BYTES, PROT_READ | PROT_WRITE, flags, -1, 0);
	if (shm_block == MAP_FAILED) {
		shm_block = NULL;
		printf("host_latch_init: mmap failed\n");
		return -1;
	}
	if ((uintptr_t)shm_block > (uintptr_t)0xFFFFFFFFu) {
		(void)munmap(shm_block, HOST_SHM_BYTES);
		shm_block = NULL;
		printf("host_latch_init: shared block mapped above 4 GiB\n");
		return -1;
	}
	memset(shm_block, 0, HOST_SHM_BYTES);

	memset(&caps, 0, sizeof(caps));
	caps.peer_shm_addr = (uint32_t)(uintptr_t)shm_block;
	caps.ctrl_channel_index = 0;
	return 0;
}

const struct itest_port_caps *itest_port_get_caps(void)
{
	return &caps;
}

/* 结果面在 HELLO 里自报“已注册用例数”的入口。v2 的 HELLO 载荷里已经没有
 * 这个字段（身份只看应用/摘要/版本/配对 id/run_id），但 itest_casecap 与
 * 次核结果面仍然链接它；给一个非 0 常数即可。 */
uint32_t itest_casecap_registered_tests(void)
{
	return 6u;
}

/* ------------------------------------------------- mbox 通道与“对核” */

/* zephyr/device.h 里只有前向声明：设备在主机上就是一个不透明单例，
 * 内容从不被读取，所以这里补完类型只为了能放下一个对象。 */
struct device {
	int unused;
};

static const struct device the_device = { 0 };
static mbox_callback_t rx_cb;
static void *rx_ud;
static pthread_mutex_t rx_lock = PTHREAD_MUTEX_INITIALIZER;

static unsigned ctrl_tx[256];
static unsigned res_tx[256];
static pthread_mutex_t cnt_lock = PTHREAD_MUTEX_INITIALIZER;

unsigned host_latch_ctrl_tx(uint8_t type)
{
	unsigned n;

	pthread_mutex_lock(&cnt_lock);
	n = ctrl_tx[type];
	pthread_mutex_unlock(&cnt_lock);
	return n;
}

unsigned host_latch_res_tx(uint8_t type)
{
	unsigned n;

	pthread_mutex_lock(&cnt_lock);
	n = res_tx[type];
	pthread_mutex_unlock(&cnt_lock);
	return n;
}

const struct device *host_stub_mbox_device(void)
{
	return &the_device;
}

bool device_is_ready(const struct device *dev)
{
	return dev == &the_device;
}

int mbox_register_callback(const struct device *dev, mbox_channel_id_t channel,
			   mbox_callback_t cb, void *user_data)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(channel);

	pthread_mutex_lock(&rx_lock);
	rx_cb = cb;
	rx_ud = user_data;
	pthread_mutex_unlock(&rx_lock);
	return 0;
}

/* 把一帧回给本核的接收分发器 —— 扮演“对核发过来的那一帧”。
 * 板上这一步是另一颗核经 mbox 发回来；主机上同线程同步投递即可，
 * 接收侧（ctrl_isr -> peer_ack_sink / res_isr_cb）与原逻辑完全一致。 */
static void deliver(const void *frame)
{
	struct mbox_msg m = {
		.data = frame,
		.size = ITEST_RES_FRAME_SIZE,
	};
	mbox_callback_t cb;
	void *ud;

	pthread_mutex_lock(&rx_lock);
	cb = rx_cb;
	ud = rx_ud;
	pthread_mutex_unlock(&rx_lock);

	if (cb != NULL) {
		cb(&the_device, 0, ud, &m);
	}
}

/* 对核替身的回执内容：给非零数，好让调用方“真的解析到了回执载荷”
 * 这件事可断言（全零既可能是解析成功也可能是没收着）。 */
#define HOST_PEER_ACK_PASS   7u
#define HOST_PEER_ACK_FAIL   0u
/* 控制面 MODE_ACK 的 reserved[4]：对核自报的套件数（结果面用不到它了，
 * v2 的 START_ACK 换成“本次跑的执行端条数”）。 */
#define HOST_PEER_ACK_SUITES 1u
#define HOST_PEER_ACK_CASES  1u
#define HOST_PEER_ACK_STATUS 0u

int mbox_send(const struct device *dev, mbox_channel_id_t channel,
	      const struct mbox_msg *msg)
{
	uint32_t magic = 0u;

	ARG_UNUSED(dev);
	ARG_UNUSED(channel);

	if (msg == NULL || msg->data == NULL ||
	    msg->size != ITEST_RES_FRAME_SIZE) {
		return -EINVAL;
	}
	memcpy(&magic, msg->data, sizeof(magic));

	if (magic == ITEST_CTRL_MAGIC) {
		struct itest_ctrl_msg req;
		struct itest_ctrl_msg ack;

		memcpy(&req, msg->data, sizeof(req));
		pthread_mutex_lock(&cnt_lock);
		ctrl_tx[req.type]++;
		pthread_mutex_unlock(&cnt_lock);

		ack = req;
		ack.type = ITEST_CTRL_MODE_ACK;
		ack.status = HOST_PEER_ACK_STATUS;
		ack.arg0 = HOST_PEER_ACK_PASS;
		itest_res_put_u32(&ack.reserved[0], HOST_PEER_ACK_FAIL);
		itest_res_put_u32(&ack.reserved[4], HOST_PEER_ACK_SUITES);
		deliver(&ack);
		return 0;
	}

	if (magic == ITEST_RES_MAGIC) {
		struct itest_res_frame req;
		struct itest_res_frame rep;

		memcpy(&req, msg->data, sizeof(req));
		pthread_mutex_lock(&cnt_lock);
		res_tx[req.type]++;
		pthread_mutex_unlock(&cnt_lock);

		memset(&rep, 0, sizeof(rep));
		rep.magic = ITEST_RES_MAGIC;
		if (req.type == ITEST_RES_HELLO) {
			rep.type = (uint8_t)ITEST_RES_HELLO_ACK;
		} else if (req.type == ITEST_RES_START_GROUP) {
			rep.type = (uint8_t)ITEST_RES_START_ACK;
		} else {
			rep.type = (uint8_t)ITEST_RES_ACK;
		}
		rep.seq = req.seq;
		rep.run_id = req.run_id;
		if (req.type == ITEST_RES_HELLO) {
			/* 对核就是同一份固件：身份四元组原样抄回去。run_id 必须
			 * 回显 —— v2 的会话就靠它把 HELLO 与后续 START 绑在同一批。 */
			rep.payload_len = ITEST_RES_PAYLOAD_MAX;
			memcpy(&rep.payload[0], &req.payload[0], 12);
			itest_res_put_u32(&rep.payload[12], req.run_id);
		} else if (req.type == ITEST_RES_START_GROUP) {
			/* START_ACK（16 字节）：selector@0 flags@2 status@3
			 * pass@4 fail@8 cases@12 —— 前三个必须回显请求。 */
			rep.payload_len = ITEST_RES_PAYLOAD_MAX;
			itest_res_put_u16(&rep.payload[0],
					  itest_res_get_u16(&req.payload[0]));
			rep.payload[2] = req.payload[2];
			rep.payload[3] = (uint8_t)HOST_PEER_ACK_STATUS;
			itest_res_put_u32(&rep.payload[4], HOST_PEER_ACK_PASS);
			itest_res_put_u32(&rep.payload[8], HOST_PEER_ACK_FAIL);
			itest_res_put_u16(&rep.payload[12],
					  (uint16_t)HOST_PEER_ACK_CASES);
		}
		itest_res_frame_seal(&rep);
		deliver(&rep);
		return 0;
	}

	return -EINVAL;
}
