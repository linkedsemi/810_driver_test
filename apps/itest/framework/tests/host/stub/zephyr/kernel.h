/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的最小 Zephyr 内核替身。
 *
 * 目的只有一个：让 core/itest_rsync.c **原封不动**地在主机上编译并运行，
 * 于是断言打在固件真代码上，而不是打在"照着固件再写一遍"的模型上。
 *
 * 只实现 itest_rsync.c 用到的那点内核面：消息队列、线程、毫秒时钟、printk。
 * 消息队列与线程用 pthread 实现（见 host_rt.c），语义对齐 Zephyr 的
 * stop-and-wait 用法：入队不阻塞、出队带超时、K_FOREVER 一直等。
 */
#ifndef HOST_STUB_ZEPHYR_KERNEL_H_
#define HOST_STUB_ZEPHYR_KERNEL_H_

#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

/* Zephyr 的 toolchain 头里定义的这两个，被固件源码直接使用。 */
#ifndef __maybe_unused
#define __maybe_unused __attribute__((unused))
#endif
#ifndef ARG_UNUSED
#define ARG_UNUSED(x) (void)(x)
#endif
/* Zephyr 的 sys/util.h。itest_run.c 用它算静态数组元素数。 */
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif

/* 超时字面量：Zephyr 里是 k_timeout_t，这里就是毫秒。mpsc_pbuf_alloc() 的
 * 签名里出现 k_timeout_t，所以这个名字也得有 —— 语义仍是“毫秒负数=永远”。 */
typedef int32_t k_timeout_t;

#define K_NO_WAIT 0
#define K_FOREVER (-1)
#define K_MSEC(ms) ((int32_t)(ms))

/* ------------------------------------------------------------ 消息队列 */

struct k_msgq {
	unsigned char *storage;
	size_t msg_size;
	size_t max_msgs;
	size_t used;
	size_t head;
	pthread_mutex_t lock;
	pthread_cond_t cond;
};

int k_msgq_put(struct k_msgq *q, const void *data, int32_t timeout_ms);
int k_msgq_get(struct k_msgq *q, void *data, int32_t timeout_ms);

/* 与 Zephyr 同参：固件里写 K_MSGQ_DEFINE(name, msg_size, max, align)，
 * 展开成一个带静态存储的队列对象。形参不能叫 msg_size：宏展开到
 * ".msg_size" 那个成员名时会被一起替换掉。 */
#define K_MSGQ_DEFINE(name, sz, cnt, align)                                    \
	static unsigned char name##_storage[(cnt) * (sz)]                      \
		__attribute__((aligned(align)));                               \
	struct k_msgq name = {                                                 \
		.storage = name##_storage,                                     \
		.msg_size = (sz),                                              \
		.max_msgs = (cnt),                                             \
		.lock = PTHREAD_MUTEX_INITIALIZER,                             \
		.cond = PTHREAD_COND_INITIALIZER,                              \
	}

/* ------------------------------------------------------------ 信号量 */

/* 只给 tests/host/latch 用（core/itest_peer.c 的请求/应答筒）。语义对齐
 * Zephyr 的计数信号量：give 在未达上限时 +1，take 等到非零再 -1。 */
struct k_sem {
	pthread_mutex_t lock;
	pthread_cond_t cond;
	int count;
	int limit;
};

#define K_SEM_DEFINE(name, initial, max)                                       \
	struct k_sem name = {                                                  \
		.lock = PTHREAD_MUTEX_INITIALIZER,                             \
		.cond = PTHREAD_COND_INITIALIZER,                              \
		.count = (initial),                                            \
		.limit = (max),                                                \
	}

static inline void k_sem_give(struct k_sem *s)
{
	pthread_mutex_lock(&s->lock);
	if (s->count < s->limit) {
		s->count++;
	}
	pthread_cond_signal(&s->cond);
	pthread_mutex_unlock(&s->lock);
}

static inline void k_sem_reset(struct k_sem *s)
{
	pthread_mutex_lock(&s->lock);
	s->count = 0;
	pthread_mutex_unlock(&s->lock);
}

/* ------------------------------------------------------------ 互斥量 */

/* core/itest_peer.c 的请求/应答筒从 2026-11-16 起用一把互斥量串行化
 * “启动期清单协商”与 Shell 发起的请求。语义对齐 Zephyr：支持
 * K_FOREVER / K_NO_WAIT / 有限超时。pthread 没有可移植的定时锁，有限超时
 * 用 trylock + 1 ms 轮询实现。 */
struct k_mutex {
	pthread_mutex_t lock;
};

#define K_MUTEX_DEFINE(name)                                                   \
	struct k_mutex name = { .lock = PTHREAD_MUTEX_INITIALIZER }

