/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归：逐 case 结果回传（FINISH / 结果流）的状态机。
 *
 * 覆盖的是"结果帧没被确认"这一整条路径：某一片 RESULT_DATA 或 RESULT_END
 * 的 ACK 重试耗尽 -> 次核这一轮没送达 -> 同一个 run_id 的下一次 FINISH
 * 从缓存整份重发 -> 送达后 delivered 才成立。断言同时钉住三件事：
 *
 *   - 重发不重跑测试、不重新采集结果表（run_group / casecap_collect 不变）；
 *   - 重发不产生重复记录、不缺片（agg 的 received/duplicate/transport_ok）；
 *   - 快照只在 ABORT/新批次时释放（casecap_disarm），失败不释放。
 *
 * 会话边界面的回归（第 13~18 条）钉住 ABORT 的**受理条件**：只有存在活动
 * 会话且 run_id 与之相符的 ABORT 才释放快照并关闭会话；旧批 / 未来批 /
 * 未知批 / 重复 ABORT、以及被 deferred 押后处理的旧批 ABORT 都不得改变
 * 任何当前状态（也不回帧）。
 *
 * 第 19~27 条钉住“帧宽度/会话前置条件”这一层：
 *   - HELLO / START_GROUP / ACK 的 payload 宽度 0/15/16/17 —— 宽度是帧
 *     身份的一部分，15/16/17 字节的握手帧与 ACK 都不得改变任何状态；
 *   - 没有已验证 HELLO 会误时 START 一帧都不发（与 ABORT 之后一致）；
 *   - HELLO_ACK 的摘要不符时只算“有回复”、不算“可信”，仍不许 START；
 *   - 长父组预算只是上界（预算 10 分钟时 START 仍然立即返回）。
 *
 * 第 28~33 条钉住“身份与保留段”这一层（任务 99）：
 *   - 主机身份 fixture 必须真的生效（非零 pair id / 摘要），否则身份校验在
 *     主机上退化成 0 == 0；
 *   - 次核对 HELLO 的 16 字节 payload 逐项验证：app_id / digest / pair_id16 /
 *     run_id 不符 -> R_IDENTITY，proto_ver 不符 -> R_PROTO；全部不得回
 *     HELLO_ACK，也不得污染已有会话（不 disarm、不关会话）；
 *   - START_GROUP 的 payload[3] / payload[8..15] 任一非零 -> NACK R_PROTO，
 *     且不 arm、不运行、不拿缓存回执；
 *   - 主核收到保留段非零的 START_ACK -> -EPROTO，且本核会话作废；
 *   - ACK（长度 0 但有残留）/ NACK（长度 2 但尾部有残留）都不是回执，
 *     不能推进 stop-and-wait；
 *   - 收发两侧共用的 shape 谓词本身的契约。
 *
 * 跑的是固件真代码：core/itest_rsync.c 被编译两次（主核半边 + 次核半边），
 * 两条状态机通过 host_rt.c 的两根收件箱相连，见 run.sh。
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host_rt.h"
#include "itest_pair.h"
#include "itest_rsync.h"

#include <zephyr/kernel.h>

/* 主核半边的入口：与次核同名，编译期用 -D 改名（见 run.sh），
 * 所以这里按改名后的名字声明。 */
int host_primary_hello(uint32_t run_id, uint32_t timeout_ms,
		       struct itest_rsync_info *info);
int host_primary_start(uint16_t selector, uint8_t flags, uint32_t timeout_ms,
		       struct itest_rsync_info *info);
int host_primary_finish(uint32_t run_id, uint32_t timeout_ms,
			struct itest_res_agg *agg);
void host_primary_abort(uint32_t run_id);

static int fails;
static int scenario_n;
static const char *cur_scenario;

/* START_GROUP / START_ACK 的线上只有父组的 16 位 selector（任务 89）。
 * 这个数字来自 catalog 的 PARENTS 列，本 fixture 共用 group 套件那份 driver
 * 形状的 catalog（见 run.sh）：0x6e1b = 父组 `trng`。名字不上线，所以这里
 * 不能再传 "host" 之类的字符串。 */
#define HOST_SEL 0x6E1Bu

/* 第二个父组（adc_temper）：用来证明“被拒的 HELLO 没有把已验证的会话打掉”
 * —— 同批同 selector 会被幂等路径直接回缓存，看不出 hello_verified 还在不在；
 * 换一个父组就必然要过会话门禁。 */
#define HOST_SEL2 0xAE3Cu

#define CHECK(cond, ...)                                                       \
	do {                                                                   \
		if (!(cond)) {                                                 \
			printf("  FAIL [%s] %s:%d: ", cur_scenario, __func__,  \
			       __LINE__);                                      \
			printf(__VA_ARGS__);                                   \
			printf("\n");                                          \
			fails++;                                               \
		}                                                              \
	} while (0)

static struct itest_res_expect expect_tbl[8];

static void expect_init(void)
{
	for (unsigned i = 0; i < host_casecap_n; i++) {
		expect_tbl[i].case_id = host_casecap_tbl[i].rec.case_id;
		expect_tbl[i].suite = host_casecap_tbl[i].suite;
		expect_tbl[i].flags = 0;
	}
}

static void agg_init(struct itest_res_agg *agg, uint32_t run_id)
{
	struct itest_res_agg_cfg cfg = {
		.expect = expect_tbl,
		.expect_count = (uint16_t)host_casecap_n,
		.run_id = run_id,
	};

	itest_res_agg_init(agg, &cfg);
	itest_res_agg_note_identity(agg, true, ITEST_RES_PROTO_VERSION);
}

/* 建批次。flags=0 时次核会在 START 里真的跑一遍它自己的组（run_group+1），
 * ITEST_RES_F_NO_RUN 时只建批次。 */
static bool open_session(uint32_t run_id, uint8_t flags)
{
	struct itest_rsync_info info;
	int rc;

	memset(&info, 0, sizeof(info));
	rc = host_primary_hello(run_id, 2000, &info);
	if (rc != 0) {
		printf("  hello failed: %d\n", rc);
		return false;
	}
	if (!info.identity_ok) {
		printf("  hello identity mismatch\n");
		return false;
	}
	rc = host_primary_start(HOST_SEL, flags, 5000, &info);
	if (rc != 0) {
		printf("  start failed: %d\n", rc);
		return false;
	}
	return true;
}

/* 送达与否必须靠 END 判断：收到 ACK 只说明对面听懂了。 */
static bool delivered_ok(struct itest_res_agg *agg, int rc)
{
	struct itest_res_agg_report rep;

	itest_res_agg_report(agg, &rep);
	return rc == 0 && rep.transport_ok && rep.identity_ok &&
	       rep.received == host_casecap_n && rep.duplicate == 0 &&
	       rep.missing == 0 && rep.unknown == 0 &&
	       rep.verdict == ITEST_RES_VERDICT_PASS;
}

static void dump_report(const char *tag, struct itest_res_agg *agg, int rc)
{
	struct itest_res_agg_report rep;

	itest_res_agg_report(agg, &rep);
	printf("    %s rc=%d transport=%d received=%u dup=%u missing=%u "
	       "verdict=%u reason=%s\n", tag, rc, (int)rep.transport_ok,
	       (unsigned)rep.received, (unsigned)rep.duplicate,
	       (unsigned)rep.missing, (unsigned)rep.verdict,
	       itest_res_reason_str(rep.reason));
}

static void scenario(const char *name)
{
	cur_scenario = name;
	scenario_n++;
	host_trace_reset();
	if (host_verbose) {
		printf("  -- %s\n", name);
	}
}

/* trace 里匹配 (方向, 类型, run_id) 的条数：用来把"同一 seq、不同批次"的帧
 * 分开数（比如两轮各自的 RESULT_BEGIN 都是 seq=1）。 */
static unsigned trace_run_count(uint8_t dir, uint8_t type, uint32_t run_id)
{
	unsigned n = 0;

	for (unsigned i = 0; i < host_trace_len(); i++) {
		const struct host_trace_ent *e = host_trace_at(i);

		if (e != NULL && e->dir == dir && e->type == type &&
		    e->run_id == run_id) {
			n++;
		}
	}
	return n;
}

/* 第一条匹配 (方向, 类型, seq) 且 dropped 相符（传 -1 不限）的下标；没找到返回 -1。
 * 用来钉时序：deferred 处理出来的 HELLO_ACK 必须晚于被吞掉的那次 END ACK。 */
static int trace_index(uint8_t dir, uint8_t type, uint16_t seq, int dropped)
{
	for (unsigned i = 0; i < host_trace_len(); i++) {
		const struct host_trace_ent *e = host_trace_at(i);

		if (e == NULL || e->dir != dir || e->type != type ||
		    e->seq != seq) {
			continue;
		}
		if (dropped >= 0 && (int)e->dropped != dropped) {
			continue;
		}
		return (int)i;
	}
	return -1;
}

/* 最后一条匹配 (方向, 类型, seq) 的下标；seq 传 0xFFFF 表示不限。没找到返回 -1。
 * 用来钉"某一帧的重传已经全部发完"（重传最后一次的位置）。 */
static int trace_last_index(uint8_t dir, uint8_t type, uint16_t seq)
{
	for (unsigned i = host_trace_len(); i > 0u; i--) {
		const struct host_trace_ent *e = host_trace_at(i - 1u);

		if (e != NULL && e->dir == dir && e->type == type &&
		    (seq == 0xFFFFu || e->seq == seq)) {
			return (int)(i - 1u);
		}
	}
	return -1;
}

/* 等某类帧在 trace 里累计到至少 n 条。次核"已经进入旧批结果流的停等窗口"
 * 的唯一可观测标志，就是它开始发结果流了。 */
static bool wait_trace(uint8_t dir, uint8_t type, uint16_t seq, unsigned at_least,
		       unsigned timeout_ms)
{
	uint32_t deadline = k_uptime_get_32() + timeout_ms;

	for (;;) {
		if (host_trace_count(dir, type, seq) >= at_least) {
			return true;
		}
		if ((int32_t)(k_uptime_get_32() - deadline) > 0) {
			return false;
		}
		k_msleep(1);
	}
}

/* 往次核收件箱投一条**形状不规范**的回执：宽度字段看着对，但保留段带着
 * 残留内容（契约见 itest_res_proto.h 的“保留段的硬契约”）。
 *   ACK  : payload_len == 0，但 16 字节里残留了垃圾；
 *   NACK : payload_len == 2，reason 后面还跟着垃圾。
 * 两条如果被当成确认/拒收，就会把对核的 stop-and-wait 推到下一帧。 */
static void post_tail_garbage_receipt(uint8_t type, uint16_t seq,
				      uint32_t run)
{
	struct itest_res_frame f;

	memset(&f, 0, sizeof(f));
	f.magic = ITEST_RES_MAGIC;
	f.type = type;
	f.seq = seq;
	f.run_id = run;
	if (type == ITEST_RES_NACK) {
		itest_res_put_u16(&f.payload[0], ITEST_RES_R_PROTO);
		f.payload_len = 2u;
		f.payload[3] = 0x99u; /* 保留段非零：同形但不是本协议的回执 */
	} else {
		f.payload_len = 0u;   /* 长度说“空”，缓冲里却有残留 */
		f.payload[5] = 0x7Fu;
	}
	itest_res_frame_seal(&f);
	host_inject_to_secondary(&f);
}

