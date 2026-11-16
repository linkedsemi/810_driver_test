/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归：日志队列满了以后**丢谁**（任务 81）。
 *
 * 被编译的是仓库里那份真源码 zephyr/lib/os/mpsc_pbuf.c —— 不是照着它再写
 * 一遍模型。这里钉住四件事，正好是本核 prj.conf 里那三行的依据：
 *
 *   A. 非覆盖模式（LOG_MODE_OVERFLOW=n）+ ISR 满载：分配返回 NULL，丢的是
 *      **当前这条新诊断**；已入队的包一个字节都不动，notify_drop 也不会被
 *      调（pbuf 没有“丢包通知”这回事，log core 的 dropped_cnt 是自己数的）。
 *   B. 非覆盖模式 + 线程 + 有限超时：等到超时就返回 NULL。它**不会**在超时
 *      之后改走“覆盖最旧”—— 旧报告照样完好。所以权威报告不能用有限超时，
 *      prj.conf 因此写 TIMEOUT_MS=-1。
 *   C. 非覆盖模式 + 线程 + K_FOREVER：满载时生产者真的阻塞住，直到消费者
 *      free 一个包、k_sem_give 唤醒它，然后把这条成功入队（且排在队尾），
 *      旧报告的序列不缺口。这就是“报告必须等到空间后成功入队”。
 *   D. 覆盖模式对照：同样场景下 OVERFLOW=y 会把**最旧**的已入队报告挖掉，
 *      换进新的 —— 这正是任务 80 的错误，本套件把它钉成反例。
 *
 * 包格式：2 个字。word0 = MPSC 头（data 位存 wlen=2，commit 靠 get_wlen 取），
 * word1 = magic，用来判“谁被丢了/顺序有没有乱”。
 */
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/mpsc_pbuf.h>

/* ------------------------------------------------ 内核面替身（只这几项） */

bool host_in_isr;

/* 主机上不真关中断：一把全局互斥即可。锁状态不能放进 struct k_spinlock，
 * 因为 mpsc_pbuf_init() 会把结构体前后 memset 掉。 */
static pthread_mutex_t host_spin = PTHREAD_MUTEX_INITIALIZER;

k_spinlock_key_t k_spin_lock(struct k_spinlock *l)
{
	(void)l;
	pthread_mutex_lock(&host_spin);
	return 0;
}

void k_spin_unlock(struct k_spinlock *l, k_spinlock_key_t key)
{
	(void)l;
	(void)key;
	pthread_mutex_unlock(&host_spin);
}

