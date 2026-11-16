/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 逐 case 结果同步协议（cpu1 主控 <-> cpu2）。
 *
 * 设计约束（来自任务书）：
 *   - 复用现有 32 字节控制消息与现有 mbox 通道，不新增通道、不扩大/重排
 *     MBOX / SHMEM。所以结果帧与控制消息**同宽同通道**，靠 magic 分流：
 *     "ICTL" 走控制面，本文件的 "ITRM" 走结果面。
 *   - 所有字段固定宽度、小端；帧里没有指针、没有字符串、没有 C 原生结构体
 *     直接上线（下面每个结构体都是逐字节定死的）。
 *   - 每帧带 run_id / seq / payload_len / flags 和整帧 CRC16；接收侧据此
 *     拒绝迟到帧、错批帧和坏帧。
 *
 * 公开面只有三段：启一个组（RUN）→ 逐 case 的结果（RESULT：case 身份 +
 * PASS/FAIL + 运输完整性）→ 组收口（END）。本文件其余帧（HELLO/
 * HELLO_ACK/START_GROUP/START_ACK/FINISH/ACK/NACK/ABORT）只是 stop-and-wait
 * 可靠性所需的**内部握手帧**：它们不开第二通道、不改变用户可见的判定
 * 语义（握手失败只体现为“运输不完整”），运行模型也不因它们变复杂。
 *
 * 本协议只同步结构化结果，**不同步日志文本**：cpu2 的驱动日志、ztest 日志
 * 与失败细节留在 cpu2 自己的串口，帧里没有任何承载日志的字段。
 *
 * 帧布局（32 字节，小端）：
 *
 *   偏移  宽度  字段
 *   0     4     magic        ITEST_RES_MAGIC（内存里读作 ASCII "ITRM"）
 *   4     1     type         enum itest_res_type
 *   5     1     flags        enum itest_res_flag（按 type 解释）
 *   6     2     seq          发送侧单调递增；ACK/NACK 原样回显
 *   8     4     run_id       本次组运行的标识（cpu1 选定，两向一致）
 *   12    2     payload_len  有效载荷字节数（<= 16）
 *   14    2     crc16        整 32 字节的 CRC16-CCITT，计算时本字段置 0
 *   16    16    payload      按 type 解释
 *
 * payload 里的多字节字段一律小端，用本文件的 get/put 辅助函数读写，不要
 * 直接把 payload 强转成结构体指针（对齐与字节序都会咬人）。
 *
 * 两个握手掌的 payload 都是**正好 16 字节**（接收侧按 payload_len == 16 严格
 * 校验，短的/长的都算 PROTO 错，不做“够用就行”的兼容）：
 *
 *   HELLO / HELLO_ACK（16 字节）
 *   0  4  app_id      登记身份：pair id 哈希（ITEST_PAIR_ID_HASH）
 *   4  4  digest      装配摘要（覆盖 selection / 包内容 / 协议版本 / 平台输入）
 *   8  2  proto_ver   本文件的 ITEST_RES_PROTO_VERSION
 *   10 2  pair_id     同一登记身份的低 16 位（pair id 哈希 & 0xFFFF）
 *   12 4  run_id      本次会话拟用的 run_id（HELLO 时 cpu1 选定）
 *
 * HELLO 的 16 字节里**没有** selection hash 的独立字段：它已经被 digest 覆盖
 * （selection 规范串是摘要输入之一），而控制面 SHM 握手另有
 * itest_peer_pair_check() 单独比对它。所以接收侧逐项验的就是上面这五个字段
 * （再加“16 字节”这个形状），不新开字段 —— 32 字节帧与 v2 线格式是硬约束。
 *
 *   START_GROUP（16 字节）
 *   0  2  selector    父组的稳定数字 selector（catalog 的 PARENTS 列）
 *   2  1  flags       enum itest_res_flag
 *   3  1  reserved    必须为 0
 *   4  4  budget_ms   父组的完整执行预算（catalog budget + 运输余量）
 *   8  8  reserved    必须为 0
 *
 *   START_ACK（16 字节）
 *   0  2  selector    回显请求里的 selector
 *   2  1  flags       回显请求里的 flags
 *   3  1  status      enum itest_res_status（对核整组结论）
 *   4  4  pass        PASS 的逻辑 case 数
 *   8  4  fail        FAIL 的逻辑 case 数
 *   12 2  cases       对核本次跑的执行端条数
 *   14 2  reserved    必须为 0
 *
 * 保留段的硬契约：payload 里**没有被字段占用的字节一律必须为 0**。这不是
 * 卫生问题 —— “确认/受理”的判定必须能被证明来自本协议的发送方。一条尾巴
 * 带垃圾的 ACK/NACK/START_GROUP 如果被当成同一条回执，同一 (type, seq,
 * run_id) 下的另一份实现就能推进本核的 stop-and-wait、或让对核开始跑测试。
 * 所以“宽度 + 保留段零值”是**帧身份的一部分**，收发两侧共用下面这一组
 * 谓词（itest_res_*_shape_ok），不允许“多余字节忽略”，也不允许只有一个
 * 方向检查（曾经 START_GROUP 只查 payload[3]、ACK 只查宽度，反方向的保留
 * 段无人过问）。
 *
 * 为什么 selector 而不是名字：父组是**唯一可执行单元**，而名字是可变字串。
 * 16 位数字选择器由 selection_id 唯一决定（重排不变），既省掉“截断/补零/
 * 比较前缀”这一类边角，也让重传的幂等判断只看两个整数。
 *
 * 结果记录（RESULT_DATA 的 payload，每帧 2 条）：
 *
 *   偏移  宽度  字段
 *   0     4     case_id  稳定身份哈希（见 itest_res_case_id()）
 *   4     1     status   enum itest_res_status
 *   5     1     flags    enum itest_res_case_flag
 *   6     2     reason   短原因码，enum itest_res_reason
 */
