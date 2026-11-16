/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 逐 case 结果的**重组与判定**（纯 C，无 Zephyr 依赖）。
 *
 * 这一层故意做成可以在主机上编译并单测：判定规则（尤其是"什么情况不算
 * PASS"）是这套机制里最容易出错、也最不该靠上板试出来的部分。固件里 cpu1
 * 与主机自测跑的是同一份代码，规则不会漂移。
 *
 * 判定分两级，绝不混为一谈：
 *   transport_ok  帧齐了、序号连续、CRC 对、条数与声明一致 —— 只说明"搬完了"
 *   verdict       在搬运成功之上还要看内容：零条 / 全 SKIP / 未知 id /
 *                 重复 / 缺片 / 身份不符，任何一条都退到 INCOMPLETE，而不是
 *                 用 fail==0 拼一个好看的 PASS。
 */
#ifndef ITEST_RES_AGG_H
#define ITEST_RES_AGG_H

#include <stdbool.h>
#include <stdint.h>

#include "itest_res_proto.h"

/* 一批结果最多收多少条记录。cpu2 侧同一份上限用于本地结果表。 */
#define ITEST_RES_AGG_MAX_CASES 160

/* cpu1 侧"这一条 case_id 应该出现"的权威表项（由生成器产出）。 */
struct itest_res_expect {
	uint32_t case_id;
	const char *suite; /* 只用于打印，不参与比较 */
	uint8_t flags;     /* ITEST_RES_CF_DISPATCH 等，只用于分栏统计 */
};

struct itest_res_agg_cfg {
	const struct itest_res_expect *expect; /* 可为 NULL（不做 id 校验） */
	uint16_t expect_count;
	uint32_t run_id;
};

/* 逐状态计数，下标就是 enum itest_res_status。 */
struct itest_res_agg {
	struct itest_res_agg_cfg cfg;

	bool identity_ok;
	uint16_t proto_ver;
	uint32_t run_id;      /* RESULT_BEGIN 声明的批号（必须等于 cfg.run_id） */
	uint16_t declared;    /* RESULT_BEGIN 声明的记录条数 */
	uint16_t decl_crc;    /* RESULT_BEGIN 声明的全表 CRC16 */
	uint16_t counts[4];   /* PASS/FAIL/SKIP/NOT_RUN */
	uint16_t received;
	uint16_t unknown;     /* 不在权威表里的 case_id */
	uint16_t duplicate;   /* 同一 case_id 出现两次 */
	uint16_t synthetic;   /* 套件级合成条目（TGT_ZTEST 这类单用例套件） */

	uint16_t begin_seen;
	uint16_t end_seen;
	uint16_t end_crc;
	uint16_t end_total;
	uint8_t  end_flags;
	uint16_t missing;     /* 权威表里有、本次没收到 */
	uint16_t reason;      /* 第一处不满足的原因码 */

	struct itest_res_case cases[ITEST_RES_AGG_MAX_CASES];
	uint32_t seen_bitmap[(ITEST_RES_AGG_MAX_CASES + 31) / 32];
};

struct itest_res_agg_report {
	bool transport_ok;
	bool identity_ok;
	uint16_t proto_ver;
	uint32_t run_id;
	uint16_t declared;
	uint16_t received;
	uint16_t unknown;
	uint16_t duplicate;
	uint16_t missing;
	uint16_t counts[4];
	uint8_t  verdict; /* 0=PASS 1=FAIL 2=INCOMPLETE（与 itest_run.h 一致） */
	uint16_t reason;
};

/* 判定结论用的三态值：与 itest_run.h 的 ITEST_RUN_* 取值一致，
 * 这里重复定义是为了让本文件不依赖 core 层头文件（主机单测只带 common/）。 */
#define ITEST_RES_VERDICT_PASS       0
#define ITEST_RES_VERDICT_FAIL       1
#define ITEST_RES_VERDICT_INCOMPLETE 2

void itest_res_agg_init(struct itest_res_agg *a,
			const struct itest_res_agg_cfg *cfg);

/* HELLO/HELLO_ACK 比对的结果：identity_ok 由调用方算好传进来。 */
void itest_res_agg_note_identity(struct itest_res_agg *a, bool ok,
				 uint16_t proto_ver);

/* 依次喂帧。返回 0 = 收下，负 errno 风格码 = 拒收（原因写进 a->reason）：
 *   -EPROTO  帧不合法（magic/type/run_id/长度/CRC）
 *   -ENOMSG  顺序不对（BEGIN 之前来 DATA、END 之前条数不够……）
 *   -EEXIST  case_id 重复
 *   -ENOENT  case_id 不在权威表里
 * 注意：重复**帧**（同 seq）由传输层用 ACK 处理，不会二次喂到这里。 */
int itest_res_agg_begin(struct itest_res_agg *a,
			const struct itest_res_frame *f);
int itest_res_agg_data(struct itest_res_agg *a,
		       const struct itest_res_frame *f);
int itest_res_agg_end(struct itest_res_agg *a,
		      const struct itest_res_frame *f);

/* 出结论。transport_ok 与 verdict 分开给：
 * 搬运完整但内容不合格（全 SKIP / 零条 / 缺片）时 transport_ok 为 true、
 * verdict 为 INCOMPLETE —— 这正是"收全了但没通过"的情形。 */
void itest_res_agg_report(const struct itest_res_agg *a,
			  struct itest_res_agg_report *out);

/* 状态码/原因码的可读文本（cpu1 打印用，也用于单测断言）。 */
const char *itest_res_status_str(uint8_t status);
const char *itest_res_reason_str(uint16_t reason);

/* 把权威表算成"本次应该收到多少条"（重复 case_id 视为权威表自身损坏，
 * 返回条数并把 bad 置 true）。 */
uint16_t itest_res_expect_check(const struct itest_res_expect *tbl,
				uint16_t n, uint32_t *first_dup);

#endif /* ITEST_RES_AGG_H */