void printk(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

/* ------------------------------------------------------------ 断言脚手架 */

static int fails;
static int scenario_n;

#define CHECK(cond, ...)                                                       \
	do {                                                                   \
		if (!(cond)) {                                                 \
			printf("  FAIL %s:%d: ", __func__, __LINE__);           \
			printf(__VA_ARGS__);                                    \
			printf("\n");                                          \
			fails++;                                               \
		}                                                              \
	} while (0)

/* ---------------------------------------------------------------- 被测对象 */

#define BUF_WORDS 64u /* 2 的幂：走 MPSC_PBUF_SIZE_POW2 的环形索引 */
#define WLEN 2u       /* 每条“报告”两个字 */

static uint32_t pbuf_words[BUF_WORDS];
static struct mpsc_pbuf_buffer pb;
static int drop_notified;

static uint32_t get_wlen(const union mpsc_pbuf_generic *pkt)
{
	return pkt->hdr.data;
}

static void notify_drop(const struct mpsc_pbuf_buffer *buffer,
			const union mpsc_pbuf_generic *pkt)
{
	(void)buffer;
	(void)pkt;
	drop_notified++;
}

static void setup(uint32_t extra_flags)
{
	struct mpsc_pbuf_buffer_config cfg;

	memset(pbuf_words, 0, sizeof(pbuf_words));
	memset(&pb, 0, sizeof(pb));
	drop_notified = 0;
	host_in_isr = false;

	cfg.buf = pbuf_words;
	cfg.size = BUF_WORDS;
	cfg.notify_drop = notify_drop;
	cfg.get_wlen = get_wlen;
	cfg.flags = extra_flags;
	mpsc_pbuf_init(&pb, &cfg);
}

/* 入队一条报告；失败（满载）返回 false。 */
static bool put(uint32_t magic, k_timeout_t timeout)
{
	union mpsc_pbuf_generic *pkt = mpsc_pbuf_alloc(&pb, WLEN, timeout);

	if (pkt == NULL) {
		return false;
	}
	pkt->raw = 0;
	pkt->hdr.data = WLEN; /* commit/free 都用 get_wlen 取长度 */
	((uint32_t *)pkt)[1] = magic;
	mpsc_pbuf_commit(&pb, pkt);
	return true;
}

/* 一直入队到满，返回成功条数。上限就是缓冲能装的最大条数：覆盖模式下
 * 分配永远不会失败（它去丢最旧的），没有上限这个循环就停不下来。 */
static int fill(uint32_t base)
{
	const int cap = (int)(BUF_WORDS / WLEN);
	int n = 0;

	while (n < cap && put(base + (uint32_t)n, K_NO_WAIT)) {
		n++;
	}
	return n;
}

/* 把队列抽干，把每条 magic 记下来，返回抽到的条数。 */
static int drain(uint32_t *out, int cap)
{
	const union mpsc_pbuf_generic *pkt;
	int n = 0;

	while ((pkt = mpsc_pbuf_claim(&pb)) != NULL) {
		if (n < cap) {
			out[n] = ((const uint32_t *)pkt)[1];
		}
		n++;
		mpsc_pbuf_free(&pb, pkt);
	}
	return n;
}

static void sleep_ms(int ms)
{
	struct timespec ts;

	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (long)(ms % 1000) * 1000000L;
	(void)nanosleep(&ts, NULL);
}

static int64_t now_us(void)
{
	struct timespec ts;

	(void)clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

/* 反复检查“一整段连续 magic 一个不缺”。 */
static void check_sequence(const uint32_t *seen, int n, uint32_t base,
			   const char *who)
{
	int i;

	for (i = 0; i < n; i++) {
		CHECK(seen[i] == base + (uint32_t)i,
		      "%s: packet %d is %08x, expected %08x", who, i,
		      seen[i], base + (uint32_t)i);
	}
}

/* ------------------------------------------------------------------ 用例 A */

/* 非覆盖 + ISR 满载：只丢当前新诊断，已入队的一个字节不改。 */
static void t_isr_full_drops_new_only(void)
{
	static uint32_t seen[BUF_WORDS];
	int n;
	int drained;

	setup(0);
	host_in_isr = true; /* ISR 不能阻塞 */

	n = fill(0x1000);
	CHECK(n == (int)(BUF_WORDS / WLEN), "queue should be full after %d packets, got %d",
	      (int)(BUF_WORDS / WLEN), n);
	CHECK(mpsc_pbuf_is_pending(&pb), "a full buffer must report pending packets");

	/* 满载时再来一条新诊断：非覆盖模式只能丢它自己。 */
	CHECK(!put(0xdead, K_NO_WAIT), "full+ISR must refuse the new packet");
	CHECK(!put(0xbeef, K_NO_WAIT), "still full, still must refuse");

	/* pbuf 层没有“丢包通知”——非覆盖模式连这个回调都不会触发。 */
	CHECK(drop_notified == 0,
	      "non-overwrite mode must not drop queued packets (notified %d)",
	      drop_notified);

	drained = drain(seen, BUF_WORDS);
	CHECK(drained == n, "queued %d but drained %d", n, drained);
	check_sequence(seen, drained, 0x1000, "isr-full");
	CHECK(!mpsc_pbuf_is_pending(&pb), "buffer must be empty after draining");
	host_in_isr = false;
}

/* ------------------------------------------------------------------ 用例 B */

/* 非覆盖 + 线程 + 有限超时：等到超时就丢这一条，绝不回退成“覆盖最旧”。 */
static void t_finite_timeout_returns_null(void)
{
	static uint32_t seen[BUF_WORDS];
	int64_t t0;
	int64_t waited_us;
	int n;
	int drained;

	setup(0);
	host_in_isr = false; /* 线程上下文：允许阻塞 */

	n = fill(0x2000);
	CHECK(n == (int)(BUF_WORDS / WLEN), "queue should be full after %d packets, got %d",
	      (int)(BUF_WORDS / WLEN), n);

	t0 = now_us();
	CHECK(!put(0xdead, K_MSEC(30)),
	      "finite timeout on a full buffer must fail, not overwrite");
	waited_us = now_us() - t0;

	CHECK(waited_us >= 20000,
	      "expected to actually wait ~30ms, waited %lldus",
	      (long long)waited_us);
	CHECK(drop_notified == 0, "timed-out allocation must not drop anything (%d)",
	      drop_notified);

	drained = drain(seen, BUF_WORDS);
	CHECK(drained == n, "queued %d but drained %d", n, drained);
	check_sequence(seen, drained, 0x2000, "timeout");
}

/* ------------------------------------------------------------------ 用例 C */

struct producer {
	union mpsc_pbuf_generic *pkt;
	int started;
	int done;
};

static void *producer_main(void *arg)
{
	struct producer *p = arg;
	union mpsc_pbuf_generic *pkt;

	__atomic_store_n(&p->started, 1, __ATOMIC_SEQ_CST);

	/* 本核 prj.conf 的真实取值：LOG_BLOCK_IN_THREAD=y +
	 * LOG_BLOCK_IN_THREAD_TIMEOUT_MS=-1 -> msg_alloc() 用 K_FOREVER。 */
	pkt = mpsc_pbuf_alloc(&pb, WLEN, K_FOREVER);
	if (pkt != NULL) {
		pkt->raw = 0;
		pkt->hdr.data = WLEN;
		((uint32_t *)pkt)[1] = 0xdead;
		mpsc_pbuf_commit(&pb, pkt);
	}

	p->pkt = pkt;
	__atomic_store_n(&p->done, 1, __ATOMIC_SEQ_CST);
	return NULL;
}

/* 非覆盖 + 线程 + K_FOREVER：生产者先阻塞，消费者腾出空间后它才入队成功。 */
static void t_forever_waits_then_succeeds(void)
{
	static uint32_t seen[BUF_WORDS];
	struct producer p;
	pthread_t th;
	const union mpsc_pbuf_generic *first;
	int n;
	int drained;
	int rc;

	memset(&p, 0, sizeof(p));
	setup(0);

	n = fill(0x3000);
	CHECK(n == (int)(BUF_WORDS / WLEN), "queue should be full after %d packets, got %d",
	      (int)(BUF_WORDS / WLEN), n);

	rc = pthread_create(&th, NULL, producer_main, &p);
	CHECK(rc == 0, "pthread_create failed: %d", rc);

	while (!__atomic_load_n(&p.started, __ATOMIC_SEQ_CST)) {
		sleep_ms(1);
	}
	sleep_ms(120);

	/* 满载 + K_FOREVER：它必须还卡在 k_sem_take 里，什么都没拿到。 */
	CHECK(!__atomic_load_n(&p.done, __ATOMIC_SEQ_CST),
	      "producer must stay blocked while the buffer is full");
	CHECK(p.pkt == NULL, "no packet can be allocated from a full buffer");

	/* 唯一的消费者腾出一格：claim 最早那条再 free -> k_sem_give。 */
	first = mpsc_pbuf_claim(&pb);
	CHECK(first != NULL, "claim on a full buffer must succeed");
	if (first != NULL) {
		CHECK(((const uint32_t *)first)[1] == 0x3000,
		      "oldest packet must be the first one claimed");
		mpsc_pbuf_free(&pb, first);
	}

	(void)pthread_join(th, NULL);
	CHECK(__atomic_load_n(&p.done, __ATOMIC_SEQ_CST), "producer never finished");
	CHECK(p.pkt != NULL,
	      "producer must succeed once space is freed (K_FOREVER, no drop)");

	/* 剩下的应该是“旧报告的尾巴 + 队尾的新报告”，中间没有缺口。 */
	drained = drain(seen, BUF_WORDS);
	CHECK(drained == n, "expected %d packets (1 freed + tail), drained %d", n,
	      drained);
	if (drained == n) {
		check_sequence(seen, n - 1, 0x3001, "forever-tail");
		CHECK(seen[n - 1] == 0xdead,
		      "the blocked report must be queued last, got %08x",
		      seen[n - 1]);
	}
}

/* ------------------------------------------------------------------ 用例 D */

/* 对照：OVERFLOW=y 会把最旧的已入队报告挖掉 —— 任务 80 的错误就在这里。 */
static void t_overwrite_eats_oldest(void)
{
	static uint32_t seen[BUF_WORDS];
	int found_oldest = 0;
	int found_new = 0;
	int n;
	int drained;
	int i;

	setup(MPSC_PBUF_MODE_OVERWRITE);
	host_in_isr = true;

	n = fill(0x4000);
	CHECK(n == (int)(BUF_WORDS / WLEN), "queue should be full after %d packets, got %d",
	      (int)(BUF_WORDS / WLEN), n);
	CHECK(mpsc_pbuf_is_pending(&pb), "a full buffer must report pending packets");

	CHECK(put(0x9999, K_NO_WAIT),
	      "overwrite mode must succeed by dropping the oldest packet");
	CHECK(drop_notified >= 1,
	      "overwrite mode notifies the drop (notified %d)", drop_notified);

	drained = drain(seen, BUF_WORDS);
	CHECK(drained == n, "overwrite keeps the queue length: %d vs %d", n,
	      drained);
	for (i = 0; i < drained; i++) {
		if (seen[i] == 0x4000) {
			found_oldest = 1;
		}
		if (seen[i] == 0x9999) {
			found_new = 1;
		}
	}
	CHECK(!found_oldest,
	      "OVERFLOW=y silently removed the OLDEST queued report (0x4000)");
	CHECK(found_new, "the new packet should be in the queue");
	host_in_isr = false;
}

/* -------------------------------------------------------------------- main */

int main(void)
{
	/* 不缓冲：万一某个用例卡住，最后一行就是卡住的位置。 */
	setvbuf(stdout, NULL, _IONBF, 0);

	printf("A. non-overwrite + ISR full: only the new packet is dropped\n");
	t_isr_full_drops_new_only();
	scenario_n++;
	printf("B. non-overwrite + finite timeout: NULL, no overwrite fallback\n");
	t_finite_timeout_returns_null();
	scenario_n++;
	printf("C. non-overwrite + K_FOREVER: waits, then commits\n");
	t_forever_waits_then_succeeds();
	scenario_n++;
	printf("D. overwrite mode (rejected control): the oldest is eaten\n");
	t_overwrite_eats_oldest();
	scenario_n++;

	if (fails != 0) {
		printf("mpsc full-policy host: %d assertion(s) failed\n", fails);
		return 1;
	}
	printf("mpsc full-policy host: %d scenarios ok\n", scenario_n);
	return 0;
}