/* 1. 没有建立批次就收到 FINISH：回 NACK，且不允许吐出任何结果帧。 */
static void t_finish_without_session(void)
{
	struct itest_res_agg agg;
	uint32_t run = 0xB0000001u;
	int rc;

	scenario("finish_without_session");
	agg_init(&agg, run);
	rc = host_primary_finish(run, 400, &agg);
	CHECK(rc == -EPROTO, "无会话的 FINISH 应该回 NACK(%d)，实际 rc=%d",
	      -EPROTO, rc);
	CHECK(host_trace_results(HOST_DIR_S2P) == 0, "无会话不该吐结果帧");
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, 0xFFFFu) >= 1,
	      "应该回一个 NACK");
}

/* 2. 正常一轮：结果必须完整收齐，判定 PASS（这条同时钉住帧序号基线）。 */
static void t_happy_path(void)
{
	struct itest_res_agg agg;
	struct host_counts c0 = host_counts;
	uint32_t run = 0xB0000002u;
	int rc;

	scenario("happy_path");
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");
	CHECK(host_counts.casecap_arm == c0.casecap_arm + 1, "批次应该 arm 一次");

	agg_init(&agg, run);
	rc = host_primary_finish(run, 3000, &agg);
	CHECK(delivered_ok(&agg, rc), "整表应该被完整收下");
	if (rc != 0 || !delivered_ok(&agg, rc)) {
		dump_report("happy", &agg, rc);
	}
	CHECK(host_counts.casecap_collect == c0.casecap_collect + 1,
	      "结果表只建一次（实际 +%u）",
	      host_counts.casecap_collect - c0.casecap_collect);
	CHECK(host_counts.run_group == c0.run_group, "NO_RUN 批次不该跑组");
	/* BEGIN 1 + 3 个 DATA（每帧 2 条）+ END = 5 帧 */
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1) == 1,
	      "BEGIN 应该只发一次");
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_DATA, 0xFFFFu) == 3,
	      "DATA 帧数不对：%u",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_DATA, 0xFFFFu));
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_END, 5) == 1,
	      "END 应该只发一次");
}

/* 3. 已送达之后再来同一个 run_id 的 FINISH：只补 ACK。
 *    不重发整份、不重新建表、不释放快照 —— 否则 cpu1 会把同一批聚合两次
 *    或者把一个已经收齐的快照丢掉。 */
static void t_duplicate_finish_after_delivered(void)
{
	struct itest_res_agg agg;
	struct host_counts c0;
	uint32_t run = 0xB0000003u;
	const uint16_t fin_seq = 0x0707u;
	int rc;

	scenario("duplicate_finish_after_delivered");
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");
	agg_init(&agg, run);
	rc = host_primary_finish(run, 3000, &agg);
	CHECK(delivered_ok(&agg, rc), "第一轮就该收齐");
	if (rc != 0) {
		dump_report("first", &agg, rc);
	}

	host_trace_reset();
	c0 = host_counts;
	host_post_to_secondary(ITEST_RES_FINISH, fin_seq, run);
	k_msleep(200);

	CHECK(host_trace_results(HOST_DIR_S2P) == 0,
	      "已送达后的重复 FINISH 不许再发结果帧（实际 %u 帧）",
	      host_trace_results(HOST_DIR_S2P));
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_ACK, fin_seq) == 1,
	      "重复 FINISH 应该只补一个 ACK");
	CHECK(host_counts.casecap_collect == c0.casecap_collect,
	      "重复 FINISH 不许重新建表");
	CHECK(host_counts.casecap_disarm == c0.casecap_disarm,
	      "重复 FINISH 不许释放快照");
}

/* 公共的"失败 -> 重试 -> 送达"流程。
 *   dir/type/seq        要丢掉的帧（S2P 结果帧/END 丢失、P2S ACK 丢失）
 *   run_group_in_start  建批次时让次核真跑一遍组，用来证明重发不重跑
 *
 * 两轮收口都走 cpu1 真实的 itest_rsync_finish（含 200 ms 重发、迟到帧
 * 过滤、agg 判定）；两轮之间不 ABORT，快照必须原样留着。 */
static void retry_flow(const char *name, uint32_t run, uint8_t dir, uint8_t type,
		       uint16_t seq, bool run_group_in_start)
{
	struct itest_res_agg agg1, agg2;
	struct host_counts c_fail;
	uint8_t flags = run_group_in_start ? 0u : ITEST_RES_F_NO_RUN;
	int rc1, rc2;

	scenario(name);
	CHECK(open_session(run, flags), "建批次失败");
	if (run_group_in_start) {
		CHECK(host_counts.run_group == 1u,
		      "START 应该真跑一遍组（实际 %u）", host_counts.run_group);
	}

	/* 第一次收口：指定的那一帧永远得不到确认，次核的 3 次重传全部耗尽。 */
	host_drop_frame(dir, type, seq);
	agg_init(&agg1, run);
	rc1 = host_primary_finish(run, 1200, &agg1);
	CHECK(rc1 != 0, "结果没送达就不能返回成功");
	dump_report("failed", &agg1, rc1);
	CHECK(host_trace_dropped(dir, type, seq) >= ITEST_RSYNC_TX_ATTEMPTS,
	      "丢帧后次核应该重传到上限（实际丢了 %u 帧）",
	      host_trace_dropped(dir, type, seq));
	CHECK(host_trace_dropped(dir, type, seq) % ITEST_RSYNC_TX_ATTEMPTS == 0,
	      "每轮重传次数应该是 %u 的整数倍（实际 %u）",
	      (unsigned)ITEST_RSYNC_TX_ATTEMPTS,
	      host_trace_dropped(dir, type, seq));

	/* 这一轮失败后 cpu1 可能还在重发 FINISH（直到它自己的超时）。等次核把
	 * 队列里剩下的都处理完再继续，否则第二次收口会与上一轮的残流交织。
	 * 丢帧策略仍然生效，所以这些重试照样失败、delivered 仍然是 false。 */
	CHECK(host_fence(30000), "次核没能回到空闲");
	host_drop_clear();
	c_fail = host_counts;

	/* 第二次收口：链路恢复，同一个 run_id 再来一次 FINISH。
	 * 次核必须从缓存整份重发 —— 不重跑测试、不重新采集结果表。 */
	agg_init(&agg2, run);
	rc2 = host_primary_finish(run, 3000, &agg2);
	CHECK(delivered_ok(&agg2, rc2), "重试必须把缓存结果送达");
	if (rc2 != 0 || !delivered_ok(&agg2, rc2)) {
		dump_report("retry", &agg2, rc2);
	}
	CHECK(host_counts.casecap_collect == c_fail.casecap_collect,
	      "重发不许重新采集结果表（实际 +%u）",
	      host_counts.casecap_collect - c_fail.casecap_collect);
	CHECK(host_counts.run_group == c_fail.run_group,
	      "重发不许重跑测试组（实际 +%u）",
	      host_counts.run_group - c_fail.run_group);
	CHECK(host_counts.casecap_disarm == c_fail.casecap_disarm,
	      "失败后不许释放快照（disarm +%u）",
	      host_counts.casecap_disarm - c_fail.casecap_disarm);
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1) >= 2,
	      "重试必须重发 BEGIN（实际 %u 次）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1));
}

/* 4. 一个 RESULT_DATA 帧整帧丢失（次核的重传也丢）。 */
static void t_retry_data_frame_lost(void)
{
	retry_flow("retry_data_frame_lost", 0xB0000004u, HOST_DIR_S2P,
		   ITEST_RES_RESULT_DATA, 3, true);
}

/* 5. RESULT_DATA 到了、但它的 ACK 一直丢失：cpu1 已经入账，次核却认为没送达。
 *    重发时那一帧的 seq 已经小于期待值，只补 ACK、不重复入账。 */
static void t_retry_data_ack_lost(void)
{
	retry_flow("retry_data_ack_lost", 0xB0000005u, HOST_DIR_P2S,
		   ITEST_RES_ACK, 3, false);
}

/* 6. RESULT_END 帧丢失（次核在 END 上重传耗尽）。 */
static void t_retry_end_frame_lost(void)
{
	retry_flow("retry_end_frame_lost", 0xB0000006u, HOST_DIR_S2P,
		   ITEST_RES_RESULT_END, 5, false);
}

/* 7. 错批的 FINISH（run_id 不符）：回 NACK，不碰快照，不吐结果帧；
 *    随后本批的 FINISH 仍然能正常送达（快照没被这次错批破坏）。 */
static void t_wrong_run_finish(void)
{
	struct itest_res_agg agg;
	struct host_counts c0;
	uint32_t run = 0xB0000007u;
	const uint16_t bad_seq = 0x0808u;
	int rc;

	scenario("wrong_run_finish");
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");

	host_trace_reset();
	c0 = host_counts;
	host_post_to_secondary(ITEST_RES_FINISH, bad_seq, run ^ 0xFFu);
	k_msleep(200);
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, bad_seq) == 1,
	      "错批 FINISH 应该回 NACK");
	CHECK(host_trace_results(HOST_DIR_S2P) == 0, "错批 FINISH 不该吐结果帧");
	CHECK(host_counts.casecap_collect == c0.casecap_collect &&
	      host_counts.casecap_disarm == c0.casecap_disarm,
	      "错批 FINISH 不许动快照");

	agg_init(&agg, run);
	rc = host_primary_finish(run, 3000, &agg);
	CHECK(delivered_ok(&agg, rc), "错批 FINISH 之后本批仍应能送达");
	if (rc != 0) {
		dump_report("after-bad-run", &agg, rc);
	}
	CHECK(host_counts.casecap_collect == c0.casecap_collect + 1,
	      "本批仍然只建一次表");
}

/* 8. 失败之后快照仍然保留，只有 ABORT 才释放；之后的 FINISH 只能得到 NACK。 */
static void t_abort_releases_snapshot(void)
{
	struct itest_res_agg agg;
	struct host_counts c0, c1;
	uint32_t run = 0xB0000008u;
	int rc;

	scenario("abort_releases_snapshot");
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");
	c0 = host_counts;

	host_drop_frame(HOST_DIR_S2P, ITEST_RES_RESULT_DATA, 3);
	agg_init(&agg, run);
	rc = host_primary_finish(run, 900, &agg);
	CHECK(rc != 0, "丢帧这一轮不能成功");

	/* 等收件箱里剩下的 FINISH 重传都处理完，再验证“失败本身不释放快照”。 */
	CHECK(host_fence(30000), "次核没能回到空闲");
	host_drop_clear();
	c1 = host_counts;
	CHECK(c1.casecap_disarm == c0.casecap_disarm,
	      "失败本身不许释放快照（disarm +%u）",
	      c1.casecap_disarm - c0.casecap_disarm);
	CHECK(c1.casecap_collect == c0.casecap_collect + 1,
	      "整轮重试只采集一次结果表（collect +%u）",
	      c1.casecap_collect - c0.casecap_collect);

	host_primary_abort(run);
	CHECK(host_fence(5000), "ABORT 应该被处理");
	CHECK(host_counts.casecap_disarm == c1.casecap_disarm + 1,
	      "ABORT 必须释放快照（disarm +%u）",
	      host_counts.casecap_disarm - c1.casecap_disarm);

	host_trace_reset();
	agg_init(&agg, run);
	rc = host_primary_finish(run, 600, &agg);
	CHECK(rc == -EPROTO, "会话已释放：FINISH 只应得到 NACK(%d)，实际 %d",
	      -EPROTO, rc);
	CHECK(host_trace_results(HOST_DIR_S2P) == 0, "释放之后不该吐结果帧");
}