#ifndef ITEST_RES_PROTO_H
#define ITEST_RES_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 小端内存里读作 "ITRM" = 0x49 0x54 0x52 0x4d。
 * 与控制面的 "ICTL"(0x4C544349) 同宽不同值：同一个 ISR 里一次比较即可分流。 */
#define ITEST_RES_MAGIC 0x4D525449u

/* 帧总宽：必须与控制消息同宽（这是"不扩大 MBOX"的硬约束）。 */
#define ITEST_RES_FRAME_SIZE 32
#define ITEST_RES_PAYLOAD_MAX 16

/* 协议版本。任何线格式改动必须 +1，且两核同一次提交一起改；
 * HELLO 会比对，不一致时 cpu1 判 INCOMPLETE 而不是拿旧格式猜新格式。
 *
 * v2：START_GROUP / START_ACK 改为固定 16 字节的父组 selector 布局，
 *     帧级 seq 不再有“通配”语义（见 itest_res_frame_valid()）。 */
#define ITEST_RES_PROTO_VERSION 2u

enum itest_res_type {
	ITEST_RES_HELLO        = 1,  /* cpu1 -> cpu2：身份/摘要/版本 */
	ITEST_RES_HELLO_ACK    = 2,  /* cpu2 -> cpu1：同样的四元组 */
	ITEST_RES_START_GROUP  = 3,  /* cpu1 -> cpu2：建批次 + 取基线 */
	ITEST_RES_START_ACK    = 4,  /* cpu2 -> cpu1：批次已建立（或批跑完） */
	ITEST_RES_FINISH       = 5,  /* cpu1 -> cpu2：收口，本批结果已定稿 */
	ITEST_RES_RESULT_BEGIN = 6,  /* cpu2 -> cpu1：总数 + 全表 CRC + 计数 */
	ITEST_RES_RESULT_DATA  = 7,  /* cpu2 -> cpu1：每帧 2 条 case 记录 */
	ITEST_RES_RESULT_END   = 8,  /* cpu2 -> cpu1：收尾校验块 */
	ITEST_RES_ACK          = 9,  /* 双向：seq 号帧已收下 */
	ITEST_RES_NACK         = 10, /* 双向：拒收，reason 说明原因 */
	ITEST_RES_ABORT        = 11, /* cpu1 -> cpu2：放弃本批 */
};

/* 帧级 flags。START_GROUP 用 bits[0]，其余按需。 */
enum itest_res_flag {
	/* START_GROUP：只建批次、取基线，不要在 cpu2 上跑批量。
	 * 用于 `itest run i3c` 这种"cpu2 只作为 target 被触发"的组。 */
	ITEST_RES_F_NO_RUN = 1u << 0,
	/* RESULT_END：cpu2 侧记录表被截断（超过本地容量），结果不完整。 */
	ITEST_RES_F_TRUNCATED = 1u << 1,
	/* HELLO/HELLO_ACK：对核自报没有绑定双核测试。 */
	ITEST_RES_F_NOT_BOUND = 1u << 2,
};

/* 单条 case 的最终状态。 */
enum itest_res_status {
	ITEST_RES_PASS    = 0,
	ITEST_RES_FAIL    = 1,
	ITEST_RES_SKIP    = 2,
	ITEST_RES_NOT_RUN = 3,
};

