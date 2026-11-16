/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归底座：把 core/itest_rsync.c 的主核半边与次核半边**各编一次**
 * （主核那半边用 -D 在编译期改名，见 run.sh），两份都是固件真代码，然后
 * 用两根收件箱把它们接起来：
 *
 *   itest_peer_res_send()  按"调用者线程"判方向，把帧放进对端的收件箱
 *                          （它就是固件里那两条 K_MSGQ：次核的 itest_res_q、
 *                          主核的 host_primary_res_q）。断链/丢帧/丢 ACK
 *                          也在这一层注入，因此两条状态机不需要任何测试开关。
 *
 * 主核那一侧的收件箱是 itest_rsync.c 自己的接收队列，所以主机上跑的
 * finish 循环（含 FINISH 重传、迟到帧过滤、agg 判定）与板上是同一段代码。
 */
#ifndef HOST_RT_H_
#define HOST_RT_H_

#include <stdbool.h>
#include <stdint.h>

#include "itest_casecap.h"
#include "itest_res_proto.h"

#define HOST_DIR_P2S 0 /* 主核 -> 次核 */
#define HOST_DIR_S2P 1 /* 次核 -> 主核 */

/* 次核固定采集的那张结果表（固件侧 build_table() 会抄进 res_tbl）。 */
extern const struct itest_casecap_entry host_casecap_tbl[];
extern const unsigned host_casecap_n;

struct host_counts {
	unsigned casecap_arm;     /* itest_casecap_arm()：每建一次批次 +1 */
	unsigned casecap_collect; /* itest_casecap_collect()：每次定稿建表 +1 */
	unsigned casecap_disarm;  /* itest_casecap_disarm()：释放快照 +1 */
	unsigned run_group;       /* itest_run_group()：真跑了一组 +1 */
	unsigned frames_p2s;      /* 主核发出的帧 */
	unsigned frames_s2p;      /* 次核发出的帧 */
	unsigned dropped;         /* 被注入策略丢掉的帧 */
};

extern struct host_counts host_counts;
extern bool host_verbose;

/* 连线追踪：每一帧（含被丢掉的）都记一条，断言用。 */
struct host_trace_ent {
	uint8_t dir;
	uint8_t type;
	bool dropped;
	uint16_t seq;
	uint32_t run_id;
	uint16_t payload_len;
	/* NACK 的 reason（payload[0..1]）；其余帧为 0。用来分清
	 * “不是同一份镜像(R_IDENTITY)”与“帧/版本不对(R_PROTO)”。 */
	uint16_t reason;
};

#define HOST_TRACE_DEPTH 256

void host_rt_init(void);
void host_trace_reset(void);
unsigned host_trace_len(void);
const struct host_trace_ent *host_trace_at(unsigned i);

/* 按 (方向, 类型, seq) 统计；seq 传 0xFFFF 表示不限制。 */
unsigned host_trace_count(uint8_t dir, uint8_t type, uint16_t seq);
unsigned host_trace_dropped(uint8_t dir, uint8_t type, uint16_t seq);
unsigned host_trace_results(uint8_t dir); /* BEGIN/DATA/END 三类合计 */

/* 最近一条匹配 (方向, seq) 的 NACK 的 reason；没有就返回 0xFFFF。
 * 拒绝语义要能区分“身份不符”与“形状/版本不符”，只看帧数不够。 */
uint16_t host_trace_nack_reason(uint8_t dir, uint16_t seq);

/* 丢帧注入：匹配的帧不会到达对端收件箱（结果帧丢失 / ACK 丢失共用一条路）。 */
void host_drop_frame(uint8_t dir, uint8_t type, uint16_t seq);
/* 只丢下一次匹配：用于"丢一帧，靠重发补回来"这类场景。 */
void host_drop_next(uint8_t dir, uint8_t type, uint16_t seq);
void host_drop_clear(void);

/* 直接往次核收件箱投一帧（模拟 cpu1 的手工帧：重复 FINISH、错批 FINISH、
 * 迟到 ACK）。次核的回执会照常出现在 trace 里。
 *
 * 注意：HELLO / START_GROUP 现在有**严格的 16 字节 payload**（payload_len == 16，
 * 短/长一律 PROTO 错）与**内容门禁**（身份五元组 / 保留段零值），payload 全零
 * 的手工帧会被直接 NACK。需要这两种帧时用下面的 build + inject 路径。 */
void host_post_to_secondary(uint8_t type, uint16_t seq, uint32_t run_id);

/* --------------------------------------------------- 合法帧构造与原始注入
 *
 * 身份五元组与本套件的 fixture（tests/host/fixtures/identity）同源：真实
 * 构建里这三个数都是非零的，手工填 0 会造出一帧“另一份镜像”的 HELLO。
 *
 *   HELLO       app_id@0 digest@4 proto_ver@8 pair_id@10 run_id@12
 *   START_GROUP selector@0 flags@2 reserved@3 budget@4 reserved@5..15
 *
 * 两个 builder 都产出**完全合法**的一帧（宽度严格 16 字节、保留段全 0），
 * 反例一律靠 host_frame_xor_byte() 就地改一个字节再 host_inject_*() 投递：
 * 一条构造路径盖住“改哪一项”的全部组合，不必为每个字段写一个专用 API。 */