/* 9. 迟到 ACK / 错批 ACK：次核空闲时收到它们必须当噪声丢掉，
 *    随后的正常一轮不受影响。 */
static void t_late_ack_is_noise(void)
{
	struct itest_res_agg agg;
	uint32_t run = 0xB0000009u;
	int rc;

	scenario("late_ack_is_noise");
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");

	host_post_to_secondary(ITEST_RES_ACK, 1u, run);        /* 本轮之前的残帧 */
	host_post_to_secondary(ITEST_RES_ACK, 3u, run ^ 0x1u);  /* 别批的残帧 */
	k_msleep(150);

	agg_init(&agg, run);
	rc = host_primary_finish(run, 3000, &agg);
	CHECK(delivered_ok(&agg, rc), "迟到 ACK 不该影响本轮结果");
	if (rc != 0) {
		dump_report("after-late-ack", &agg, rc);
	}
}

/* 10. END 的 ACK 丢了（run42 实测形状）：主核这一轮 finish 照样成功 —— 它已经
 *     收到 END，看不到 ACK 丢失；次核却因为没等到 END 的 ACK 而认为"没送达"，
 *     还在按 3x60 ms 重传。主核不等、不 abort，立刻开下一轮，HELLO 就正好落
 *     在次核等旧 ACK 的窗口里。
 *
 *     修复前：HELLO 被那段停等循环当成"别批的迟到帧"吃掉，主核 2 s 预算花光
 *     得 -ETIMEDOUT（实板 -110），下一轮直接报"cpu2 不在线"。修复后：HELLO
 *     被受控挂起，窗口一退出就处理，新会话的 START/FINISH 全链成功；旧批快照
 *     的 delivered 保持 false（它确实没被确认过），只由新会话 HELLO 合法释放一次。 */
static void t_end_ack_lost_then_next_round(void)
{
	struct itest_res_agg agg, agg2;
	struct itest_rsync_info info;
	struct host_counts c0;
	uint32_t run1 = 0xB000000Au;
	uint32_t run2 = 0xB000000Bu;
	uint32_t t0, elapsed;
	int ack_idx, ha_idx;
	int rc;

	scenario("end_ack_lost_then_next_round");
	CHECK(open_session(run1, ITEST_RES_F_NO_RUN), "建批次失败");
	c0 = host_counts;

	/* 只丢主核回的 END ACK：次核会一直重传 END，主核那边却已经收工。 */
	host_trace_reset();
	host_drop_frame(HOST_DIR_P2S, ITEST_RES_ACK, 5);
	agg_init(&agg, run1);
	rc = host_primary_finish(run1, 3000, &agg);
	CHECK(rc == 0, "END 已到达主核，本轮 finish 必须返回 0（实际 %d）", rc);
	CHECK(delivered_ok(&agg, rc), "本轮结果在主核侧应该完整");
	CHECK(host_trace_dropped(HOST_DIR_P2S, ITEST_RES_ACK, 5) >= 1,
	      "END 的 ACK 确实丢了（否则这条场景没意义）");

	/* 不等、不 abort：立刻下一轮。HELLO 会落在次核等旧 ACK 的窗口里。 */
	memset(&info, 0, sizeof(info));
	t0 = k_uptime_get_32();
	rc = host_primary_hello(run2, ITEST_RSYNC_HELLO_BUDGET_MS, &info);
	elapsed = k_uptime_get_32() - t0;
	CHECK(rc == 0, "下一轮 HELLO 不能被旧会话的停等吞掉（rc=%d, %u ms）", rc,
	      (unsigned)elapsed);
	CHECK(info.identity_ok, "HELLO_ACK 的身份字段应该正常");
	CHECK(elapsed >= 100u,
	      "HELLO 应该等旧会话停等退出（deferred）才被处理，实际 %u ms",
	      (unsigned)elapsed);
	CHECK(elapsed < ITEST_RSYNC_HELLO_BUDGET_MS,
	      "HELLO 必须在原预算内成功（实际 %u ms）", (unsigned)elapsed);
	ack_idx = trace_index(HOST_DIR_P2S, ITEST_RES_ACK, 5, 1);
	ha_idx = trace_index(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 1, -1);
	CHECK(ack_idx >= 0 && ha_idx >= 0 && ha_idx > ack_idx,
	      "HELLO_ACK 必须晚于被吞的那次 END ACK（ack=%d, hello_ack=%d）",
	      ack_idx, ha_idx);

	host_drop_clear();
	/* 旧批的迟到帧：END ACK 又补了一次（进次核），上一轮的 END 重传（进主核）。
	 * 两条状态机都只能当噪声。 */
	host_post_to_secondary(ITEST_RES_ACK, 5, run1);
	host_post_to_primary(ITEST_RES_RESULT_END, 5, run1);
	k_msleep(80);

	rc = host_primary_start(HOST_SEL, ITEST_RES_F_NO_RUN, 5000, &info);
	CHECK(rc == 0, "下一轮 START 必须成功（rc=%d）", rc);
	agg_init(&agg2, run2);
	rc = host_primary_finish(run2, 3000, &agg2);
	CHECK(delivered_ok(&agg2, rc), "下一轮必须完整收齐");
	if (rc != 0 || !delivered_ok(&agg2, rc)) {
		dump_report("next-round", &agg2, rc);
	}

	/* 跨会话纪律：两批都 NO_RUN（不许重跑用例），每批各定稿一次结果表，
	 * 旧快照只由新会话 HELLO 释放一次，旧批也不许再吐一份结果。 */
	CHECK(host_counts.run_group == c0.run_group, "两批都是 NO_RUN，不许跑组");
	CHECK(host_counts.casecap_collect == c0.casecap_collect + 2,
	      "每批各定稿一次结果表（实际 +%u）",
	      host_counts.casecap_collect - c0.casecap_collect);
	CHECK(host_counts.casecap_disarm == c0.casecap_disarm + 1,
	      "旧批快照只由新会话 HELLO 释放一次（实际 +%u）",
	      host_counts.casecap_disarm - c0.casecap_disarm);
	CHECK(trace_run_count(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, run1) == 1,
	      "旧批不许因为迟到帧再发一份结果（实际 %u 次）",
	      trace_run_count(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, run1));
	CHECK(trace_run_count(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, run2) == 1,
	      "新批只发一份结果（实际 %u 次）",
	      trace_run_count(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, run2));
	CHECK(host_fence(5000), "次核没能回到空闲");
}

/* 11. HELLO 这一帧自己丢了：重发间隔必须明显小于预算。
 *     修复前 HELLO 与 START_GROUP 共用 2 s 重发间隔、而预算也是 2 s：第一次
 *     发完就把预算等光，等于"只发一次"，丢一帧必然 -ETIMEDOUT。 */
static void t_hello_retry_covers_lost_frame(void)
{
	struct itest_rsync_info info;
	uint32_t run = 0xB000000Cu;
	uint32_t t0, elapsed;
	int rc;

	scenario("hello_retry_covers_lost_frame");
	host_drop_next(HOST_DIR_P2S, ITEST_RES_HELLO, 1); /* 只丢第一帧 */
	memset(&info, 0, sizeof(info));
	t0 = k_uptime_get_32();
	rc = host_primary_hello(run, ITEST_RSYNC_HELLO_BUDGET_MS, &info);
	elapsed = k_uptime_get_32() - t0;
	host_drop_clear();
	CHECK(rc == 0, "丢一帧 HELLO 之后必须靠重发成功（rc=%d）", rc);
	CHECK(info.identity_ok, "重发之后拿到的 HELLO_ACK 应该正常");
	CHECK(host_trace_dropped(HOST_DIR_P2S, ITEST_RES_HELLO, 1) == 1,
	      "应该只丢了一帧 HELLO（实际 %u）",
	      host_trace_dropped(HOST_DIR_P2S, ITEST_RES_HELLO, 1));
	CHECK(host_trace_count(HOST_DIR_P2S, ITEST_RES_HELLO, 1) >= 2,
	      "HELLO 必须真的重发过一次（实际 %u 次）",
	      host_trace_count(HOST_DIR_P2S, ITEST_RES_HELLO, 1));
	CHECK(elapsed >= ITEST_RSYNC_HELLO_RETRY_MS / 2u,
	      "第二帧应该在一个重发间隔左右补上（实际 %u ms）", (unsigned)elapsed);
	CHECK(elapsed < ITEST_RSYNC_HELLO_BUDGET_MS,
	      "HELLO 仍必须在预算内（实际 %u ms）", (unsigned)elapsed);
}

/* 12. 重复 HELLO / 重复 START 的幂等：每个 HELLO 都要回一次 HELLO_ACK（否则
 *     主核那一侧看起来就像丢失），但重复的 START 只补缓存回执，绝不再跑一遍。 */
static void t_duplicate_hello_start_idempotent(void)
{
	struct itest_res_agg agg;
	struct host_counts c0;
	uint32_t run = 0xB000000Du;
	int rc;

	scenario("duplicate_hello_start_idempotent");
	c0 = host_counts;

	host_trace_reset();
	for (int i = 0; i < 3; i++) {
		host_post_hello_to_secondary(1, run);
	}
	for (int i = 0; i < 2; i++) {
		/* flags 0 = 真的跑一遍（幂等断言靠 run_group 只 +1 来验）。 */
		host_post_start_to_secondary(HOST_SEL, 0u, 2, run);
	}
	CHECK(host_fence(5000), "次核没能把这些帧处理完");

	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 1) == 3,
	      "每个 HELLO 都要回一次 HELLO_ACK（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 1));
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_START_ACK, 2) == 2,
	      "重复 START 只补回执（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_START_ACK, 2));
	CHECK(host_counts.casecap_arm == c0.casecap_arm + 1,
	      "批次只 arm 一次（实际 +%u）",
	      host_counts.casecap_arm - c0.casecap_arm);
	CHECK(host_counts.run_group == c0.run_group + 1,
	      "重复 START 不许重跑测试（实际 +%u）",
	      host_counts.run_group - c0.run_group);

	/* 收口仍然正常，且只定稿一次结果表。 */
	agg_init(&agg, run);
	rc = host_primary_finish(run, 3000, &agg);
	CHECK(delivered_ok(&agg, rc), "重复握手之后仍然应该能收齐");
	if (rc != 0) {
		dump_report("after-dup-handshake", &agg, rc);
	}
	CHECK(host_counts.casecap_collect == c0.casecap_collect + 1,
	      "只定稿一次结果表（实际 +%u）",
	      host_counts.casecap_collect - c0.casecap_collect);
	CHECK(host_fence(5000), "次核没能回到空闲");
}

/* 13. 旧批 ABORT 不许踩当前会话（run42 实测形状）：run43 的 HELLO/START 已经
 *     活动时，一帧 CRC 合法、run_id 为 run42 的 ABORT 进来了。修复前
 *     handle_abort 不看 run_id：session_open 1->0、disarm +1，随后的 run43
 *     FINISH 只拿到 NACK(-EPROTO)，结果 0/5。修复后旧批 ABORT 必须完全
 *     不改变当前状态（不释放快照、不关会话、也不回帧），当前批照常收齐。 */