/* 单条 case 的附加标记。 */
enum itest_res_case_flag {
	/* 状态由"组超时"推出，而不是 ztest 的最终判定。 */
	ITEST_RES_CF_TIMEOUT   = 1u << 0,
	/* 套件在册但一个用例都没执行（ztest 对 0 个用例返回成功）。 */
	ITEST_RES_CF_ZERO      = 1u << 1,
	/* 该条目由套件级汇总合成（生成器没能枚举出用例名，见 itest_case_id）。 */
	ITEST_RES_CF_SYNTHETIC = 1u << 2,
	/* 主动派发套件（I3C target 那 34 项），用于 cpu1 分栏统计。 */
	ITEST_RES_CF_DISPATCH  = 1u << 3,
	/* 期待表里的“候选”条目：编译期只能静态枚举、次核是否真的编入由运行期
	 * 的结果流确认。它缺席不算缺片（次核没有这条用例），出现则照常校验。 */
	ITEST_RES_CF_OPTIONAL  = 1u << 4,
};

/* 短原因码。不传字符串：帧里只留一个 16 位数，可读文本由 cpu1 查表。 */
enum itest_res_reason {
	ITEST_RES_R_NONE      = 0,
	ITEST_RES_R_ASSERT    = 1,  /* 普通断言失败（FAIL_FAST=n，已继续） */
	ITEST_RES_R_TIMEOUT   = 2,  /* 组/用例超时 */
	ITEST_RES_R_ZERO_CASE = 3,  /* 套件零执行 */
	ITEST_RES_R_SKIPPED   = 4,  /* 套件/用例被 skip */
	ITEST_RES_R_NOT_RUN   = 5,  /* 本次没跑到 */
	ITEST_RES_R_AGG       = 6,  /* 聚合侧判定缺片/重复/未知 id */
	ITEST_RES_R_IDENTITY  = 7,  /* 身份或装配摘要不一致 */
	ITEST_RES_R_PROTO     = 8,  /* 帧格式/版本/序号错 */
	ITEST_RES_R_ABORTED   = 9,  /* cpu1 主动放弃 */
	ITEST_RES_R_PEER      = 10, /* 对核无应答 */
};

#define ITEST_RES_CASES_PER_FRAME 2
#define ITEST_RES_RECORD_SIZE     8

/* 一条 case 记录（8 字节）。 */
struct itest_res_case {
	uint32_t case_id; /* 稳定身份哈希 */
	uint8_t  status;  /* enum itest_res_status */
	uint8_t  flags;   /* enum itest_res_case_flag */
	uint16_t reason;  /* enum itest_res_reason */
};

_Static_assert(sizeof(struct itest_res_case) == ITEST_RES_RECORD_SIZE,
	       "res case record must be 8 bytes");

/* ---------------------------------------------------------------- 帧 */

struct itest_res_frame {
	uint32_t magic;
	uint8_t  type;
	uint8_t  flags;
	uint16_t seq;
	uint32_t run_id;
	uint16_t payload_len;
	uint16_t crc16;
	uint8_t  payload[ITEST_RES_PAYLOAD_MAX];
};

_Static_assert(sizeof(struct itest_res_frame) == ITEST_RES_FRAME_SIZE,
	       "res frame must be 32 bytes: it shares the control channel");

/* ------------------------------------------------------------- 编解码 */

static inline uint16_t itest_res_get_u16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t itest_res_get_u32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
	       ((uint32_t)p[3] << 24);
}

static inline void itest_res_put_u16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static inline void itest_res_put_u32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)((v >> 24) & 0xffu);
}

/* CRC16-CCITT（0x1021，初值 0xFFFF）。两端与主机单测用同一份实现。 */
static inline uint16_t itest_res_crc16(uint16_t crc, const uint8_t *data,
				       size_t len)
{
	for (size_t i = 0; i < len; i++) {
		crc ^= (uint16_t)((uint16_t)data[i] << 8);
		for (int bit = 0; bit < 8; bit++) {
			if ((crc & 0x8000u) != 0u) {
				crc = (uint16_t)((uint16_t)(crc << 1) ^ 0x1021u);
			} else {
				crc = (uint16_t)(crc << 1);
			}
		}
	}
	return crc;
}

/* 整帧 CRC：把 crc16 字段本身的 2 字节按 0 参与计算，这样接收侧不必先
 * 保存再清零。 */
static inline uint16_t itest_res_frame_crc(const struct itest_res_frame *f)
{
	uint8_t buf[ITEST_RES_FRAME_SIZE];

	for (size_t i = 0; i < sizeof(buf); i++) {
		buf[i] = ((const uint8_t *)f)[i];
	}
	buf[14] = 0;
	buf[15] = 0;
	return itest_res_crc16(0xFFFFu, buf, sizeof(buf));
}

