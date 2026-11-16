/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 逐 case 结果同步的**会话层**（传输 + 状态机），协议见 itest_res_proto.h。
 *
 * 两边的角色是硬的：
 *   CPU1  唯一主控。它选 run_id、发 HELLO / START_GROUP / FINISH，收
 *         RESULT_BEGIN/DATA/END 并交给 itest_res_agg 判定。Shell 与最终
 *         结论都只在这里。
 *   CPU2  只应答。上电不跑任何普通测试（peer_ready.c 的 test_main 停泊），
 *         只在 (a) 收到 START_GROUP，或 (b) 厂家 I3C dispatcher 收到总线
 *         test-id 时才执行用例；结果先落在本地 SRAM 表里，等 FINISH 之后
 *         才分片回传。
 *
 * 通道：复用现有 32 字节控制消息和现有 mbox 通道（ctrl_channel_index）。
 * 结果帧与控制消息同宽同通道，靠 magic 分流，不新增消费者、不改 MBOX/SHMEM
 * 布局。
 *
 * 可靠性：深度 1 通道 -> 逐帧 stop-and-wait。发一帧等一个 ACK（seq 必须
 * 原样回显），超时有限次重传；接收侧对重复 seq 只再补一个 ACK、不重复入账。
 * CPU2 的快照与结果表在整轮结束前一直保留（重传只重发缓存帧，绝不重跑
 * 测试）。
 *
 * 会话边界不能被等待吞掉：CPU2 在等旧会话某个 ACK 时，收件箱里可能已经排
 * 着**下一轮**的 HELLO / START。这些帧绝不能在那段等待里被静默丢弃（否则
 * 新会话连一次机会都没有），也不能就地处理（会与正在发送的结果表抢快照）。
 * 处置是受控挂起（deferred）：退出等待后由工作线程按到达顺序处理。优先级与
 * 幂等规则写在 itest_rsync.c 的 res_stray() 上。
 *
 * ABORT 走同一条挂起路径，但"这帧 ABORT 是否生效"必须在**处理时刻**判定：
 * 只有存在活动会话且 run_id 与之相符的 ABORT 才收口（释放快照 + 关会话），
 * 旧批 / 未来批 / 未知批一律安全忽略、不改任何状态也不回帧。否则旧批的
 * ABORT 只要排在新会话的 HELLO/START 之后被处理，就会把新会话打掉（实测
 * run42 的 ABORT 打在 run43 的窗口里 -> run43 FINISH 拿到 NACK，0/5）。
 * 重复 ABORT 幂等：disarm 至多一次，不会把状态带进下一会话。
 *
 * 会话的建立顺序是硬的（v2 起）：**HELLO 先行且必须验证通过**。
 *   - HELLO / HELLO_ACK 的 payload 严格 16 字节，回执必须回显同一个 run_id；
 *     握手失败、身份/摘要/版本不符时两侧都不保留会话。
 *   - 两端各自记一个“已验证会话 = {run_id != 0}”。START_GROUP 只在
 *     会话存在且**同一 run** 时才被受理，否则回 NACK(R_PROTO) 并作废会话。
 *   - START 失败、ABORT、HELLO 换 run 都会清掉已验证会话：下一个 START
 *     必须重新握手，不能拿旧批的身份继续让对核跑测试。
 *   - 重传幂等：同 run 同 selector 的 START 只重发已定稿的回执，绝不重跑。
 *   - run_id 一律按相等比较；帧层没有“通配 seq”，也不存在“0 = 不限批号”。
 */
#ifndef ITEST_RSYNC_H
#define ITEST_RSYNC_H

#include <stdbool.h>
#include <stdint.h>

#include "itest_res_agg.h"
#include "itest_res_proto.h"
#include "itest_watchdog.h"

/* 逐帧重传上限与单帧等待时间：3 次 x 60 ms。深度 1 通道丢一帧很常见
 * （对核正在跑时序敏感用例），但连续丢三次基本就是对面不在了。 */
#define ITEST_RSYNC_TX_ATTEMPTS 3
#define ITEST_RSYNC_ACK_TIMEOUT_MS 60

/* ------------------------------------------------ 父组预算与运输余量
 *
 * START_GROUP 的等待时间不是常数：对核要先把**整组**跑完才回 START_ACK，
 * 所以等待的上界由 catalog 里那个父组的 budget_ms 决定，再加一段运输余量
 * （帧在深度 1 通道上的往返、对核的调度抖动、结果表定稿）。
 *
 * 预算的两个边界都要夹住：
 *   - 0（父组没配预算）不能退化成“无超时”，用 watchdog 的缺省预算；
 *   - 超过 ITEST_DEADLINE_CEIL_MS 的离谱值会被夹住，否则
 *     `k_uptime_get_32() + budget` 之后的 (int32_t) 差值判定会溢出，
 *     等价于把超时机制关掉。
 */
#define ITEST_RSYNC_TRANSPORT_MARGIN_MS 30000u

/* 一次 START 等待的绝对上界（父组预算上界 + 运输余量）。 */
#define ITEST_RSYNC_GROUP_BUDGET_MAX_MS \
	(ITEST_DEADLINE_CEIL_MS + ITEST_RSYNC_TRANSPORT_MARGIN_MS)

/* FINISH 的运输预算：等的只是“把已经定稿的结果表搬回来”，与执行时间
 * 无关，所以是独立的一段固定预算，不与 START 的整组预算相加。 */
#define ITEST_RSYNC_FINISH_BUDGET_MS 60000u

/* 只建批次（ITEST_RES_F_NO_RUN）时的 START 等待：对核一个用例都不跑，
 * 回执是立即的，没必要占着整组预算。 */