static void t_abort_old_run_keeps_current(void)
{
	struct itest_res_agg agg;
	struct host_counts c0;
	uint32_t run = 0xB0000010u;
	uint32_t old = run - 1u; /* 上一批的批号（run_id 由 cpu1 选，不连续） */
	const uint16_t seq = 0x0901u;
	int rc;

	scenario("abort_old_run_keeps_current");
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");
	CHECK(itest_rsync_session_open(), "START 之后次核会话应该是打开的");
	c0 = host_counts;
	host_trace_reset();

	host_post_to_secondary(ITEST_RES_ABORT, seq, old);
	CHECK(host_fence(5000), "旧批 ABORT 应该被处理");

	CHECK(host_counts.casecap_disarm == c0.casecap_disarm,
	      "旧批 ABORT 不许释放当前快照（disarm +%u）",
	      host_counts.casecap_disarm - c0.casecap_disarm);
	CHECK(itest_rsync_session_open(), "旧批 ABORT 不许关闭当前会话");
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, seq) == 0,
	      "旧批 ABORT 应当安全忽略，不回 NACK（实际 %u 帧）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, seq));

	agg_init(&agg, run);
	rc = host_primary_finish(run, 3000, &agg);
	CHECK(delivered_ok(&agg, rc), "旧批 ABORT 之后当前批仍然必须完整收齐");
	if (rc != 0 || !delivered_ok(&agg, rc)) {
		dump_report("after-old-abort", &agg, rc);
	}
	CHECK(host_counts.casecap_collect == c0.casecap_collect + 1,
	      "当前批只定稿一次结果表（实际 +%u）",
	      host_counts.casecap_collect - c0.casecap_collect);
}

/* 14. 未来批（还没宣布过的 run_id）的 ABORT：同样不许动当前会话，也不许
 *     "预先毒化"后面真的开到那个批号的那一轮。 */
static void t_abort_future_run_is_ignored(void)
{
	struct itest_res_agg agg;
	struct host_counts c0;
	uint32_t run = 0xB0000011u;
	uint32_t next = 0xB0000012u;
	const uint16_t seq = 0x0902u;
	int rc;

	scenario("abort_future_run_is_ignored");
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");
	c0 = host_counts;
	host_trace_reset();

	host_post_to_secondary(ITEST_RES_ABORT, seq, next);
	CHECK(host_fence(5000), "未来批 ABORT 应该被处理");
	CHECK(host_counts.casecap_disarm == c0.casecap_disarm,
	      "未来批 ABORT 不许释放当前快照（disarm +%u）",
	      host_counts.casecap_disarm - c0.casecap_disarm);
	CHECK(itest_rsync_session_open(), "未来批 ABORT 不许关闭当前会话");

	agg_init(&agg, run);
	rc = host_primary_finish(run, 3000, &agg);
	CHECK(delivered_ok(&agg, rc), "未来批 ABORT 不该影响当前批");
	if (rc != 0 || !delivered_ok(&agg, rc)) {
		dump_report("after-future-abort", &agg, rc);
	}

	/* 真的开到那个批号时一切照常。 */
	CHECK(open_session(next, ITEST_RES_F_NO_RUN), "下一批建批次失败");
	CHECK(host_counts.casecap_disarm == c0.casecap_disarm + 1,
	      "新批 HELLO 释放旧快照恰好一次（实际 +%u）",
	      host_counts.casecap_disarm - c0.casecap_disarm);
	CHECK(itest_rsync_session_open(), "新批会话应该是打开的");

	agg_init(&agg, next);
	rc = host_primary_finish(next, 3000, &agg);
	CHECK(delivered_ok(&agg, rc), "被 ABORT 预告过的那一批仍然必须能收齐");
	if (rc != 0 || !delivered_ok(&agg, rc)) {
		dump_report("future-run-real", &agg, rc);
	}
}

/* 15. 未知批 + 无活动会话的 ABORT：既不许误操作（多一次 disarm），也不许
 *     把会话"打开"；会话收口后本批 FINISH 只能拿到 NACK。 */
static void t_abort_unknown_run_without_session(void)
{
	struct itest_res_agg agg;
	struct host_counts c0;
	uint32_t run = 0xB0000013u;
	int rc;

	scenario("abort_unknown_run_without_session");
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");
	host_primary_abort(run);
	CHECK(host_fence(5000), "本批 ABORT 应该被处理");
	CHECK(!itest_rsync_session_open(), "本批 ABORT 必须关闭会话");
	c0 = host_counts;

	host_post_to_secondary(ITEST_RES_ABORT, 0x0903u, 0x0BADF00Du);
	CHECK(host_fence(5000), "未知批 ABORT 应该被处理");
	CHECK(host_counts.casecap_disarm == c0.casecap_disarm,
	      "无活动会话时 ABORT 不许再 disarm（disarm +%u）",
	      host_counts.casecap_disarm - c0.casecap_disarm);
	CHECK(!itest_rsync_session_open(), "无会话的 ABORT 不许把会话打开");

	host_trace_reset();
	agg_init(&agg, run);
	rc = host_primary_finish(run, 600, &agg);
	CHECK(rc == -EPROTO, "会话已收口：FINISH 只应得到 NACK(%d)，实际 %d",
	      -EPROTO, rc);
	CHECK(host_trace_results(HOST_DIR_S2P) == 0, "收口之后不该吐结果帧");
}

/* 16. 当前批的 ABORT 首次与重复：恰好释放一次（幂等），不重复 disarm、
 *     不重复建表，也不把状态带进下一会话。 */
static void t_abort_current_run_idempotent(void)
{
	struct itest_res_agg agg;
	struct host_counts c0, c1;
	uint32_t run = 0xB0000014u;
	uint32_t next = 0xB0000015u;
	int rc;

	scenario("abort_current_run_idempotent");
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");
	c0 = host_counts;
	host_trace_reset();

	host_post_to_secondary(ITEST_RES_ABORT, 0x0904u, run);
	CHECK(host_fence(5000), "本批 ABORT 应该被处理");
	CHECK(host_counts.casecap_disarm == c0.casecap_disarm + 1,
	      "本批 ABORT 必须恰好释放快照一次（实际 +%u）",
	      host_counts.casecap_disarm - c0.casecap_disarm);
	CHECK(!itest_rsync_session_open(), "本批 ABORT 必须关闭会话");

	c1 = host_counts;
	host_post_to_secondary(ITEST_RES_ABORT, 0x0905u, run);
	host_post_to_secondary(ITEST_RES_ABORT, 0x0906u, run);
	CHECK(host_fence(5000), "重复 ABORT 应该被处理");
	CHECK(host_counts.casecap_disarm == c1.casecap_disarm,
	      "重复 ABORT 不许再释放快照（实际 +%u）",
	      host_counts.casecap_disarm - c1.casecap_disarm);
	CHECK(host_counts.casecap_collect == c1.casecap_collect,
	      "ABORT 不许建表（collect +%u）",
	      host_counts.casecap_collect - c1.casecap_collect);
	CHECK(!itest_rsync_session_open(), "重复 ABORT 之后会话仍应是关闭的");
	CHECK(host_trace_results(HOST_DIR_S2P) == 0, "ABORT 之后不该吐结果帧");

	CHECK(open_session(next, ITEST_RES_F_NO_RUN), "下一批建批次失败");
	CHECK(host_counts.casecap_arm == c1.casecap_arm + 1,
	      "下一批只 arm 一次（实际 +%u）",
	      host_counts.casecap_arm - c1.casecap_arm);
	CHECK(host_counts.casecap_disarm == c1.casecap_disarm,
	      "无会话的 HELLO 不该再 disarm（实际 +%u）",
	      host_counts.casecap_disarm - c1.casecap_disarm);

	agg_init(&agg, next);
	rc = host_primary_finish(next, 3000, &agg);
	CHECK(delivered_ok(&agg, rc), "ABORT 之后下一批必须能完整收齐");
	if (rc != 0 || !delivered_ok(&agg, rc)) {
		dump_report("next-after-abort", &agg, rc);
	}
}

/* 17. deferred 旧 ABORT：旧批的 ABORT 与新批的 HELLO/START 一起排在收件箱里，
 *     到达顺序是 HELLO -> START -> ABORT，且必须等旧批结果流退出后才被处理 ——
 *     于是旧 ABORT 落地时新会话已经建立（晚处理的最危险叠法）。校验如果只看
 *     "收到过 ABORT"，新会话当场被打掉，随后的 FINISH 只能拿到 -EPROTO。 */
static void t_deferred_old_abort_cannot_hit_new_session(void)
{
	struct itest_res_agg agg;
	struct host_counts c0;
	uint32_t run_old = 0xB0000016u;
	uint32_t run_new = 0xB0000017u;
	int rc, last_begin, hello_ack;

	scenario("deferred_old_abort_cannot_hit_new_session");
	CHECK(open_session(run_old, ITEST_RES_F_NO_RUN), "建批次失败");
	c0 = host_counts;
	host_trace_reset();

	/* 手工投一帧旧批 FINISH，但主核不去 ACK：次核整份回传的第一帧会 3 次
	 * 重传才失败，这 ~180 ms 就是"次核还在等旧批 ACK"的窗口。 */
	host_post_to_secondary(ITEST_RES_FINISH, 0x0A00u, run_old);
	CHECK(wait_trace(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1, 1, 2000),
	      "次核应该开始回传旧批结果");

	/* 窗口里按到达顺序塞三帧：新批 HELLO、新批 START（只建批次）、旧批 ABORT。 */
	host_post_hello_to_secondary(1, run_new);
	host_post_start_to_secondary(HOST_SEL, ITEST_RES_F_NO_RUN, 2, run_new);
	host_post_to_secondary(ITEST_RES_ABORT, 3, run_old);
	CHECK(host_fence(30000), "次核没能把旧批残流与挂起帧处理完");

	last_begin = trace_last_index(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1);
	hello_ack = trace_index(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 1, -1);
	CHECK(hello_ack >= 0, "新批 HELLO 必须有回执");
	CHECK(last_begin >= 0 && hello_ack > last_begin,
	      "三帧必须挂起到旧批结果流退出之后才处理（hello_ack=%d, "
	      "last_begin=%d）", hello_ack, last_begin);

	CHECK(itest_rsync_session_open(), "新会话必须仍然打开（旧批 ABORT 被忽略）");
	CHECK(host_counts.casecap_disarm == c0.casecap_disarm + 1,
	      "旧快照只由新批 HELLO 释放一次（实际 +%u）",
	      host_counts.casecap_disarm - c0.casecap_disarm);
	CHECK(host_counts.run_group == c0.run_group, "两批都是 NO_RUN，不许跑组");

	/* 主核那边还有旧批残帧没人收（模拟主核上一轮已返回），先倒掉。 */
	(void)host_drain_primary_inbox();

	agg_init(&agg, run_new);
	rc = host_primary_finish(run_new, 3000, &agg);
	CHECK(delivered_ok(&agg, rc), "旧批 ABORT 之后新批必须完整收齐");
	if (rc != 0 || !delivered_ok(&agg, rc)) {
		dump_report("new-round-after-deferred-abort", &agg, rc);
	}
	CHECK(host_counts.casecap_collect == c0.casecap_collect + 2,
	      "旧批一次 + 新批一次（实际 +%u）",
	      host_counts.casecap_collect - c0.casecap_collect);
}