static inline void itest_res_frame_seal(struct itest_res_frame *f)
{
	f->crc16 = 0;
	f->crc16 = itest_res_frame_crc(f);
}

/* 帧是否可用于本批：magic/type/run_id/seq/长度/CRC 全对。
 *
 * 这是"拒绝迟到 ACK"的唯一入口：调用方传入自己期望的 (type, run_id, seq)，
 * 迟到帧（上一批的 run_id，或本批上一个 seq）在这里就被挡掉，不会落到
 * 业务判断里。
 *
 * 没有通配：任何一个参数都必须给具体值。曾经有过 0xFFFF 的"不校验"逃逸
 * 口，结果是一条来自上一批的帧只要能凑出正确 CRC 就能改变本批判定 —— 判
 * 定必须能被证明来自同一批，所以两侧都只能传真实值。 */
static inline bool itest_res_frame_valid(const struct itest_res_frame *f,
					 uint8_t type, uint32_t run_id,
					 uint16_t seq)
{
	if (f == NULL) {
		return false;
	}
	if (f->magic != ITEST_RES_MAGIC) {
		return false;
	}
	if (f->type != type) {
		return false;
	}
	if (f->run_id != run_id) {
		return false;
	}
	if (f->seq != seq) {
		return false;
	}
	if (f->payload_len > ITEST_RES_PAYLOAD_MAX) {
		return false;
	}
	return itest_res_frame_crc(f) == f->crc16;
}

/* ------------------------------------------- 保留字节 / 帧形状谓词
 *
 * 契约见文件头“保留段的硬契约”。这些都是 header-only 的纯谓词：发送侧按
 * 它填零，接收侧按它拒收，两个方向因此不可能再出现“一边查了、另一边忘了”。
 *
 * 传 NULL 一律返回 false：调用方不必先判空，把“没有帧”与“帧不合法”合并
 * 成同一条拒绝路径。
 */

/* payload[from..15] 是否全为 0。from 越界（> 16）视为不合法。 */
static inline bool itest_res_payload_tail_zero(const struct itest_res_frame *f,
					       size_t from)
{
	if (f == NULL || from > ITEST_RES_PAYLOAD_MAX) {
		return false;
	}
	for (size_t i = from; i < ITEST_RES_PAYLOAD_MAX; i++) {
		if (f->payload[i] != 0u) {
			return false;
		}
	}
	return true;
}

/* HELLO / HELLO_ACK：正好 16 字节，五个字段全用上（没有保留段）。 */
static inline bool itest_res_hello_shape_ok(const struct itest_res_frame *f)
{
	return f != NULL && f->payload_len == ITEST_RES_PAYLOAD_MAX;
}

/* ACK：payload 必须为空 —— payload_len == 0 **并且** 16 字节全零。宽度只是
 * “长度字段说 0”，传输缓冲里残留的字节同样参与判定。 */
static inline bool itest_res_ack_shape_ok(const struct itest_res_frame *f)
{
	return f != NULL && f->payload_len == 0u &&
	       itest_res_payload_tail_zero(f, 0u);
}

/* NACK：payload 只有 2 字节 reason，其后 14 字节保留为 0。 */
static inline bool itest_res_nack_shape_ok(const struct itest_res_frame *f)
{
	return f != NULL && f->payload_len == 2u &&
	       itest_res_payload_tail_zero(f, 2u);
}

/* 回执（ACK/NACK）的统一入口：接收侧所有“这是一条回执吗”的判断都走这里。
 * 其他 type 一律 false —— 回执判定不接受任何别的 type 借位。 */
static inline bool itest_res_receipt_shape_ok(const struct itest_res_frame *f)
{
	if (f == NULL) {
		return false;
	}
	if (f->type == ITEST_RES_ACK) {
		return itest_res_ack_shape_ok(f);
	}
	if (f->type == ITEST_RES_NACK) {
		return itest_res_nack_shape_ok(f);
	}
	return false;
}

/* START_GROUP 的保留段：payload[3] 与 payload[8..15]（见文件头布局）。
 * 非零即拒收 —— 而且必须在 arm / 取基线 / 跑组**之前**拒掉。 */
#define ITEST_RES_START_RESERVED_TAIL 8u

static inline bool itest_res_start_shape_ok(const struct itest_res_frame *f)
{
	return f != NULL && f->payload_len == ITEST_RES_PAYLOAD_MAX &&
	       f->payload[3] == 0u &&
	       itest_res_payload_tail_zero(f, ITEST_RES_START_RESERVED_TAIL);
}

