/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归（组运行器）的运行时替身。
 *
 * 这里**没有**任何"照着固件抄一遍"的逻辑：选择器、期待集、会话门、deadline
 * 武装、结论判定全部来自真实源文件 core/itest_run.c 与 core/itest_watchdog.c。
 * 本文件只提供它们的外部世界 —— 内核面（时钟/线程/printk）、ztest 注册表、
 * 对核会话（itest_peer_* / itest_rsync_*）与结果面（用真实帧回放期望集）。
 *
 * 三个可观测点支撑四条回归断言：
 *   host_expect_count()/host_expect_dispatch()
 *       —— 从判定层的输入（agg->cfg.expect）数出"本批期待几条、几条 target"；
 *   host_rsync_calls()
 *       —— 0 = 本轮根本没开对核会话（合法 0/0 的判据）；
 *   带时间戳的 printk 捕获
 *       —— 超时那条 TIMEOUT 是由**独立监督线程**在预算到点时打出来的，
 *          它的时刻必须显著早于被卡住的 z_ztest_run_test_suite() 返回。
 */
#include "group_rt.h"

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "itest_peer.h"
#include "itest_rsync.h"

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

/* ----------------------------------------------------------------- 时钟 */

static struct timespec host_t0;
static pthread_once_t host_t0_once = PTHREAD_ONCE_INIT;

static void host_t0_init(void)
{
	(void)clock_gettime(CLOCK_MONOTONIC, &host_t0);
}

uint32_t host_now_ms(void)
{
	struct timespec now;
	int64_t ns;

	(void)pthread_once(&host_t0_once, host_t0_init);
	(void)clock_gettime(CLOCK_MONOTONIC, &now);

	/* 必须先合成带符号的纳秒差再除：分开算 (sec 差)*1000 + (nsec 差)/1e6，
	 * nsec 差为负时会先隐式变成无符号，时间戳于是跳到 4e9（实测
	 * 4154505786 ms），“超时多少毫秒后才出现”这类断言就失去意义。 */
	ns = (int64_t)(now.tv_sec - host_t0.tv_sec) * 1000000000LL +
	     (int64_t)(now.tv_nsec - host_t0.tv_nsec);

	return (uint32_t)(ns / 1000000LL);
}

uint32_t k_uptime_get_32(void)
{
	return host_now_ms();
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
	int32_t t_ms;
	char text[HLOG_TEXT];
};

static struct host_log_line hlog[HLOG_LINES];
static int hlog_n;
/* 监督线程与测试线程会同时 printk（TIMEOUT 就是这么来的），所以捕获缓冲
 * 必须串行化：不加锁的 hlog_n++ 会把两行写成一行，时序断言就会看到
 * 一条不存在的历史。 */
static pthread_mutex_t hlog_lock = PTHREAD_MUTEX_INITIALIZER;

static bool verbose_on(void)
{
	static int cached = -1;

	if (cached < 0) {
		cached = (getenv("HOST_VERBOSE") != NULL) ? 1 : 0;
	}
	return cached != 0;
}