/* 18. 迟到的旧批回执与 ABORT 混在一起：ACK/NACK 只是噪声，ABORT 按批号
 *     分流 —— 旧批的不改状态，当前批的恰好生效一次。 */
static void t_late_old_ack_with_abort(void)
{
	struct itest_res_agg agg;
	struct host_counts c0, c1;
	uint32_t run = 0xB0000018u;
	uint32_t old = run - 3u;
	int rc;

	scenario("late_old_ack_with_abort");
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");
	c0 = host_counts;
	host_trace_reset();

	host_post_to_secondary(ITEST_RES_ACK, 5, old);
	host_post_to_secondary(ITEST_RES_NACK, 3, old);
	host_post_to_secondary(ITEST_RES_ABORT, 0x0A01u, old);
	CHECK(host_fence(5000), "迟到帧应该都被处理");

	CHECK(host_counts.casecap_disarm == c0.casecap_disarm,
	      "旧批迟到 ACK + 旧批 ABORT 不许动快照（disarm +%u）",
	      host_counts.casecap_disarm - c0.casecap_disarm);
	CHECK(itest_rsync_session_open(), "旧批迟到 ACK + 旧批 ABORT 不许关会话");

	agg_init(&agg, run);
	rc = host_primary_finish(run, 3000, &agg);
	CHECK(delivered_ok(&agg, rc), "迟到旧 ACK + 旧 ABORT 之后当前批必须收齐");
	if (rc != 0 || !delivered_ok(&agg, rc)) {
		dump_report("after-late-ack-abort", &agg, rc);
	}

	/* 反向叠法：当前批 ABORT 夹在旧批迟到 ACK 中间 —— 旧的仍是噪声，
	 * 当前批的恰好生效一次，后面的旧 ABORT 不再重复释放。 */
	c1 = host_counts;
	host_post_to_secondary(ITEST_RES_ACK, 5, old);
	host_post_to_secondary(ITEST_RES_ABORT, 0x0A02u, run);
	host_post_to_secondary(ITEST_RES_ABORT, 0x0A03u, old);
	CHECK(host_fence(5000), "ABORT 应该被处理");
	CHECK(host_counts.casecap_disarm == c1.casecap_disarm + 1,
	      "当前批 ABORT 恰好释放一次（实际 +%u）",
	      host_counts.casecap_disarm - c1.casecap_disarm);
	CHECK(!itest_rsync_session_open(), "当前批 ABORT 必须关闭会话");

	host_trace_reset();
	agg_init(&agg, run);
	rc = host_primary_finish(run, 600, &agg);
	CHECK(rc == -EPROTO, "收口后 FINISH 只应得到 NACK(%d)，实际 %d", -EPROTO,
	      rc);
	CHECK(host_trace_results(HOST_DIR_S2P) == 0, "收口之后不该吐结果帧");
}

/* 19. 没有验证过的 HELLO 会话时叫 START：一帧都不许发。
 *     START_GROUP 是“让对核开始跑”的唯一入口，身份未确认时发出去就等于
 *     拿一份来源不明的固件的执行结果去拼本核的结论。这一条必须在**任何**
 *     hello 之前跑（它验的是冷启动状态）。 */
static void t_start_without_hello(void)
{
	struct itest_rsync_info info;
	struct host_counts c0 = host_counts;
	int rc;

	scenario("start_without_hello");
	memset(&info, 0, sizeof(info));
	rc = host_primary_start(HOST_SEL, 0u, 400, &info);
	CHECK(rc == -EPROTO, "无会话的 START 必须回 -EPROTO(%d)，实际 %d", -EPROTO,
	      rc);
	CHECK(host_trace_count(HOST_DIR_P2S, ITEST_RES_START_GROUP, 0xFFFFu) == 0,
	      "无会话时 START_GROUP 一帧都不许发（实际 %u）",
	      host_trace_count(HOST_DIR_P2S, ITEST_RES_START_GROUP, 0xFFFFu));
	CHECK(!itest_rsync_session_open(), "次核不该因为一帧 START 就开会话");
	CHECK(host_counts.casecap_arm == c0.casecap_arm,
	      "被拒的 START 不许 arm 快照（实际 +%u）",
	      host_counts.casecap_arm - c0.casecap_arm);
}

/* 20. 入站 HELLO 的 payload 宽度 0 / 15 / 16 / 17。
 *     0 与 15 进 handle_hello，宽度不是 16 -> NACK；17 在收件箱入口就被当
 *     坏帧丢掉（连 NACK 都没有）；只有 16 字节才回 HELLO_ACK。三种情况下
 *     都不能动批次基线（casecap_arm）也不能建会话。 */
static void t_hello_payload_width(void)
{
	struct host_counts c0 = host_counts;
	const uint32_t run = 0xB000001Au;

	scenario("hello_payload_width");
	host_trace_reset();
	host_post_hello_raw_to_secondary(0x0C01u, run, 0u);
	host_post_hello_raw_to_secondary(0x0C02u, run, 15u);
	CHECK(host_fence(5000), "次核没处理完");
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, 0x0C01u) == 1,
	      "0 字节的 HELLO 必须回 NACK（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, 0x0C01u));
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, 0x0C02u) == 1,
	      "15 字节的 HELLO 必须回 NACK（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, 0x0C02u));

	/* 17 字节：入口门禁（payload_len > 16）直接丢，连回帧都没有。 */
	host_post_hello_raw_to_secondary(0x0C03u, run, 17u);
	CHECK(host_fence(5000), "次核没处理完");
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, 0x0C03u) == 0,
	      "17 字节的 HELLO 应该在入口被丢掉，不该回 NACK（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, 0x0C03u));
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 0xFFFFu) == 0,
	      "宽度不对的 HELLO 一律不许回 HELLO_ACK（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 0xFFFFu));
	CHECK(!itest_rsync_session_open(), "宽度不对的 HELLO 不许建会话");
	CHECK(host_counts.casecap_arm == c0.casecap_arm,
	      "宽度不对的 HELLO 不许 arm（实际 +%u）",
	      host_counts.casecap_arm - c0.casecap_arm);

	/* 16 字节（合法）：回执照发，证明前三条被拒的是宽度而不是内容。 */
	host_post_hello_to_secondary(0x0C04u, run);
	CHECK(host_fence(5000), "次核没处理完");
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 0x0C04u) == 1,
	      "16 字节的 HELLO 必须回 HELLO_ACK（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 0x0C04u));
}

/* 21. 入站 START_GROUP 的 payload 宽度 0 / 15 / 16 / 17。
 *     0 与 15 -> NACK；17 入口丢弃；都不能建会话、不能 arm。最后用 16 字节
 *     的合法 START 证明“坏帧没把已验证的 HELLO 会话毒化掉”。 */
static void t_start_payload_width(void)
{
	struct itest_rsync_info info;
	struct host_counts c0;
	const uint32_t run = 0xB000001Bu;
	int rc;

	scenario("start_payload_width");
	memset(&info, 0, sizeof(info));
	CHECK(host_primary_hello(run, 2000, &info) == 0 && info.identity_ok,
	      "握手失败");
	c0 = host_counts;
	host_trace_reset();

	host_post_start_raw_to_secondary(HOST_SEL, ITEST_RES_F_NO_RUN, 0x0D01u, run,
					 0u);
	host_post_start_raw_to_secondary(HOST_SEL, ITEST_RES_F_NO_RUN, 0x0D02u, run,
					 15u);
	CHECK(host_fence(5000), "次核没处理完");
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, 0x0D01u) == 1,
	      "0 字节的 START 必须回 NACK（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, 0x0D01u));
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, 0x0D02u) == 1,
	      "15 字节的 START 必须回 NACK（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, 0x0D02u));

	host_post_start_raw_to_secondary(HOST_SEL, ITEST_RES_F_NO_RUN, 0x0D03u, run,
					 17u);
	CHECK(host_fence(5000), "次核没处理完");
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, 0x0D03u) == 0,
	      "17 字节的 START 应该在入口被丢掉（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, 0x0D03u));
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_START_ACK, 0xFFFFu) == 0,
	      "宽度不对的 START 一律不许回 START_ACK（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_START_ACK, 0xFFFFu));
	CHECK(!itest_rsync_session_open(), "宽度不对的 START 不许建会话");
	CHECK(host_counts.casecap_arm == c0.casecap_arm,
	      "宽度不对的 START 不许 arm（实际 +%u）",
	      host_counts.casecap_arm - c0.casecap_arm);

	/* 合法 16 字节：会话照常建立，坏帧没有毒化已验证的握手。 */
	rc = host_primary_start(HOST_SEL, ITEST_RES_F_NO_RUN, 5000, &info);
	CHECK(rc == 0, "合法 START 必须成功（rc=%d）", rc);
	CHECK(itest_rsync_session_open(), "合法 START 之后会话应该是打开的");
	CHECK(host_counts.casecap_arm == c0.casecap_arm + 1,
	      "合法 START 恰好 arm 一次（实际 +%u）",
	      host_counts.casecap_arm - c0.casecap_arm);
}

/* 22. 回执宽度 0 / 15 / 16 / 17（本文件里最尖的一条）。
 *
 *     次核在 BEGIN/DATA/END 上停等，等的回执是**空 payload 的 ACK**。
 *     15/16/17 字节的“ACK”如果被当成确认，一条来路不明的帧就能推进整份
 *     结果流（主核于是收到一份它从没确认过的表）。这里逐帧注入并断言：
 *       - DATA 一帧都不许出现（停等没被推进）；
 *       - BEGIN 必须重传（说明它一直在等真正的确认）；
 *       - 注入的那帧必须落在最后一次重传之前（证明它是在停等窗口里被
 *         当成噪声丢弃的，而不是“没赶上”）；
 *     最后用 0 字节的 ACK 做对照：它必须把流推到 DATA、直到 END。 */