static inline int64_t host_stub_now_ms(void)
{
	struct timespec ts;

	(void)clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static inline int k_mutex_lock(struct k_mutex *m, int32_t timeout_ms)
{
	int64_t deadline;

	if (timeout_ms == K_FOREVER) {
		return (pthread_mutex_lock(&m->lock) == 0) ? 0 : -EIO;
	}
	if (timeout_ms == K_NO_WAIT) {
		return (pthread_mutex_trylock(&m->lock) == 0) ? 0 : -EBUSY;
	}
	deadline = host_stub_now_ms() + timeout_ms;
	for (;;) {
		struct timespec tick = { 0, 1000000 };

		if (pthread_mutex_trylock(&m->lock) == 0) {
			return 0;
		}
		if (host_stub_now_ms() >= deadline) {
			return -EBUSY;
		}
		(void)nanosleep(&tick, NULL);
	}
}

static inline void k_mutex_unlock(struct k_mutex *m)
{
	pthread_mutex_unlock(&m->lock);
}

static inline int k_sem_take(struct k_sem *s, int32_t timeout_ms)
{
	int rc = 0;

	pthread_mutex_lock(&s->lock);
	while (s->count == 0) {
		if (timeout_ms == K_NO_WAIT) {
			rc = -EBUSY;
			break;
		}
		if (timeout_ms > 0) {
			struct timespec ts;
			int64_t ns;

			(void)clock_gettime(CLOCK_REALTIME, &ts);
			ns = (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec +
			     (int64_t)timeout_ms * 1000000LL;
			ts.tv_sec = (time_t)(ns / 1000000000LL);
			ts.tv_nsec = (long)(ns % 1000000000LL);
			if (pthread_cond_timedwait(&s->cond, &s->lock, &ts) ==
			    ETIMEDOUT) {
				rc = -EBUSY;
				break;
			}
		} else {
			(void)pthread_cond_wait(&s->cond, &s->lock);
		}
	}
	if (rc == 0) {
		s->count--;
	}
	pthread_mutex_unlock(&s->lock);
	return rc;
}

static inline int k_sem_init(struct k_sem *s, unsigned int initial,
                             unsigned int limit)
{
        pthread_mutex_init(&s->lock, NULL);
        pthread_cond_init(&s->cond, NULL);
        s->count = (int)initial;
        s->limit = (int)limit;
        return 0;
}

/* --------------------------------------------- 自旋锁 / 上下文标志（mpsc） */

/* 只给 tests/host/mpsc 用：zephyr/lib/os/mpsc_pbuf.c 需要 k_spin_lock。
 * 主机上不真关中断，用一把全局互斥保证互斥，key 无意义。
 * 注意 mpsc_pbuf_init() 会 memset 掉结构里的 spinlock（固件里它无需初始化），
 * 所以锁状态不能放在那个结构里 —— 全局锁正好避开“零化后是否仍是有效锁”。 */
struct k_spinlock {
        int unused;
};
typedef int k_spinlock_key_t;

k_spinlock_key_t k_spin_lock(struct k_spinlock *l);
void k_spin_unlock(struct k_spinlock *l, k_spinlock_key_t key);

/* 模拟 ISR 上下文：测试置 true 表示“现在在中断里”，mpsc_pbuf_alloc 于是走
 * 不能阻塞的那条分支（满载丢当前、不覆盖旧消息）。 */
extern bool host_in_isr;

static inline bool k_is_in_isr(void)
{
        return host_in_isr;
}

/* mpsc_pbuf.c 用到的几个 sys/util 宏与编译期配置默认值。 */
#ifndef CONFIG_MULTITHREADING
#define CONFIG_MULTITHREADING 1
#endif
#ifndef CONFIG_MPSC_CLEAR_ALLOCATED
#define CONFIG_MPSC_CLEAR_ALLOCATED 0
#endif

#ifndef IS_ENABLED
#define IS_ENABLED(cfg) ((cfg) != 0)
#endif
#ifndef MAX
#define MAX(a, b) (((a) > (b)) ? (a) : (b))
#endif
#ifndef BIT
#define BIT(n) (1UL << (n))
#endif
#ifndef is_power_of_two
#define is_power_of_two(x) (((x) != 0U) && (((x) & ((x) - 1U)) == 0U))
#endif
#ifndef ALWAYS_INLINE
#define ALWAYS_INLINE inline __attribute__((always_inline))
#endif
#ifndef K_TIMEOUT_EQ
#define K_TIMEOUT_EQ(a, b) ((a) == (b))
#endif
#ifndef __ASSERT_NO_MSG
#define __ASSERT_NO_MSG(x) ((void)sizeof(char[1 - 2 * !(x)]))
#endif

/* ---------------------------------------------------------------- 线程 */

typedef void (*k_thread_entry_t)(void *p1, void *p2, void *p3);

struct k_thread {
	pthread_t tid;
	bool started;
};

typedef struct k_thread *k_tid_t;

#define K_THREAD_STACK_DEFINE(name, size)                                      \
	unsigned char name[(size)] __attribute__((aligned(8)))
#define K_THREAD_STACK_SIZEOF(name) sizeof(name)
#define K_PRIO_PREEMPT(x) (x)

k_tid_t k_thread_create(struct k_thread *thr, void *stack, size_t stack_size,
			k_thread_entry_t entry, void *p1, void *p2, void *p3,
			int prio, uint32_t options, int32_t delay_ms);
int k_thread_name_set(struct k_thread *thr, const char *name);

/* ----------------------------------------------------------- 时钟/输出 */

uint32_t k_uptime_get_32(void);
int32_t k_msleep(int32_t ms);
void printk(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* ---------------------------------------------------------------- 原子 */

/* itest_run.c 只用这两条：取忙标志（CAS）与释放。 */
typedef struct {
	int v;
} atomic_t;

#define ATOMIC_INIT(x) { (x) }

static inline bool atomic_cas(atomic_t *t, int old_v, int new_v)
{
	return __sync_bool_compare_and_swap(&t->v, old_v, new_v);
}

static inline void atomic_clear(atomic_t *t)
{
	__sync_lock_test_and_set(&t->v, 0);
}

/* ------------------------------------------------------------- SYS_INIT */

/* 固件用 SYS_INIT() 注册初始化钩子；主机上等价于“进程 main 之前跑一次”，
 * 于是 itest_watchdog.c 里那个真实初始化函数也被真正跑到了。 */
#define SYS_INIT(fn, level, prio)                                            \
	static void __attribute__((constructor)) host_sysinit_##fn(void)        \
	{                                                                    \
		(void)fn();                                                   \
	}

#endif /* HOST_STUB_ZEPHYR_KERNEL_H_ */
