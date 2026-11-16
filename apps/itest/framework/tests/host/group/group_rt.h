/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归（组运行器）的运行时替身接口。
 *
 * 这一层的唯一职责：把 core/itest_run.c 与 core/itest_watchdog.c 需要的外部
 * 世界做成**可在主机上驱动、可观测**的样子 ——
 *   - 内核面：printk（带时间戳的捕获）、k_uptime_get_32、k_msleep、线程；
 *   - ztest 面：注册表 + 跑套件（可以注入"卡住"与"失败"）；
 *   - 对核面：itest_peer_* / itest_rsync_* 的桩（并计数调用次数）；
 *   - 结果面：itest_rsync_finish() 用**真实帧**回放 agg->cfg.expect，
 *     于是"期待集里到底有几条、其中几条是 target"是从判定层的输入里数出来
 *     的，而不是从 itest_run.c 的内部静态量里读出来的。
 */
#ifndef HOST_GROUP_RT_H_
#define HOST_GROUP_RT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "itest_res_agg.h"

/* 一个套件的替身：名字 + 注册用例数 + （可选）用例名表。
 *
 * tests == NULL 时按 case0..caseN-1 命名 —— 单用例套件在结果层会被规范化
 * 成 token "*"，名字是什么不影响 case_id。多用例套件（I3C controller 的
 * 34 条协议 test-id）必须给出真实名字：casecap 用 <suite>/<test> 算
 * case_id，逻辑清单里的常量必须与它逐字一致。 */
struct host_suite_def {
	const char *name;
	unsigned cases;
	const char *const *tests;
};

/* 逐用例注入（suite + test，test 传 NULL 或 "*" 表示该套件全部用例）。
 *   fail  -> 本次执行记一次断言失败（stats.fail_count）
 *   skip  -> 本次执行记一次 SKIP（stats.skip_count）
 *   hold  -> 本次执行根本不跑（不碰 stats）：模拟“这条端点本轮没报结果”
 * 同一 (suite,test) 重复设置是幂等的；host_clear_test_mods() 清空。 */
void host_set_test_fail(const char *suite, const char *test);
void host_set_test_skip(const char *suite, const char *test);
void host_set_test_hold(const char *suite, const char *test);
void host_clear_test_mods(void);

/* 对核结果流的内容/形态注入（默认全 PASS、按期待集逐条回）。
 * 这些开关改的是**线上到底发了什么**，不是 cpu1 的判定：验证的正是
 * “运输/内容不完整时，逻辑 case 不得被拼成 PASS”。 */
enum host_feed_mode {
	HOST_FEED_PASS = 0, /* 期待集逐条 PASS */
	HOST_FEED_NOTRUN,   /* 期待集逐条 NOT_RUN */
	HOST_FEED_SKIP,     /* 期待集逐条 SKIP */
	HOST_FEED_DUP,      /* 首条重复一次（agg 必须判 duplicate） */
	HOST_FEED_UNKNOWN,  /* 追加一条不在期待集里的 id（agg 必须判 unknown） */
	HOST_FEED_MISSING,  /* 少发最后一条（agg 必须判 missing） */
};

void host_set_feed_mode(enum host_feed_mode mode);
/* 让指定 case_id 回 FAIL（单端失败）。0 = 不注入。 */
void host_set_feed_fail_case(uint32_t case_id);
/* 把第一帧 DATA 的载荷改坏：CRC 校验必须失败，整批判运输不完整。 */
void host_set_feed_crc_corrupt(bool on);

/* 安装套件注册表（必须在第一次 itest_run_group() 之前调用）。 */
void host_ztest_install(const struct host_suite_def *defs, unsigned n);

/* 让 host_set_delay() 指定的套件在"跑"的时候睡这么久 —— 模拟一条永远
 * 不返回的用例。睡眠发生在 z_ztest_run_test_suite() 内部，也就是 deadline
 * 已经武装之后，正是要覆盖的那个窗口。 */
void host_set_delay(const char *suite, int32_t ms);

/* HELLO 的身份结论（默认 true）。false = “对核回了 HELLO_ACK，但四项里
 * 有一项对不上”（版本 / 摘要 / 配对 id / run_id 回显）—— 探手成功不等于
 * 可信，会话不得建立。 */
void host_set_hello_identity(bool ok);

/* 让 HELLO / START_GROUP 直接失败（例如 -ETIMEDOUT：对核不应答）。
 * 两者都发生在结果流之前，用来验证“会话没开成”与“流没回齐”这两条
 * 运输不完整路径同样会把逻辑端点判成 INCOMPLETE，而不是保留上一轮 PASS。 */
void host_set_rsync_hello_rc(int rc);
void host_set_rsync_start_rc(int rc);

/* 让 FINISH 直接失败（例如 -ETIMEDOUT：对核没回结果流）。 */
void host_set_finish_rc(int rc);

/* 本核实际跑过哪些套件、各跑了几次（按调用顺序）。 */
int host_ran_count(void);
const char *host_ran_name(int idx);
int host_ran_times(const char *name);

/* 对核会话被碰过几次（HELLO/START/FINISH/next_run_id 计数）。0 = 本轮
 * 根本没有开对核会话，这是"合法 0/0"的判据。 */
int host_rsync_calls(void);

/* 最近一次 START_GROUP 的 flags（ITEST_RES_F_NO_RUN 表示只建批次、
 * 用例由本核 controller 按总线 test-id 逐条触发）。 */
unsigned host_start_flags(void);

/* 最近一次 START_GROUP 的父组 selector（0 = 批量）。 */
unsigned host_start_selector(void);

/* START_GROUP 被发过几次。远端单项（`itest run <对核名字>`）必须**恰好
 * 一次** —— 既不能一次都不发（那就没有结果流），也不能像旧的一次性转发
 * 路径那样另开一条会话。 */
int host_peer_starts(void);

/* 最近一次 FINISH 交给判定层的期待集规模：总数、其中 dispatch（target）条数。 */
unsigned host_expect_count(void);
unsigned host_expect_dispatch(void);
/* 本轮（可能跨多个父组）的累计期待数；批跑断言用。 */
unsigned host_expect_sum(void);
unsigned host_expect_dispatch_sum(void);
void host_expect_sum_reset(void);

/* ---------------------------------------------------------------- 日志 */

void host_log_reset(void);
bool host_log_has(const char *needle);
/* 含 needle 的行数（断言“只有一条逻辑项行”这类形状）。 */
int host_log_count_of(const char *needle);
/* 第一条含 needle 的行的时刻（ms，程序起点算），没有则 -1。 */
int32_t host_log_find_ms(const char *needle);
/* 最后一条含 needle 的行（整行文本），没有则 NULL。 */
const char *host_log_find_last(const char *needle);
/* 第一条含 needle 的行的下标（输出序列里的位置），没有则 -1。
 * “本地日志先于结果行”就用两次查找的下标比较来断言。 */
int host_log_find_index(const char *needle);
void host_log_dump(void);

/* 程序起点算的毫秒数（与 k_uptime_get_32 同源）。 */
uint32_t host_now_ms(void);

#endif /* HOST_GROUP_RT_H_ */