static void t_ack_payload_width(void)
{
	static const uint16_t widths[] = { 15u, 16u, 17u };
	const uint32_t run = 0xB000001Cu;

	scenario("ack_payload_width");
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");

	for (unsigned i = 0; i < sizeof(widths) / sizeof(widths[0]); i++) {
		uint16_t fin_seq = (uint16_t)(0x0E10u + i);
		int ack_idx, begin_last;

		host_trace_reset();
		host_post_to_secondary(ITEST_RES_FINISH, fin_seq, run);
		CHECK(wait_trace(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1, 1, 3000),
		      "次核应该开始回传结果（%u 字节 ACK 那一轮）",
		      (unsigned)widths[i]);
		host_post_ack_raw_to_secondary(ITEST_RES_ACK, 1, run, widths[i]);
		k_msleep(400);

		CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_DATA,
				       0xFFFFu) == 0,
		      "%u 字节的 ACK 不能推进停等（DATA 已发 %u 帧）",
		      (unsigned)widths[i],
		      host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_DATA,
				       0xFFFFu));
		CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1) >=
			      ITEST_RSYNC_TX_ATTEMPTS,
		      "回执不被接受时必须重传到上限（实际 %u 次）",
		      host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1));
		ack_idx = trace_index(HOST_DIR_P2S, ITEST_RES_ACK, 1, -1);
		begin_last = trace_last_index(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1);
		CHECK(ack_idx >= 0 && begin_last > ack_idx,
		      "%u 字节的 ACK 必须落在停等窗口里（ack=%d, last_begin=%d）",
		      (unsigned)widths[i], ack_idx, begin_last);
	}

	/* 对照组：空 payload 才是确认，必须把流推进到 DATA，最后收成已送达。 */
	host_trace_reset();
	host_post_to_secondary(ITEST_RES_FINISH, 0x0E20u, run);
	CHECK(wait_trace(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1, 1, 3000),
	      "次核应该开始回传结果（对照组）");
	host_post_ack_raw_to_secondary(ITEST_RES_ACK, 1, run, 0u);
	CHECK(wait_trace(HOST_DIR_S2P, ITEST_RES_RESULT_DATA, 2, 1, 2000),
	      "0 字节的 ACK 必须把停等推进到 DATA");
	for (uint16_t seq = 2; seq <= 5u; seq++) {
		uint8_t want = (seq == 5u) ? ITEST_RES_RESULT_END :
					       ITEST_RES_RESULT_DATA;

		if (!wait_trace(HOST_DIR_S2P, want, seq, 1, 2000)) {
			CHECK(0, "结果帧 type=%u seq=%u 没出现", (unsigned)want,
			      (unsigned)seq);
			break;
		}
		host_post_ack_raw_to_secondary(ITEST_RES_ACK, seq, run, 0u);
	}
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_END, 5) == 1,
	      "对照组必须收成完整一份结果（END 实际 %u 次）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_END, 5));
	CHECK(host_fence(5000), "次核没能回到空闲");
	CHECK(open_session(run + 1u, ITEST_RES_F_NO_RUN), "下一批建批次失败");
	/* 把这一批收口：不让"上一个场景留下的活动会话"干扰后面对
	 * “失败握手不得建会话”的断言。 */
	host_primary_abort(run + 1u);
	CHECK(host_fence(5000), "次核没能回到空闲");
}

/* 23. 失败的握手不许放行 START。
 *     两个方向：
 *       (a) HELLO_ACK 的装配摘要被改坏：帧收到了（rc=0），但 identity_ok
 *           必须是 false，会话不得建立 -> START 一帧不发；
 *       (b) HELLO_ACK 的宽度是 15：宽度是帧身份的一部分，只能当噪声 ->
 *           靠一个重发间隔拿到好回执。 */
static void t_failed_handshake_blocks_start(void)
{
	struct itest_rsync_info info;
	const uint32_t run = 0xB0000031u;
	const uint32_t run2 = 0xB0000032u;
	uint32_t t0, elapsed;
	int rc;

	scenario("failed_handshake_blocks_start");
	memset(&info, 0, sizeof(info));
	/* HELLO_ACK 的 payload 形状（16 字节）不动，只把摘要改坏。 */
	host_trace_reset();
	host_poison_frame(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, -1, 1u);
	rc = host_primary_hello(run, 1200, &info);
	host_poison_clear();
	CHECK(rc == 0, "帧到达了就要返回 0（rc=%d）", rc);
	CHECK(!info.identity_ok, "摘要不符必须报 identity_ok=false");
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 1) >= 1,
	      "HELLO_ACK 应该到了（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 1));

	host_trace_reset();
	rc = host_primary_start(HOST_SEL, ITEST_RES_F_NO_RUN, 400, &info);
	CHECK(rc == -EPROTO, "身份不可信的会话不许 START（rc=%d）", rc);
	CHECK(host_trace_count(HOST_DIR_P2S, ITEST_RES_START_GROUP, 0xFFFFu) == 0,
	      "失败的握手之后 START_GROUP 一帧都不许发（实际 %u）",
	      host_trace_count(HOST_DIR_P2S, ITEST_RES_START_GROUP, 0xFFFFu));
	CHECK(!itest_rsync_session_open(), "失败的握手之后次核不该开会话");

	/* (b) 宽度不对的 HELLO_ACK：只毒第一帧，握手必须靠重发成功。 */
	host_trace_reset();
	host_poison_next(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 15, 0u);
	memset(&info, 0, sizeof(info));
	t0 = k_uptime_get_32();
	rc = host_primary_hello(run2, ITEST_RSYNC_HELLO_BUDGET_MS, &info);
	elapsed = k_uptime_get_32() - t0;
	CHECK(rc == 0, "坏宽度回执被当噪声后必须靠重发成功（rc=%d）", rc);
	CHECK(info.identity_ok, "重发拿到的 HELLO_ACK 身份应该正常");
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 1) >= 2,
	      "必须重发 HELLO 才拿到第二个回执（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 1));
	CHECK(elapsed >= ITEST_RSYNC_HELLO_RETRY_MS / 2u,
	      "宽度不对的回执不许当确认，必须等一个重发间隔（实际 %u ms）",
	      (unsigned)elapsed);

	rc = host_primary_start(HOST_SEL, ITEST_RES_F_NO_RUN, 5000, &info);
	CHECK(rc == 0, "恢复之后 START 必须成功（rc=%d）", rc);
	host_primary_abort(run2);
	CHECK(host_fence(5000), "次核没能回到空闲");
}

/* 24. ABORT 之后本核会话已清：下一个 START 必须重新握手，且一帧不发。 */
static void t_abort_then_start_sends_nothing(void)
{
	struct itest_rsync_info info;
	const uint32_t run = 0xB000001Fu;
	int rc;

	scenario("abort_then_start_sends_nothing");
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");
	CHECK(itest_rsync_session_open(), "START 之后次核会话应该是打开的");
	host_primary_abort(run);
	CHECK(host_fence(5000), "ABORT 应该被处理");
	CHECK(!itest_rsync_session_open(), "ABORT 之后次核会话必须关闭");

	host_trace_reset();
	memset(&info, 0, sizeof(info));
	rc = host_primary_start(HOST_SEL, ITEST_RES_F_NO_RUN, 400, &info);
	CHECK(rc == -EPROTO, "ABORT 之后 START 必须 -EPROTO(%d)（实际 %d）",
	      -EPROTO, rc);
	CHECK(host_trace_count(HOST_DIR_P2S, ITEST_RES_START_GROUP, 0xFFFFu) == 0,
	      "ABORT 之后 START_GROUP 一帧都不许发（实际 %u）",
	      host_trace_count(HOST_DIR_P2S, ITEST_RES_START_GROUP, 0xFFFFu));
}

/* 25. 父组预算 -> START 等待时间的边界。
 *     0 不能退化成“无超时”（用 watchdog 的缺省预算）；超过上界的值必须
 *     被夹住，否则 (int32_t) 差值判定会溢出、等于把超时关掉。 */
static void t_group_budget_bounds(void)
{
	static const struct {
		uint32_t parent;
		uint32_t want;
	} cases[] = {
		{ 0u, 60000u },                        /* 缺省 30 s + 运输余量 */
		{ 1u, 30001u },
		{ 240000u, 270000u },
		{ ITEST_DEADLINE_CEIL_MS, 630000u },
		{ ITEST_DEADLINE_CEIL_MS + 1u, 630000u },
		{ 0xFFFFFFFFu, 630000u },
	};

	scenario("group_budget_bounds");
	for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		uint32_t got = itest_rsync_group_budget(cases[i].parent);

		CHECK(got == cases[i].want,
		      "父组预算 %u ms 应等到 %u ms（实际 %u）",
		      (unsigned)cases[i].parent, (unsigned)cases[i].want,
		      (unsigned)got);
		CHECK(got <= ITEST_RSYNC_GROUP_BUDGET_MAX_MS,
		      "START 等待时间不许超过安全上界 %u ms（实际 %u）",
		      (unsigned)ITEST_RSYNC_GROUP_BUDGET_MAX_MS, (unsigned)got);
	}
}

/* 26. 长父组预算只是**上界**：预算 10 分钟时 START 仍然立即返回。
 *     把预算当等待时长（或在里面睡眠）会让整个 shell 卡死十分钟。 */
static void t_long_budget_start_returns_at_once(void)
{
	struct itest_rsync_info info;
	const uint32_t run = 0xB0000020u;
	const uint32_t budget = itest_rsync_group_budget(ITEST_DEADLINE_CEIL_MS);
	uint32_t t0, elapsed;
	int rc;

	scenario("long_budget_start_returns_at_once");
	memset(&info, 0, sizeof(info));
	CHECK(host_primary_hello(run, 2000, &info) == 0 && info.identity_ok,
	      "握手失败");
	t0 = k_uptime_get_32();
	rc = host_primary_start(HOST_SEL, ITEST_RES_F_NO_RUN, budget, &info);
	elapsed = k_uptime_get_32() - t0;
	CHECK(rc == 0, "长预算 START 必须成功（rc=%d）", rc);
	CHECK(elapsed < 2000u,
	      "预算是上界不是等待时长：%u ms 的预算下 START 仍应立即返回（实际 %u ms）",
	      (unsigned)budget, (unsigned)elapsed);
	CHECK(info.selector == HOST_SEL && info.run_id == run,
	      "回执必须回显本次的 selector/run（sel=0x%04x run=%08x）",
	      (unsigned)info.selector, (unsigned)info.run_id);
	host_primary_abort(run);
	CHECK(host_fence(5000), "次核没能回到空闲");
}

/* 27. run_id 0xFFFFFFFF 只是普通值：0 才是“没有批号”。整条链路（HELLO ->
 *     START -> FINISH -> ABORT）在最大批号上必须与其它值完全一样。 */
static void t_run_id_max_session(void)
{
	struct itest_res_agg agg;
	struct itest_rsync_info info;
	const uint32_t run = 0xFFFFFFFFu;
	int rc;

	scenario("run_id_max_session");
	memset(&info, 0, sizeof(info));
	rc = host_primary_hello(0u, 200, &info);
	CHECK(rc == -EINVAL, "run_id=0 不是合法批号（rc=%d）", rc);
	CHECK(host_primary_hello(run, 2000, &info) == 0 && info.identity_ok,
	      "run_id=0xFFFFFFFF 的握手必须正常");
	rc = host_primary_start(HOST_SEL, ITEST_RES_F_NO_RUN, 5000, &info);
	CHECK(rc == 0, "run_id=0xFFFFFFFF 的 START 必须成功（rc=%d）", rc);

	agg_init(&agg, run);
	rc = host_primary_finish(run, 3000, &agg);
	CHECK(delivered_ok(&agg, rc), "最大批号上的整份结果必须完整收下");
	if (rc != 0 || !delivered_ok(&agg, rc)) {
		dump_report("run-max", &agg, rc);
	}
	host_primary_abort(run);
	CHECK(host_fence(5000), "次核没能回到空闲");
}

/* 28. 主机用身份 fixture 必须真的生效。
 *     core/itest_pair.h 的兜底会在没有生成文件时把三个身份写成 0，那样
 *     “登记身份不符要被拒”在主机上就退化成 0 == 0，契约根本没被编译进去。 */
static void t_identity_fixture_active(void)
{
	scenario("host_identity_fixture");
	CHECK(ITEST_PAIR_ID_HASH != 0u, "host 身份 fixture 没有生效：pair id = 0");
	CHECK(ITEST_PEER_PAIR_ID_HASH != 0u,
	      "host 身份 fixture 没有生效：peer pair id = 0");
	CHECK(ITEST_ASSEMBLY_DIGEST != 0u,
	      "host 身份 fixture 没有生效：assembly digest = 0");
	/* 真实生成器对同一个 pair 的两个核写同一个哈希：这正是 hello_mask()
	 * 能对两核共用一份谓词的前提。 */
	CHECK(ITEST_PAIR_ID_HASH == ITEST_PEER_PAIR_ID_HASH,
	      "两核的 pair id 哈希必须一致（%u vs %u）",
	      (unsigned)ITEST_PAIR_ID_HASH, (unsigned)ITEST_PEER_PAIR_ID_HASH);
}

