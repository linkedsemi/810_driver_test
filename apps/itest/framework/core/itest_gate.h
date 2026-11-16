/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 测试执行许可闸门 —— **全框架唯一的** "能不能再开始一轮测试" 判定处。
 *
 * 为什么必须只有一处：卡住的用例无法被安全终止（用户已定：不强杀线程），
 * 它握着的锁/外设状态在复位之前都不可信，所以"这一轮之后不许再跑"是一个
 * **全局**结论。旧实现把这个结论写成了 `itest_run_group()` 里的局部检查，
 * 于是 Shell 的 CPU2-only 转发路径直接调 `itest_peer_request_run_ex()` 就
 * 绕过去了：cpu1 本地组超时后，板上状态已经不可信，却还能发一条 START
 * 让 cpu2 再跑一整组。
 *
 * 现在锁存与判定都只在这个模块里：
 *   - 写：`itest_gate_latch()`（deadline 监督线程、runner 返回后的复核），
 *   - 读：`itest_gate_blocked()`（只读查询，供日志节拍使用），
 *   - 判定：`itest_gate_check()`（所有"要开始测试"的入口都必须先过这里）。
 *
 * 入口清单（增加新入口时必须一起接上，否则又是一条绕过）：
 *   core/itest_run.c    本地组 / run all / 单组 / 远端单项（run_group_impl 入口）
 *   core/itest_peer.c   低层 ITEST_CTRL_START（request_run_ex / request_ex）
 *   core/itest_rsync.c  低层 ITEST_RES_START_GROUP（主核 itest_rsync_start）
 * 后两处是"发送 START 之前的最后一道"，即使未来有人新增调用者忘了过闸门，
 * 帧仍然发不出去。
 *
 * 为什么 `itest run <名字只在对核>` 不再单独列一项：它现在走
 * `itest_run_group()`，与本地/双端同一条生命周期（run_id → HELLO → START →
 * 结果流 → 逐 case → freeze），闸门在入口处就过了。之前那条“一次性转发”
 * 路径既绕过闸门，又绕过整个结果/快照生命周期。
 *
 * 没有解锁接口：真实板复位后静态状态自然清零，这是唯一清除方式。不提供
 * 软件解锁 —— 板上的锁/外设状态不会因为清一个标志位就变回可信。只读命令
 * （`itest list` / `itest summary`）不过闸门，照常可用；也不存在专门的
 * “复位/解锁”命令。
 */
#ifndef ITEST_GATE_H
#define ITEST_GATE_H

#include <stdbool.h>

/* 结果码：0 = 可以开始；-EBUSY = 已锁存，复位前拒绝。 */
#define ITEST_GATE_OK 0

/* 判定并（被拒时）把 RESET REQUIRED 与入口名打到交付口上。
 *
 * `where` 是入口名（"group" / "cpu2 group" / "peer START" / ...），
 * `what` 是被请求的组名，可为 NULL。调用方只需把返回值原样交给用户，
 * 不要自己再编一套拒绝文案 —— 两套文案迟早会说两件不同的事。 */
int itest_gate_check(const char *where, const char *what);

/* 只读查询（不打印）：锁存是否还在。用于监督线程的提醒节拍这类地方。 */
bool itest_gate_blocked(void);

/* 锁存：超时路径唯一的写入口。重复调用无效。 */
void itest_gate_latch(const char *why);

#endif /* ITEST_GATE_H */