#define ITEST_RSYNC_NO_RUN_ACK_MS 5000u

/* START_GROUP 里的“整批”选择器。父组 selector 只由 selection_id 决定
 * （见 catalog 的 PARENTS 行），0 永远不是合法的父组，因此可以安全地
 * 表示“本核批量”（对核等价于跑它自己的 all-local）。 */
#define ITEST_RES_SEL_BATCH 0u

/* catalog 父组预算 -> 对核整组等待时间（含运输余量，夹在安全上界内）。 */
static inline uint32_t itest_rsync_group_budget(uint32_t parent_budget_ms)
{
	return itest_deadline_clamp(parent_budget_ms) +
	       ITEST_RSYNC_TRANSPORT_MARGIN_MS;
}

/* HELLO 的重发间隔与建议总预算。
 *
 * 间隔必须明显小于预算。旧实现让 HELLO 复用 START_GROUP 那档 2 s 间隔，而
 * 预算也是 2 s：第一次发完就把整份预算等光，等价于"只发一次"—— 只要这一帧
 * 被对核吞掉（例如对核正在等上一轮的 END ACK），本轮 HELLO 必然 -ETIMEDOUT
 * （实测 -110）。400 ms 让 2 s 预算里至少有 4 次真实重发；正常路径不受影响
 * （一回执就返回，间隔不参与计算）。 */
#define ITEST_RSYNC_HELLO_RETRY_MS 400u
#define ITEST_RSYNC_HELLO_BUDGET_MS 2000u

/* 一次会话的身份与批次信息（HELLO + START_ACK 的合并视图）。 */
struct itest_rsync_info {
	uint32_t run_id;      /* 本会话的 run_id（HELLO 里选定并被回显） */
	uint16_t selector;    /* START 用的父组 selector（回显校验通过的那个） */
	uint32_t pass;        /* 对核本批 PASS 的**逻辑 case** 数（START_ACK） */
	uint32_t fail;        /* 对核本批 FAIL 的**逻辑 case** 数（START_ACK） */
	uint32_t group_cases; /* 对核本批实跑的执行端条数（START_ACK） */
	int32_t  status;      /* 对核整组结论（enum itest_res_status） */
	uint16_t proto_ver;   /* 对核协议版本 */
	uint32_t pair_id;     /* 对核自报的应用身份（app_id） */
	uint32_t digest;      /* 对核自报的装配摘要 */
	uint8_t  flags;       /* HELLO 的 ITEST_RES_F_* */
	bool     identity_ok;
};

/* 组超时的统一出口：CPU1 用它把"卡住"变成 TIMEOUT/INCOMPLETE，
 * 而不是让 Shell 一直等。 */
struct itest_rsync_report {
	struct itest_res_agg_report agg;
	bool timed_out;
	int  rc; /* 0 / -ETIMEDOUT / -EPROTO / ... */
};

/* ------------------------------------------------------------ CPU1 侧 */

/* 分配下一个 run_id（单调，跨批不重复；用于拒绝上一批的迟到帧）。 */
uint32_t itest_rsync_next_run_id(void);

/* HELLO：换身份与装配摘要。identity_ok=false 时调用方必须放弃本批。 */
int itest_rsync_hello(uint32_t run_id, uint32_t timeout_ms,
		      struct itest_rsync_info *info);

/* START_GROUP：建立批次（取 stats 基线），必要时让对核跑它自己的批量。
 *
 * selector 是 catalog 父组的稳定 16 位选择器（ITEST_RES_SEL_BATCH = 整批）。
 * 名字不参与线格式：对核只认这个数字，解析不到就是协议错而不是“空批量”。
 * flags 传 ITEST_RES_F_NO_RUN 时只建批次不跑（父组里本核不含可启动端点用）。
 *
 * 前置条件：**同一 run 的 HELLO 已经验证通过**（identity_ok 且回显的
 * run_id 一致）。没有已验证会话时直接返回 -EPROTO，一帧都不发 —— START 是
 * “让对核开始跑”的唯一入口，不能在没有身份保证的通道上发出去。
 */
int itest_rsync_start(uint16_t selector, uint8_t flags, uint32_t timeout_ms,
		      struct itest_rsync_info *info);

/* FINISH：让对核定稿并分片回传，把所有帧交给 agg。
 * timeout_ms 是**整组**预算（从调用时刻算），超时即返回 -ETIMEDOUT，
 * agg 里保留已收到的部分（half-built，判定一定不是 PASS）。 */
int itest_rsync_finish(uint32_t run_id, uint32_t timeout_ms,
		       struct itest_res_agg *agg);

/* 放弃本批（超时/身份不符）。只让对核丢掉会话，不强杀任何线程。
 *
 * 语义（fire-and-forget，调用方不等回执）：
 *   - 只有对核存在**活动会话且 run_id 与本批一致**时才生效：释放该批的
 *     结果快照、关闭会话（此后本批的 FINISH 只能得到 NACK）；
 *   - 重复调用幂等：至多释放一次，不会污染下一会话；
 *   - 旧批 / 未来批 / 未知批的 ABORT 对核安全忽略，不改变任何当前状态，
 *     也不回 NACK —— 所以一轮失败后的 abort() 不会踩到恰好同时进行的下一轮。
 */
void itest_rsync_abort(uint32_t run_id);

/* ------------------------------------------------------------ CPU2 侧 */

/* 起结果面工作线程（ISR 只入队，所有应答在线程里做）。幂等。 */
int itest_rsync_init_secondary(void);

/* 是否有已建立但未收口的批次（诊断用）。 */
bool itest_rsync_session_open(void);

#endif /* ITEST_RSYNC_H */