/* 29. 次核收到 HELLO 时**逐项**验身份（任务 98 的探针结论）。
 *
 *     旧实现只查 payload_len == 16 与 run_id 回显：一份版本对、摘要也
 *     “看起来对”但登记身份不同的镜像可以完成握手，然后拿到 START_GROUP
 *     去跑真实用例。这一条把 16 字节 payload 里的五项逐一改坏：
 *       - app_id / digest / pair_id16 / run_id 不符 -> R_IDENTITY；
 *       - proto_ver 不符 -> R_PROTO；
 *     并逐项断言：回 NACK、不回 HELLO_ACK、**不污染会话**（旧实现会清
 *     hello_verified，还会拿伪造的 run_id 去 disarm 当前批快照）。
 *     最后用另一个父组的合法 START 证明“已验证的会话还在”（同批同 selector
 *     会被幂等路径直回缓存，看不出会话门禁）。 */
static void t_hello_identity_rejected(void)
{
	static const struct {
		unsigned at;
		uint8_t mask;
		uint16_t reason;
		const char *what;
	} bad[] = {
		{ 0u, 0x01u, ITEST_RES_R_IDENTITY, "app_id@0（登记身份）" },
		{ 4u, 0xFFu, ITEST_RES_R_IDENTITY, "assembly_digest@4" },
		{ 8u, 0x01u, ITEST_RES_R_PROTO, "proto_ver@8（协议版本）" },
		{ 10u, 0x01u, ITEST_RES_R_IDENTITY, "pair_id16@10（登记身份）" },
		{ 12u, 0x01u, ITEST_RES_R_IDENTITY, "run_id 回显@12" },
	};
	struct itest_rsync_info info;
	struct host_counts c0;
	const uint32_t run = 0xB0000051u;
	const uint32_t bad_run = 0xB0000052u;

	scenario("hello_identity_rejected");
	/* 先建立一个已验证、快照已 arm 的活动会话：被拒的 HELLO 不许把它打掉。 */
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");
	c0 = host_counts;

	for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		struct itest_res_frame f;
		uint16_t seq = (uint16_t)(0x1001u + i);

		host_trace_reset();
		host_build_hello(&f, seq, bad_run);
		host_frame_xor_byte(&f, bad[i].at, bad[i].mask);
		host_inject_to_secondary(&f);
		CHECK(host_fence(5000), "次核没处理完");
		CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, seq) == 1,
		      "%s 不符必须回 NACK（实际 %u）", bad[i].what,
		      host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, seq));
		CHECK(host_trace_nack_reason(HOST_DIR_S2P, seq) == bad[i].reason,
		      "%s 不符的 reason 应该是 0x%04x（实际 0x%04x）",
		      bad[i].what, bad[i].reason,
		      host_trace_nack_reason(HOST_DIR_S2P, seq));
		CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, seq) == 0,
		      "%s 不符不许回 HELLO_ACK（实际 %u）", bad[i].what,
		      host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, seq));
		CHECK(host_counts.casecap_disarm == c0.casecap_disarm,
		      "%s 不符不许 disarm 当前批快照（实际 +%u）", bad[i].what,
		      host_counts.casecap_disarm - c0.casecap_disarm);
		CHECK(host_counts.casecap_arm == c0.casecap_arm,
		      "%s 不符不许 arm（实际 +%u）", bad[i].what,
		      host_counts.casecap_arm - c0.casecap_arm);
		CHECK(itest_rsync_session_open(),
		      "%s 不符不许把已有会话关掉", bad[i].what);
	}

	/* 会话仍然可信：换一个父组就必须过会话门禁，能受理就证明 hello_verified 在。 */
	memset(&info, 0, sizeof(info));
	CHECK(host_primary_start(HOST_SEL2, ITEST_RES_F_NO_RUN, 5000, &info) == 0,
	      "被拒的 HELLO 之后，已验证的会话必须仍能受理另一个父组");
	CHECK(host_counts.casecap_arm == c0.casecap_arm + 1,
	      "合法 START 恰好 arm 一次（实际 +%u）",
	      host_counts.casecap_arm - c0.casecap_arm);
	CHECK(host_counts.casecap_disarm == c0.casecap_disarm,
	      "被拒的 HELLO 之后换父组不应释放快照（实际 +%u）",
	      host_counts.casecap_disarm - c0.casecap_disarm);

	/* 正向对照：完全合法的 HELLO 必须被接受（证明前五条被拒的是内容）。 */
	host_trace_reset();
	host_post_hello_to_secondary(0x1010u, bad_run);
	CHECK(host_fence(5000), "次核没处理完");
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 0x1010u) == 1,
	      "合法 HELLO 必须回 HELLO_ACK（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_HELLO_ACK, 0x1010u));

	/* 收口：新一批 + ABORT，让后续场景看到干净状态。 */
	CHECK(open_session(bad_run, ITEST_RES_F_NO_RUN), "下一批建批次失败");
	host_primary_abort(bad_run);
	CHECK(host_fence(5000), "次核没能回到空闲");
}

/* 30. 次核收到 START_GROUP 时，保留段 payload[3] 与 payload[8..15] 必须全 0。
 *
 *     旧实现只查 payload[3]：一条尾巴带垃圾的 START 只要 selector/run 对就
 *     能让对核 arm 快照、真跑整组，而 cpu1 那边还在超时重发 —— 两边对
 *     “这一批开始没开始”的认知分歧。形状门禁必须在**幂等判断、arm、
 *     itest_run_group() 之前**：同批同 selector 的重发已经缓存了回执，那也
 *     不能给非法帧。 */
static void t_start_reserved_rejected(void)
{
	static const unsigned ats[] = { 3u, 8u, 11u, 15u };
	struct itest_res_frame f;
	struct host_counts c0;
	const uint32_t run = 0xB0000061u;

	scenario("start_reserved_rejected");
	/* flags = 0：若被错拿受理会真的跑组，于是 run_group 的“不变”才有意义。 */
	CHECK(open_session(run, 0u), "建批次失败");
	c0 = host_counts;

	for (unsigned i = 0; i < sizeof(ats) / sizeof(ats[0]); i++) {
		uint16_t seq = (uint16_t)(0x1101u + i);

		host_trace_reset();
		host_build_start(&f, HOST_SEL, 0u, seq, run);
		host_frame_xor_byte(&f, ats[i], 0x01u);
		host_inject_to_secondary(&f);
		CHECK(host_fence(5000), "次核没处理完");
		CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, seq) == 1,
		      "payload[%u] 非零的 START 必须回 NACK（实际 %u）", ats[i],
		      host_trace_count(HOST_DIR_S2P, ITEST_RES_NACK, seq));
		CHECK(host_trace_nack_reason(HOST_DIR_S2P, seq) == ITEST_RES_R_PROTO,
		      "payload[%u] 非零的 START 应该是 R_PROTO（实际 0x%04x）",
		      ats[i], host_trace_nack_reason(HOST_DIR_S2P, seq));
		CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_START_ACK, seq) == 0,
		      "payload[%u] 非零的 START 不许拿到 START_ACK（实际 %u）",
		      ats[i],
		      host_trace_count(HOST_DIR_S2P, ITEST_RES_START_ACK, seq));
		CHECK(host_counts.casecap_arm == c0.casecap_arm,
		      "payload[%u] 非零的 START 不许 arm（实际 +%u）", ats[i],
		      host_counts.casecap_arm - c0.casecap_arm);
		CHECK(host_counts.run_group == c0.run_group,
		      "payload[%u] 非零的 START 不许运行（实际 +%u）", ats[i],
		      host_counts.run_group - c0.run_group);
		CHECK(itest_rsync_session_open(),
		      "payload[%u] 非零的 START 不许把会话关掉", ats[i]);
	}

	/* 合法重发仍然拿到缓存回执：坏帧没有污染 start_ack / 幂等状态。 */
	host_trace_reset();
	host_build_start(&f, HOST_SEL, 0u, 0x1110u, run);
	host_inject_to_secondary(&f);
	CHECK(host_fence(5000), "次核没处理完");
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_START_ACK, 0x1110u) == 1,
	      "合法重发必须拿到 START_ACK（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_START_ACK, 0x1110u));
	CHECK(host_counts.run_group == c0.run_group,
	      "重发不许重跑测试（run_group +%u）",
	      host_counts.run_group - c0.run_group);

	host_primary_abort(run);
	CHECK(host_fence(5000), "次核没能回到空闲");
}

/* 31. 主核收到 START_ACK 时，保留段 payload[14..15] 必须全 0。 */
static void t_start_ack_reserved_rejected(void)
{
	struct itest_rsync_info info;
	const uint32_t run = 0xB0000071u;
	const uint32_t run2 = 0xB0000072u;
	const uint32_t run3 = 0xB0000073u;
	int rc;

	scenario("start_ack_reserved_rejected");
	/* (a) reserved@14 非零 */
	memset(&info, 0, sizeof(info));
	CHECK(host_primary_hello(run, 2000, &info) == 0 && info.identity_ok,
	      "握手失败");
	host_trace_reset();
	host_poison_xor_byte_next(HOST_DIR_S2P, ITEST_RES_START_ACK, 14u, 0x01u);
	rc = host_primary_start(HOST_SEL, ITEST_RES_F_NO_RUN, 2000, &info);
	host_poison_clear();
	CHECK(rc == -EPROTO, "reserved@14 非零的 START_ACK 必须被拒（rc=%d）", rc);
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_START_ACK, 0xFFFFu) >= 1,
	      "被毒化的 START_ACK 应该真的到了（实际 %u）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_START_ACK, 0xFFFFu));

	/* 拒收之后本核会话已作废：下一帧 START 一帧不发。 */
	host_trace_reset();
	rc = host_primary_start(HOST_SEL, ITEST_RES_F_NO_RUN, 400, &info);
	CHECK(rc == -EPROTO, "不可信的 START_ACK 之后不许再 START（rc=%d）", rc);
	CHECK(host_trace_count(HOST_DIR_P2S, ITEST_RES_START_GROUP, 0xFFFFu) == 0,
	      "作废的会话之后 START_GROUP 一帧都不许发（实际 %u）",
	      host_trace_count(HOST_DIR_P2S, ITEST_RES_START_GROUP, 0xFFFFu));

	/* (b) reserved@15 非零 */
	memset(&info, 0, sizeof(info));
	CHECK(host_primary_hello(run2, 2000, &info) == 0 && info.identity_ok,
	      "重新握手失败");
	host_poison_xor_byte_next(HOST_DIR_S2P, ITEST_RES_START_ACK, 15u, 0x80u);
	rc = host_primary_start(HOST_SEL, ITEST_RES_F_NO_RUN, 2000, &info);
	host_poison_clear();
	CHECK(rc == -EPROTO, "reserved@15 非零的 START_ACK 必须被拒（rc=%d）", rc);

	/* 正向对照：不毒化时同一批能正常 START（且回执字段仍被正确解析）。 */
	memset(&info, 0, sizeof(info));
	CHECK(host_primary_hello(run3, 2000, &info) == 0 && info.identity_ok,
	      "重新握手失败");
	rc = host_primary_start(HOST_SEL, ITEST_RES_F_NO_RUN, 5000, &info);
	CHECK(rc == 0, "合法 START_ACK 必须被受理（rc=%d）", rc);
	CHECK(info.selector == HOST_SEL && info.run_id == run3,
	      "回执必须回显本次 selector/run（sel=0x%04x run=%08x）",
	      (unsigned)info.selector, (unsigned)info.run_id);
	host_primary_abort(run3);
	CHECK(host_fence(5000), "次核没能回到空闲");
}