/* START_ACK 的保留段：payload[14..15]。主核靠它区分“本次请求的回执”与
 * 一条格式合法但来源不明的同形帧。 */
#define ITEST_RES_START_ACK_RESERVED_TAIL 14u

static inline bool itest_res_start_ack_shape_ok(const struct itest_res_frame *f)
{
	return f != NULL && f->payload_len == ITEST_RES_PAYLOAD_MAX &&
	       itest_res_payload_tail_zero(
		       f, ITEST_RES_START_ACK_RESERVED_TAIL);
}

/* --------------------------------------------------- case 身份与摘要 */

/* 规范身份串：<app>/<core>/<suite>/<test>。
 *
 * 稳定 case_id = FNV-1a32(规范身份串)，**不使用链接序号**：同一个用例在
 * 任何一次构建、任何一次重排里都是同一个数；换 selection 后核/套件集合变了
 * 也只影响真的变了的那几条。
 *
 * 单用例套件（I3C target 的 34 项就是这种：`TGT_ZTEST(x)` 展开成
 * `ZTEST(x, x)`）在生成器与运行期同一条规则：套件注册用例数为 1 时，
 * test token 规范化为 "*"。生成器没法从源码里稳定枚举用例名时也写 "*"，
 * 运行期此时恰好也只有一条，于是两侧仍能对上。 */
#define ITEST_CASE_TOKEN_ANY "*"

static inline uint32_t itest_fnv1a32(const char *text)
{
	uint32_t h = 0x811C9DC5u;

	if (text == NULL) {
		return 0;
	}
	for (const char *p = text; *p != '\0'; p++) {
		h ^= (uint32_t)(uint8_t)*p;
		h *= 0x01000193u;
	}
	return h;
}

/* 把 <app>/<core>/<suite>/<test> 拼进调用方给的缓冲区再哈希。
 * 任一段超长返回 0（0 不会与任何合法 id 撞：FNV 结果 0 需要极端的输入）。 */
static inline uint32_t itest_res_case_id(const char *app, const char *core,
					 const char *suite, const char *test)
{
	char buf[128];
	size_t n = 0;
	const char *parts[4];

	if (app == NULL || core == NULL || suite == NULL || test == NULL) {
		return 0;
	}
	parts[0] = app;
	parts[1] = core;
	parts[2] = suite;
	parts[3] = test;

	for (int i = 0; i < 4; i++) {
		for (const char *p = parts[i]; *p != '\0'; p++) {
			if (n + 2 >= sizeof(buf)) {
				return 0;
			}
			buf[n++] = *p;
		}
		if (i != 3) {
			buf[n++] = '/';
		}
	}
	buf[n] = '\0';
	return itest_fnv1a32(buf);
}

/* 装配摘要（HELLO 里比对的那个数）。
 *
 * 与 selection_hash 的区别：selection_hash 只覆盖"哪几行是 true"，改一行
 * 用例源码、改一个包的 version、改协议版本它都看不出来 —— 于是两份**内容
 * 不同**的镜像可以互相当成"同一批"。装配摘要把下面这些都算进去：
 *   应用 id、selection 规范串、包 id/selection_id/核、
 *   每个包 suite.yaml 的内容、每个包源码文件的内容、
 *   协议版本、平台配置输入（conf/overlay/defines/features 清单）。
 * 生成器与 C 侧用同一套累加方式；本头文件里的 str_eater 是这套算法的
 * **参考实现**，运行期并不调用它 —— 目标代码只比对生成期落盘的那个常
 * 常量（ITEST_ASSEMBLY_DIGEST）。留在这里是为了“拿一份镜像就能重算
 * 摘要”，也为了让两侧算法有唯一书面契约。任何改这里的动作必须同步改
 * tools/itest_pkg/model.py 的 assembly_digest()，否则摘要会静默错位。 */
struct itest_res_str_eater {
	uint32_t h;
	uint32_t n;
};

static inline void itest_res_eat_init(struct itest_res_str_eater *e)
{
	e->h = 0x811C9DC5u;
	e->n = 0;
}

static inline void itest_res_eat(struct itest_res_str_eater *e, const char *s)
{
	e->n++;
	if (s == NULL) {
		itest_res_eat(e, "-");
		return;
	}
	for (const char *p = s; *p != '\0'; p++) {
		e->h ^= (uint32_t)(uint8_t)*p;
		e->h *= 0x01000193u;
	}
	e->h ^= 0x1Fu; /* 段分隔符，防止 "ab"+"c" 与 "a"+"bc" 同值 */
	e->h *= 0x01000193u;
}

#endif /* ITEST_RES_PROTO_H */