void host_build_hello(struct itest_res_frame *f, uint16_t seq, uint32_t run_id);
void host_build_start(struct itest_res_frame *f, uint16_t selector, uint8_t flags,
		      uint16_t seq, uint32_t run_id);

/* 改 payload[at] ^= mask（mask 非零保证真的变了）并重新封 CRC：对端看到的是
 * 一帧“格式合法、内容不同”的帧，而不是坏 CRC。 */
void host_frame_xor_byte(struct itest_res_frame *f, unsigned at, uint8_t mask);

/* 把整帧原样投进对端的收件箱（方向由函数名决定，不看调用者线程）。 */
void host_inject_to_secondary(const struct itest_res_frame *f);
void host_inject_to_primary(const struct itest_res_frame *f);

/* HELLO / HELLO_ACK（16 字节）：app_id@0 digest@4 proto_ver@8 pair_id@10
 * run_id@12。这里填的是**本镜像的合法身份**（与 fixture 同源）加 run_id 回显。 */
void host_post_hello_to_secondary(uint16_t seq, uint32_t run_id);

/* START_GROUP（16 字节）：selector@0 flags@2 reserved@3 budget@4。
 * 会话边界场景要的是 ITEST_RES_F_NO_RUN 这一种（不跑用例、立即回执）；
 * selector 0 是整批，非 0 必须在 catalog 的 PARENTS 里反查得到。 */
void host_post_start_to_secondary(uint16_t selector, uint8_t flags, uint16_t seq,
				  uint32_t run_id);

/* 宽度可指定的握手帧注入：内容按合法帧填好，只把 payload_len 改成调用方给
 * 的值（0 / 15 / 16 / 17）。接收侧对长度的两道门禁可以分开验：
 *   - 0 / 15 / 16 会进 handle_hello / handle_start，宽度不对的回 NACK；
 *   - 17 在收件箱入口（res_recv / 工作线程）就被当坏帧丢掉，连 NACK 都没有。 */
void host_post_hello_raw_to_secondary(uint16_t seq, uint32_t run_id,
				      uint16_t payload_len);
void host_post_start_raw_to_secondary(uint16_t selector, uint8_t flags,
				      uint16_t seq, uint32_t run_id,
				      uint16_t payload_len);

/* 直接往次核收件箱投一个**回执**（模拟 cpu1 在停等窗口里回 ACK/NACK）。
 * ACK 应当空 payload；NACK 带 2 字节 reason。宽度由调用方指定，用来验
 * "宽度也是帧身份的一部分"：15/16/17 字节的 ACK 绝不能推进 stop-and-wait。 */
void host_post_ack_raw_to_secondary(uint8_t type, uint16_t seq, uint32_t run_id,
				    uint16_t payload_len);

/* 毒化注入：匹配的帧在**发出去之前**被就地改坏再重算 CRC，所以对端看到的
 * 是一帧“格式合法但宽度/摘要不对”的帧，而不是坏 CRC（坏 CRC 会被更早的
 * 门禁吃掉，验不到真正想验的那一层）。
 *   host_poison_next  只毒下一次匹配（用来验“靠重发拿到好回执”）
 *   host_poison_frame 毒掉所有匹配（用来验“握手一直不可信”）
 *   host_poison_xor_byte_next 只毒下一次匹配的**某一个字节**（payload[at]^=mask）
 * payload_len < 0 表示不改宽度；digest_xor == 0 表示不改 payload[4..7]。 */
void host_poison_next(uint8_t dir, uint8_t type, int payload_len,
		      uint32_t digest_xor);
void host_poison_frame(uint8_t dir, uint8_t type, int payload_len,
		       uint32_t digest_xor);
void host_poison_xor_byte_next(uint8_t dir, uint8_t type, unsigned at,
			       uint8_t mask);
void host_poison_clear(void);

/* 把主核收件箱里没人收的迟到帧倒掉（模拟"主核上一轮已经返回"），返回帧数。
 * 次核还在给旧批补发结果、主核已经走开时，这些残帧会把 8 深的收件箱占满，
 * 从而压掉下一轮真实的结果帧。 */
unsigned host_drain_primary_inbox(void);

/* 直接往主核收件箱投一帧（模拟次核的迟到帧：上一批的 END 重传、
 * 旧批 FINISH 的 ACK）。用来验证主核的停等不会把它当成本次请求的结果。 */
void host_post_to_primary(uint8_t type, uint16_t seq, uint32_t run_id);

/* 栅栏：次核工作线程是按收件箱顺序串行处理的，投一帧它不认识的类型
 * （它会回一个 NACK）并等这个回执出现，就说明之前投进去的帧都处理完了。
 * 返回 true = 等到了回执。 */
bool host_fence(unsigned timeout_ms);

#endif /* HOST_RT_H_ */