/* 32. 回执的保留段：宽度对、但尾巴带垃圾的 ACK/NACK 也不是回执。
 *
 *     xfer_wait() 是两核共用的一份实现，所以这一条同时钉住两个方向。
 *     (a) ACK 长度说 0 但缓冲里有残留；(b) NACK 长度说 2 但 reason 后有残留。
 *     两者都只能被当噪声：不许推进 stop-and-wait（不许出现下一帧 DATA）。
 *     (c) 对照组：真正的空 ACK 必须把整份流推到 END。 */
static void t_receipt_reserved_rejected(void)
{
	const uint32_t run = 0xB0000081u;
	int ack_idx;
	int begin_last;

	scenario("receipt_reserved_rejected");
	CHECK(open_session(run, ITEST_RES_F_NO_RUN), "建批次失败");

	/* (a) 长度 0、保留段有残留的 ACK */
	host_trace_reset();
	host_post_to_secondary(ITEST_RES_FINISH, 0x1201u, run);
	CHECK(wait_trace(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1, 1, 3000),
	      "次核应该开始回传结果");
	post_tail_garbage_receipt(ITEST_RES_ACK, 1u, run);
	k_msleep(400);
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_DATA, 0xFFFFu) == 0,
	      "保留段非零的 ACK 不许推进停等（DATA 已发 %u 帧）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_DATA, 0xFFFFu));
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1) >=
		      ITEST_RSYNC_TX_ATTEMPTS,
	      "回执不被接受时必须重传到上限（实际 %u 次）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1));
	ack_idx = trace_index(HOST_DIR_P2S, ITEST_RES_ACK, 1, -1);
	begin_last = trace_last_index(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1);
	CHECK(ack_idx >= 0 && begin_last > ack_idx,
	      "垃圾 ACK 必须落在停等窗口里（ack=%d, last_begin=%d）",
	      ack_idx, begin_last);

	/* (b) 长度 2、reason 后有残留的 NACK */
	host_trace_reset();
	host_post_to_secondary(ITEST_RES_FINISH, 0x1202u, run);
	CHECK(wait_trace(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1, 1, 3000),
	      "次核应该重新开始回传结果");
	host_post_ack_raw_to_secondary(ITEST_RES_ACK, 1u, run, 0u);
	CHECK(wait_trace(HOST_DIR_S2P, ITEST_RES_RESULT_DATA, 2, 1, 3000),
	      "空 ACK 必须把停等推进到 DATA 2");
	post_tail_garbage_receipt(ITEST_RES_NACK, 2u, run);
	k_msleep(400);
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_DATA, 3) == 0,
	      "保留段非零的 NACK 不许推进停等（DATA 3 已发 %u 帧）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_DATA, 3));
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_DATA, 2) >=
		      ITEST_RSYNC_TX_ATTEMPTS,
	      "回执不被接受时 DATA 2 必须重传到上限（实际 %u 次）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_DATA, 2));

	/* (c) 对照组：真正的空 ACK 必须把整份流推到 END。 */
	host_trace_reset();
	host_post_to_secondary(ITEST_RES_FINISH, 0x1203u, run);
	CHECK(wait_trace(HOST_DIR_S2P, ITEST_RES_RESULT_BEGIN, 1, 1, 3000),
	      "次核应该重新开始回传结果（对照组）");
	host_post_ack_raw_to_secondary(ITEST_RES_ACK, 1u, run, 0u);
	for (uint16_t seq = 2; seq <= 5u; seq++) {
		uint8_t want = (seq == 5u) ? ITEST_RES_RESULT_END :
					       ITEST_RES_RESULT_DATA;

		if (!wait_trace(HOST_DIR_S2P, want, seq, 1, 2000)) {
			CHECK(0, "结果帧 type=%u seq=%u 没出现", (unsigned)want,
			      (unsigned)seq);
			break;
		}
		host_post_ack_raw_to_secondary(ITEST_RES_ACK, seq, run, 0u);
	}
	CHECK(host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_END, 5) == 1,
	      "对照组必须收成完整一份结果（END 实际 %u 次）",
	      host_trace_count(HOST_DIR_S2P, ITEST_RES_RESULT_END, 5));
	CHECK(host_fence(5000), "次核没能回到空闲");

	/* 收口 */
	CHECK(open_session(run + 1u, ITEST_RES_F_NO_RUN), "下一批建批次失败");
	host_primary_abort(run + 1u);
	CHECK(host_fence(5000), "次核没能回到空闲");
}

/* 33. itest_res_proto.h 里的 shape 谓词本身：收发两侧共用这一份，
 *     所以这里直接把契约钉在每一个谓词上（宽度 + 保留段零值）。 */
static void t_shape_predicates(void)
{
	struct itest_res_frame f;

	scenario("receipt_shape_predicates");
	/* ACK：长度 0 且 16 字节全零。 */
	host_build_start(&f, HOST_SEL, 0u, 1u, 1u);
	memset(f.payload, 0, sizeof(f.payload));
	f.type = ITEST_RES_ACK;
	f.payload_len = 0u;
	itest_res_frame_seal(&f);
	CHECK(itest_res_ack_shape_ok(&f), "空 ACK 必须合格");
	CHECK(itest_res_receipt_shape_ok(&f), "ACK 也要能过统一入口");
	f.payload[7] = 1u;
	itest_res_frame_seal(&f);
	CHECK(!itest_res_ack_shape_ok(&f), "长度 0 但残留非零的 ACK 不许合格");
	CHECK(!itest_res_receipt_shape_ok(&f), "统一入口必须同样拒绝");

	/* NACK：长度 2 + 其后全零。 */
	memset(&f, 0, sizeof(f));
	f.magic = ITEST_RES_MAGIC;
	f.type = ITEST_RES_NACK;
	f.payload_len = 2u;
	itest_res_put_u16(&f.payload[0], ITEST_RES_R_PROTO);
	itest_res_frame_seal(&f);
	CHECK(itest_res_nack_shape_ok(&f), "2 字节原因码的 NACK 必须合格");
	CHECK(itest_res_receipt_shape_ok(&f), "NACK 也要能过统一入口");
	f.payload[15] = 0x80u;
	itest_res_frame_seal(&f);
	CHECK(!itest_res_nack_shape_ok(&f), "尾部非零的 NACK 不许合格");
	CHECK(!itest_res_receipt_shape_ok(&f), "统一入口必须同样拒绝");

	/* START_GROUP：长度 16、reserved@3 与 reserved@8..15 全零。 */
	host_build_start(&f, HOST_SEL, 0u, 3u, 4u);
	CHECK(itest_res_start_shape_ok(&f), "合法 START 必须合格");
	f.payload[3] = 1u;
	itest_res_frame_seal(&f);
	CHECK(!itest_res_start_shape_ok(&f), "reserved@3 非零必须不合格");
	host_build_start(&f, HOST_SEL, 0u, 3u, 4u);
	f.payload[8] = 1u;
	itest_res_frame_seal(&f);
	CHECK(!itest_res_start_shape_ok(&f), "reserved@8 非零必须不合格");
	host_build_start(&f, HOST_SEL, 0u, 3u, 4u);
	f.payload_len = 15u;
	itest_res_frame_seal(&f);
	CHECK(!itest_res_start_shape_ok(&f), "15 字节的 START 必须不合格");

	/* START_ACK：长度 16、reserved@14..15 全零。 */
	host_build_start(&f, HOST_SEL, 0u, 5u, 6u);
	f.type = ITEST_RES_START_ACK;
	itest_res_frame_seal(&f);
	CHECK(itest_res_start_ack_shape_ok(&f), "合法 START_ACK 必须合格");
	f.payload[14] = 1u;
	itest_res_frame_seal(&f);
	CHECK(!itest_res_start_ack_shape_ok(&f), "reserved@14 非零必须不合格");
	host_build_start(&f, HOST_SEL, 0u, 5u, 6u);
	f.type = ITEST_RES_START_ACK;
	f.payload[15] = 1u;
	itest_res_frame_seal(&f);
	CHECK(!itest_res_start_ack_shape_ok(&f), "reserved@15 非零必须不合格");

	/* HELLO：只有正好 16 字节才算。 */
	host_build_hello(&f, 7u, 8u);
	CHECK(itest_res_hello_shape_ok(&f), "合法 HELLO 必须合格");
	f.payload_len = 0u;
	itest_res_frame_seal(&f);
	CHECK(!itest_res_hello_shape_ok(&f), "0 字节的 HELLO 不许合格");
}

int main(void)
{
	host_verbose = getenv("ITEST_HOST_VERBOSE") != NULL;
	host_rt_init();
	expect_init();

	if (itest_rsync_init_secondary() != 0) {
		printf("resync secondary init failed\n");
		return 1;
	}
	/* 等次核工作线程进入收件箱等待。 */
	k_msleep(50);

	printf("rsync finish host regression (frame=%u bytes)\n",
	       (unsigned)sizeof(struct itest_res_frame));

	t_finish_without_session();
	t_start_without_hello();
	t_happy_path();
	t_duplicate_finish_after_delivered();
	t_retry_data_frame_lost();
	t_retry_data_ack_lost();
	t_retry_end_frame_lost();
	t_wrong_run_finish();
	t_abort_releases_snapshot();
	t_late_ack_is_noise();
	t_end_ack_lost_then_next_round();
	t_hello_retry_covers_lost_frame();
	t_duplicate_hello_start_idempotent();

	/* 会话语义面：ABORT 只在"活动会话 + run_id 相符"时生效。 */
	t_abort_old_run_keeps_current();
	t_abort_future_run_is_ignored();
	t_abort_unknown_run_without_session();
	t_abort_current_run_idempotent();
	t_deferred_old_abort_cannot_hit_new_session();
	t_late_old_ack_with_abort();

	/* 帧宽度 / 会话前置条件面：宽度是帧身份的一部分，没有可信的 HELLO
	 * 会话就不许叫对核开工。 */
	t_hello_payload_width();
	t_start_payload_width();
	t_ack_payload_width();
	t_failed_handshake_blocks_start();
	t_abort_then_start_sends_nothing();
	t_group_budget_bounds();
	t_long_budget_start_returns_at_once();
	t_run_id_max_session();

	/* 身份 / 保留段面（任务 99）：任务 98 的探针确认过，旧实现只校宽度与
	 * run_id 回显。这四条把“逐项验身份”“START / START_ACK / 回执的保留段
	 * 零值”全部钉在生产代码上。 */
	t_identity_fixture_active();
	t_hello_identity_rejected();
	t_start_reserved_rejected();
	t_start_ack_reserved_rejected();
	t_receipt_reserved_rejected();
	t_shape_predicates();

	if (fails != 0) {
		printf("rsync finish host: %d assertion(s) failed\n", fails);
		return 1;
	}
	printf("rsync finish host: %d scenarios ok\n", scenario_n);
	return 0;
}