void printk(const char *fmt, ...)
{
	char buf[HLOG_TEXT];
	va_list ap;

	va_start(ap, fmt);
	(void)vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);

	if (hlog_n < HLOG_LINES) {
		pthread_mutex_lock(&hlog_lock);
		if (hlog_n < HLOG_LINES) {
			hlog[hlog_n].t_ms = (int32_t)host_now_ms();
			(void)snprintf(hlog[hlog_n].text, HLOG_TEXT, "%s", buf);
			hlog_n++;
		}
		pthread_mutex_unlock(&hlog_lock);
	}
	if (verbose_on()) {
		printf("%8u %s", (unsigned)host_now_ms(), buf);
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

int host_log_count_of(const char *needle)
{
	int n = 0;

	pthread_mutex_lock(&hlog_lock);
	for (int i = 0; i < hlog_n; i++) {
		if (strstr(hlog[i].text, needle) != NULL) {
			n++;
		}
	}
	pthread_mutex_unlock(&hlog_lock);
	return n;
}

int32_t host_log_find_ms(const char *needle)
{
	int32_t t = -1;

	pthread_mutex_lock(&hlog_lock);
	for (int i = 0; i < hlog_n; i++) {
		if (strstr(hlog[i].text, needle) != NULL) {
			t = hlog[i].t_ms;
			break;
		}
	}
	pthread_mutex_unlock(&hlog_lock);
	return t;
}

int host_log_find_index(const char *needle)
{
	int idx = -1;

	pthread_mutex_lock(&hlog_lock);
	for (int i = 0; i < hlog_n; i++) {
		if (strstr(hlog[i].text, needle) != NULL) {
			idx = i;
			break;
		}
	}
	pthread_mutex_unlock(&hlog_lock);
	return idx;
}

void host_log_dump(void)
{
	pthread_mutex_lock(&hlog_lock);
	for (int i = 0; i < hlog_n; i++) {
		printf("%8d %s", hlog[i].t_ms, hlog[i].text);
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

/* -------------------------------------------------------- ztest 注册表 */

#define HOST_MAX_SUITES 32
#define HOST_MAX_TESTS 512
#define HOST_MAX_RAN 64

static struct ztest_suite_stats hstats[HOST_MAX_TESTS];
static struct ztest_unit_test htst[HOST_MAX_TESTS];
static struct ztest_suite_node hnode[HOST_MAX_SUITES];
static struct host_suite_def hdef[HOST_MAX_SUITES];
static unsigned hsuites;

/* 每个套件在测试槽数组里的起点；用例顺序 = 声明顺序（与真实注册表的
 * 链接顺序一样稳定，两次采集之间不变即可）。 */
static unsigned htest_first[HOST_MAX_SUITES];
static unsigned htest_n;

/* 没给用例名时的默认名。单用例套件在结果层被规范化成 "*"，名字不参与
 * case_id；多用例套件必须给真名，否则算不出与生成表一致的 id。 */
static const char *const hcase_names[] = {
	"case0", "case1", "case2", "case3",
	"case4", "case5", "case6", "case7",
};

static const char *hran[HOST_MAX_RAN];
static int hran_n;

static const char *hdelay_suite;
static int32_t hdelay_ms;

/* 替身注册表的两个边界。stub/zephyr/ztest.h 把它们声明成 extern（真实
 * 固件里是链接器段边界），这里给出唯一的定义；`for (s = start; s < end;
 * s++)` 的遍历写法在两边逐字相同。 */
struct ztest_suite_node *_ztest_suite_node_list_start;
struct ztest_suite_node *_ztest_suite_node_list_end;

/* -------------------------------------------------------- 逐用例注入 */

#define HOST_MAX_MODS 32

#define HOST_MOD_FAIL 1u
#define HOST_MOD_SKIP 2u
#define HOST_MOD_HOLD 4u

struct host_mod {
	const char *suite;
	const char *test; /* NULL = 该套件全部用例 */
	uint8_t kinds;
};

static struct host_mod hmods[HOST_MAX_MODS];
static unsigned hmods_n;

static bool test_pat_match(const char *pat, const char *name)
{
	if (pat == NULL || strcmp(pat, "*") == 0) {
		return true;
	}
	return strcmp(pat, name) == 0;
}

static void add_mod(const char *suite, const char *test, uint8_t kind)
{
	if (suite == NULL) {
		printf("host test mod: suite is NULL\n");
		exit(2);
	}
	for (unsigned i = 0; i < hmods_n; i++) {
		bool same_test;

		if (strcmp(hmods[i].suite, suite) != 0) {
			continue;
		}
		if (hmods[i].test == NULL || test == NULL) {
			same_test = (hmods[i].test == NULL) && (test == NULL);
		} else {
			same_test = (strcmp(hmods[i].test, test) == 0);
		}
		if (same_test) {
			hmods[i].kinds |= kind;
			return;
		}
	}
	if (hmods_n >= HOST_MAX_MODS) {
		printf("host test mod: too many modifications\n");
		exit(2);
	}
	hmods[hmods_n].suite = suite;
	hmods[hmods_n].test = test;
	hmods[hmods_n].kinds = kind;
	hmods_n++;
}

static const struct host_mod *mod_find(const char *suite, const char *test)
{
	for (unsigned i = 0; i < hmods_n; i++) {
		if (strcmp(hmods[i].suite, suite) == 0 &&
		    test_pat_match(hmods[i].test, test)) {
			return &hmods[i];
		}
	}
	return NULL;
}

void host_set_test_fail(const char *suite, const char *test)
{
	add_mod(suite, test, HOST_MOD_FAIL);
}

void host_set_test_skip(const char *suite, const char *test)
{
	add_mod(suite, test, HOST_MOD_SKIP);
}

void host_set_test_hold(const char *suite, const char *test)
{
	add_mod(suite, test, HOST_MOD_HOLD);
}

void host_clear_test_mods(void)
{
	hmods_n = 0;
}

void host_ztest_install(const struct host_suite_def *defs, unsigned n)
{
	if (n > HOST_MAX_SUITES) {
		printf("host_ztest_install: too many suites (%u)\n", n);
		exit(2);
	}
	htest_n = 0;
	for (unsigned i = 0; i < n; i++) {
		hdef[i] = defs[i];
		hnode[i].name = defs[i].name;
		htest_first[i] = htest_n;
		for (unsigned k = 0; k < defs[i].cases; k++) {
			const char *tn;

			if (htest_n >= HOST_MAX_TESTS) {
				printf("host_ztest_install: too many tests\n");
				exit(2);
			}
			if (defs[i].tests != NULL) {
				tn = defs[i].tests[k];
			} else if (k < ARRAY_SIZE(hcase_names)) {
				tn = hcase_names[k];
			} else {
				printf("host_ztest_install: %s needs explicit test names\n",
				       defs[i].name);
				exit(2);
			}
			memset(&hstats[htest_n], 0, sizeof(hstats[htest_n]));
			htst[htest_n].name = tn;
			htst[htest_n].stats = &hstats[htest_n];
			htest_n++;
		}
	}
	hsuites = n;
	_ztest_suite_node_list_start = &hnode[0];
	_ztest_suite_node_list_end = &hnode[n];
}

static int suite_index(const char *name)
{
	if (name == NULL) {
		return -1;
	}
	for (unsigned i = 0; i < hsuites; i++) {
		if (strcmp(hdef[i].name, name) == 0) {
			return (int)i;
		}
	}
	return -1;
}

struct ztest_unit_test *z_ztest_get_next_test(const char *suite,
					      struct ztest_unit_test *prev)
{
	int idx = suite_index(suite);
	unsigned first, n;

	if (idx < 0) {
		return NULL;
	}
	first = htest_first[idx];
	n = hdef[idx].cases;
	if (n == 0u) {
		return NULL;
	}
	if (prev == NULL) {
		return &htst[first];
	}
	for (unsigned k = first; k + 1u < first + n; k++) {
		if (prev == &htst[k]) {
			return &htst[k + 1u];
		}
	}
	return NULL;
}

int z_ztest_run_test_suite(const char *name, bool shuffle, int repeat,
			   int retry, void *data)
{
	int idx = suite_index(name);
	struct ztest_unit_test *t = NULL;

	ARG_UNUSED(shuffle);
	ARG_UNUSED(repeat);
	ARG_UNUSED(retry);
	ARG_UNUSED(data);

	if (idx < 0) {
		return -ENOENT;
	}
	if (hran_n < HOST_MAX_RAN) {
		hran[hran_n++] = hdef[idx].name;
	}

	/* “卡住”发生在记账**之前**，而且永远不记账：真实 ztest 在用例返回
	 * 之后才累加 stats，卡住的用例根本不会返回，所以超时那一轮一条增量
	 * 都没有 —— 逻辑层看到的是“缺片”，不是 PASS。睡完直接返回，不碰
	 * stats，才能让主机上的结论与固件一致。 */
	if (hdelay_suite != NULL && strcmp(hdelay_suite, name) == 0 &&
	    hdelay_ms > 0) {
		k_msleep(hdelay_ms);
		return -ETIMEDOUT;
	}

	while ((t = z_ztest_get_next_test(name, t)) != NULL) {
		const struct host_mod *m = mod_find(name, t->name);

		if (m != NULL && (m->kinds & HOST_MOD_HOLD) != 0u) {
			continue; /* 本轮没跑到：stats 不动 */
		}
		t->stats->run_count++;
		if (m != NULL && (m->kinds & HOST_MOD_FAIL) != 0u) {
			t->stats->fail_count++;
		} else if (m != NULL && (m->kinds & HOST_MOD_SKIP) != 0u) {
			t->stats->skip_count++;
		} else {
			t->stats->pass_count++;
		}
	}
	return 0;
}

void host_set_delay(const char *suite, int32_t ms)
{
	hdelay_suite = suite;
	hdelay_ms = ms;
}

int host_ran_count(void)
{
	return hran_n;
}

const char *host_ran_name(int idx)
{
	return (idx >= 0 && idx < hran_n) ? hran[idx] : NULL;
}

int host_ran_times(const char *name)
{
	int n = 0;

	for (int i = 0; i < hran_n; i++) {
		if (strcmp(hran[i], name) == 0) {
			n++;
		}
	}
	return n;
}

/* --------------------------------------------- 对核面（桩 + 计数） */

static int hrsync_calls;
static unsigned hstart_flags;
static unsigned hstart_sel;
static int hstart_n;
static int hhello_rc;
static int hstart_rc;
static bool hhello_identity = true;
static int hfinish_rc;
static uint32_t hrun_id;
static uint32_t hexpect_n;
static unsigned hexpect_dispatch;
/* `run all` 逐父组执行，每次 finish 只看到本组的期待集。批跑断言需要
 * 累加值；由 host_expect_sum_reset() 在批跑前清零。 */
static unsigned hexpect_sum;
static unsigned hexpect_dispatch_sum;

/* 对核结果流的内容/形态注入（默认全 PASS）。 */
static enum host_feed_mode hfeed_mode = HOST_FEED_PASS;
static uint32_t hfeed_fail_id;
static bool hfeed_crc;

void host_set_feed_mode(enum host_feed_mode mode)
{
	hfeed_mode = mode;
}

void host_set_feed_fail_case(uint32_t case_id)
{
	hfeed_fail_id = case_id;
}

void host_set_feed_crc_corrupt(bool on)
{
	hfeed_crc = on;
}

int host_rsync_calls(void)
{
	return hrsync_calls;
}

unsigned host_start_flags(void)
{
	return hstart_flags;
}

unsigned host_start_selector(void)
{
	return hstart_sel;
}

int host_peer_starts(void)
{
	return hstart_n;
}

void host_set_rsync_hello_rc(int rc)
{
	hhello_rc = rc;
}

void host_set_rsync_start_rc(int rc)
{
	hstart_rc = rc;
}

void host_set_hello_identity(bool ok)
{
	hhello_identity = ok;
}

void host_set_finish_rc(int rc)
{
	hfinish_rc = rc;
}

unsigned host_expect_count(void)
{
	return hexpect_n;
}

unsigned host_expect_dispatch(void)
{
	return hexpect_dispatch;
}

unsigned host_expect_sum(void)
{
	return hexpect_sum;
}

unsigned host_expect_dispatch_sum(void)
{
	return hexpect_dispatch_sum;
}

void host_expect_sum_reset(void)
{
	hexpect_sum = 0;
	hexpect_dispatch_sum = 0;
}

uint32_t itest_rsync_next_run_id(void)
{
	hrsync_calls++;
	hrun_id++;
	return hrun_id;
}

int itest_rsync_hello(uint32_t run_id, uint32_t timeout_ms,
		      struct itest_rsync_info *info)
{
	ARG_UNUSED(timeout_ms);
	hrsync_calls++;
	if (hhello_rc != 0) {
		return hhello_rc;
	}
	if (info == NULL) {
		return -EINVAL;
	}
	memset(info, 0, sizeof(*info));
	info->run_id = run_id;
	/* 身份四项（版本 / 摘要 / 配对 id / run_id 回显）由夹具直接给结论：
	 * run_id 回显与本次请求不同就相当于“另一个批次”，一律不置会话。 */
	info->identity_ok = hhello_identity && (run_id != 0u);
	info->proto_ver = (uint16_t)ITEST_RES_PROTO_VERSION;
	info->digest = (uint32_t)ITEST_ASSEMBLY_DIGEST;
	info->pair_id = (uint32_t)ITEST_PAIR_ID_HASH;
	return 0;
}

int itest_rsync_start(uint16_t selector, uint8_t flags, uint32_t timeout_ms,
		      struct itest_rsync_info *info)
{
	ARG_UNUSED(timeout_ms);
	hrsync_calls++;
	hstart_n++;
	hstart_flags = flags;
	hstart_sel = selector;
	if (hstart_rc != 0) {
		return hstart_rc;
	}
	if (info == NULL) {
		return -EINVAL;
	}
	/* 对核把整组跑完了：结论与数字都从结果流里来，这里只回显 selector
	 * （线格式的对账项）并给一个内部计数用的执行端条数。 */
	info->selector = selector;
	info->group_cases = (uint16_t)hstart_n;
	return 0;
}

void itest_rsync_abort(uint32_t run_id)
{
	ARG_UNUSED(run_id);
	hrsync_calls++;
}

/* ------------------------------------------------ 结果面（真实帧） */

struct host_rec {
	uint32_t id;
	uint8_t status;
	uint8_t flags;
	uint16_t reason;
};

static uint16_t host_rec_crc(uint16_t crc, const struct host_rec *r)
{
	uint8_t b[ITEST_RES_RECORD_SIZE];

	itest_res_put_u32(&b[0], r->id);
	b[4] = r->status;
	b[5] = r->flags;
	itest_res_put_u16(&b[6], r->reason);
	return itest_res_crc16(crc, b, sizeof(b));
}

static void host_frame_init(struct itest_res_frame *f, uint8_t type,
			    uint32_t run_id, uint16_t seq)
{
	memset(f, 0, sizeof(*f));
	f->magic = ITEST_RES_MAGIC;
	f->type = type;
	f->seq = seq;
	f->run_id = run_id;
}

/* BEGIN + DATA* + END 三帧齐发，与次核的结果面同一份线格式（帧由
 * itest_res_frame_seal() 封口，判定层 itest_res_agg_*() 校验 CRC/序号）。 */
static int host_feed(struct itest_res_agg *agg, uint32_t run_id,
		     const struct host_rec *recs, uint16_t n)
{
	struct itest_res_frame f;
	uint16_t crc = 0xFFFFu;
	uint16_t seq = 0;
	int rc;

	for (uint16_t i = 0; i < n; i++) {
		crc = host_rec_crc(crc, &recs[i]);
	}

	host_frame_init(&f, ITEST_RES_RESULT_BEGIN, run_id, seq++);
	f.payload_len = ITEST_RES_PAYLOAD_MAX;
	itest_res_put_u16(&f.payload[0], n);
	itest_res_put_u16(&f.payload[2], crc);
	itest_res_frame_seal(&f);
	rc = itest_res_agg_begin(agg, &f);
	if (rc != 0) {
		return rc;
	}

	for (uint16_t i = 0; i < n; i += ITEST_RES_CASES_PER_FRAME) {
		uint16_t cnt = (uint16_t)(n - i);

		if (cnt > ITEST_RES_CASES_PER_FRAME) {
			cnt = ITEST_RES_CASES_PER_FRAME;
		}
		host_frame_init(&f, ITEST_RES_RESULT_DATA, run_id, seq++);
		f.payload_len = (uint16_t)(cnt * ITEST_RES_RECORD_SIZE);
		for (uint16_t k = 0; k < cnt; k++) {
			uint8_t *p = &f.payload[k * ITEST_RES_RECORD_SIZE];

			itest_res_put_u32(&p[0], recs[i + k].id);
			p[4] = recs[i + k].status;
			p[5] = recs[i + k].flags;
			itest_res_put_u16(&p[6], recs[i + k].reason);
		}
		itest_res_frame_seal(&f);
		if (hfeed_crc && i == 0u) {
			/* 封口之后改一个载荷字节：CRC 必须对不上。 */
			f.payload[0] ^= 0xFFu;
		}
		rc = itest_res_agg_data(agg, &f);
		if (rc != 0) {
			return rc;
		}
	}

	host_frame_init(&f, ITEST_RES_RESULT_END, run_id, seq++);
	f.payload_len = ITEST_RES_PAYLOAD_MAX;
	itest_res_put_u16(&f.payload[0], n);
	itest_res_put_u16(&f.payload[2], crc);
	itest_res_frame_seal(&f);
	return itest_res_agg_end(agg, &f);
}

int itest_rsync_finish(uint32_t run_id, uint32_t timeout_ms,
		       struct itest_res_agg *agg)
{
	static struct host_rec recs[ITEST_RES_AGG_MAX_CASES];
	uint16_t n;
	uint8_t status = ITEST_RES_PASS;
	uint16_t reason = ITEST_RES_R_NONE;

	ARG_UNUSED(timeout_ms);
	hrsync_calls++;
	if (agg == NULL) {
		return -EINVAL;
	}

	n = agg->cfg.expect_count;
	hexpect_n = n;
	hexpect_dispatch = 0;
	hexpect_sum += n;
	for (uint16_t i = 0; i < n; i++) {
		recs[i].id = agg->cfg.expect[i].case_id;
		recs[i].flags = agg->cfg.expect[i].flags;
		recs[i].status = status;
		recs[i].reason = reason;
		if ((recs[i].flags & ITEST_RES_CF_DISPATCH) != 0u) {
			hexpect_dispatch++;
			hexpect_dispatch_sum++;
		}
	}

	switch (hfeed_mode) {
	case HOST_FEED_NOTRUN:
		status = ITEST_RES_NOT_RUN;
		reason = ITEST_RES_R_NOT_RUN;
		break;
	case HOST_FEED_SKIP:
		status = ITEST_RES_SKIP;
		reason = ITEST_RES_R_SKIPPED;
		break;
	default:
		break;
	}
	for (uint16_t i = 0; i < n; i++) {
		recs[i].status = status;
		recs[i].reason = reason;
	}

	/* 单端失败：只把指定 case 改成 FAIL，其余不变。 */
	if (hfeed_fail_id != 0u) {
		for (uint16_t i = 0; i < n; i++) {
			if (recs[i].id == hfeed_fail_id) {
				recs[i].status = ITEST_RES_FAIL;
				recs[i].reason = ITEST_RES_R_ASSERT;
			}
		}
	}

	/* 少报一条（缺片） */
	if (hfeed_mode == HOST_FEED_MISSING && n > 0u) {
		n--;
	}
	/* 重复一条（同一 case_id 在同一批出现两次） */
	if (hfeed_mode == HOST_FEED_DUP && n > 0u &&
	    n + 1u < (uint16_t)ITEST_RES_AGG_MAX_CASES) {
		recs[n] = recs[0];
		n++;
	}
	/* 多报一条（从没在期待集里的 id） */
	if (hfeed_mode == HOST_FEED_UNKNOWN &&
	    n + 1u < (uint16_t)ITEST_RES_AGG_MAX_CASES) {
		recs[n].id = 0xdead0001u;
		recs[n].status = ITEST_RES_PASS;
		recs[n].flags = 0u;
		recs[n].reason = ITEST_RES_R_NONE;
		n++;
	}

	if (hfinish_rc != 0) {
		return hfinish_rc;
	}
	return host_feed(agg, run_id, recs, n);
}

/* --------------------------------------------- 配对 / 清单（桩） */

int itest_peer_wait_ready(uint32_t timeout_ms)
{
	ARG_UNUSED(timeout_ms);
	return 0;
}

int itest_peer_pair_check(enum itest_pair_verdict *verdict)
{
	if (verdict != NULL) {
		*verdict = ITEST_PAIR_OK;
	}
	return 0;
}

/* 清单协商的传输端：主机上没有对核 mbox。裁剪逻辑用真实现
 * （core/itest_inventory.c 的 ready/has），但清单永远取不到 —— 于是候选行
 * 按“存在”处理，既有 fixture 的期待集不受影响。 */
int itest_peer_request_inventory(uint32_t start, uint32_t timeout_ms,
				 uint32_t *total,
				 uint32_t ids[ITEST_INVENTORY_CHUNK])
{
	ARG_UNUSED(start);
	ARG_UNUSED(timeout_ms);
	ARG_UNUSED(ids);
	if (total != NULL) {
		*total = 0;
	}
	return -ENOTSUP;
}

const char *itest_peer_pair_verdict_str(enum itest_pair_verdict v)
{
	ARG_UNUSED(v);
	return "ok (host stub)";
}
