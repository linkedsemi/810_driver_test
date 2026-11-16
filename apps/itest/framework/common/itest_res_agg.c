/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 逐 case 结果重组与判定。规则见 itest_res_agg.h 顶部。
 */
#include "itest_res_agg.h"

#include <errno.h>
#include <string.h>

static bool expect_has(const struct itest_res_agg *a, uint32_t case_id,
		       uint8_t *flags)
{
	if (a->cfg.expect == NULL) {
		return true; /* 没给权威表：不做比对（仅诊断用途） */
	}
	for (uint16_t i = 0; i < a->cfg.expect_count; i++) {
		if (a->cfg.expect[i].case_id == case_id) {
			if (flags != NULL) {
				*flags = a->cfg.expect[i].flags;
			}
			return true;
		}
	}
	return false;
}

static void set_reason(struct itest_res_agg *a, uint16_t reason)
{
	if (a->reason == ITEST_RES_R_NONE) {
		a->reason = reason;
	}
}

void itest_res_agg_init(struct itest_res_agg *a,
			const struct itest_res_agg_cfg *cfg)
{
	memset(a, 0, sizeof(*a));
	if (cfg != NULL) {
		a->cfg = *cfg;
	}
	a->identity_ok = true; /* 没做 HELLO 的调用方显式覆盖 */
}

void itest_res_agg_note_identity(struct itest_res_agg *a, bool ok,
				 uint16_t proto_ver)
{
	a->identity_ok = ok;
	a->proto_ver = proto_ver;
}

static bool frame_ok(const struct itest_res_agg *a,
		     const struct itest_res_frame *f, uint8_t type)
{
	/* run_id 必须**严格**等于本批：没有通配、也不接受 0（"未知批"）。
	 *
	 * seq 这组帧的连续性由传输层保证（stop-and-wait + ACK），聚合层不再
	 * 维护第二套序号状态，所以这里只把帧自身的 seq 填回去做格式校验；
	 * 重点是**参数必须是具体值**，不存在"跳过校验"的逃逸口。
	 *
	 * 0 也不是合法批号：若配置为 0 而帧也是 0，一条“没有批号”的帧就会与
	 * 另一条同样没有批号的帧拼成一份结论。这里按上面的契约明确拒绝，而不是
	 * 把 0 当成一个普通的相等值。 */
	if (a->cfg.run_id == 0u) {
		return false;
	}
	if (!itest_res_frame_valid(f, type, a->cfg.run_id, f->seq)) {
		return false;
	}
	return true;
}

int itest_res_agg_begin(struct itest_res_agg *a,
			const struct itest_res_frame *f)
{
	if (!frame_ok(a, f, ITEST_RES_RESULT_BEGIN) ||
	    f->payload_len != ITEST_RES_PAYLOAD_MAX) {
		set_reason(a, ITEST_RES_R_PROTO);
		return -EPROTO;
	}
	a->run_id = f->run_id;
	a->declared = (uint16_t)itest_res_get_u16(&f->payload[0]);
	a->decl_crc = itest_res_get_u16(&f->payload[2]);
	/* payload[4..7] 是发送侧的状态计数，仅用于交叉核对；
	 * payload[8..11] 是 flags。 */
	a->begin_seen++;
	return 0;
}

int itest_res_agg_data(struct itest_res_agg *a,
		       const struct itest_res_frame *f)
{
	uint16_t n;

	if (!frame_ok(a, f, ITEST_RES_RESULT_DATA)) {
		set_reason(a, ITEST_RES_R_PROTO);
		return -EPROTO;
	}
	if (a->begin_seen == 0 || a->end_seen != 0) {
		set_reason(a, ITEST_RES_R_PROTO);
		return -ENOMSG;
	}
	if (f->payload_len == 0 ||
	    (f->payload_len % ITEST_RES_RECORD_SIZE) != 0 ||
	    f->payload_len > ITEST_RES_CASES_PER_FRAME * ITEST_RES_RECORD_SIZE) {
		set_reason(a, ITEST_RES_R_PROTO);
		return -EPROTO;
	}

	n = (uint16_t)(f->payload_len / ITEST_RES_RECORD_SIZE);
	for (uint16_t i = 0; i < n; i++) {
		const uint8_t *p = &f->payload[i * ITEST_RES_RECORD_SIZE];
		struct itest_res_case rec;
		uint8_t tbl_flags = 0;

		rec.case_id = itest_res_get_u32(&p[0]);
		rec.status = p[4];
		rec.flags = p[5];
		rec.reason = itest_res_get_u16(&p[6]);

		if (rec.status > ITEST_RES_NOT_RUN || rec.case_id == 0u) {
			set_reason(a, ITEST_RES_R_PROTO);
			return -EPROTO;
		}
		/* 重复：同一 case_id 出现在本批两次（重传的**帧**由传输层
		 * 用 ACK 挡掉，走不到这里）。 */
		for (uint16_t k = 0; k < a->received; k++) {
			if (a->cases[k].case_id == rec.case_id) {
				a->duplicate++;
				set_reason(a, ITEST_RES_R_AGG);
				return -EEXIST;
			}
		}
		if (!expect_has(a, rec.case_id, &tbl_flags)) {
			a->unknown++;
			set_reason(a, ITEST_RES_R_AGG);
			return -ENOENT;
		}
		if (a->received >= ITEST_RES_AGG_MAX_CASES) {
			set_reason(a, ITEST_RES_R_AGG);
			return -ENOSPC;
		}
		if ((rec.flags & ITEST_RES_CF_SYNTHETIC) != 0u) {
			a->synthetic++;
		}
		a->cases[a->received++] = rec;
		a->counts[rec.status]++;
	}
	return 0;
}

int itest_res_agg_end(struct itest_res_agg *a,
		      const struct itest_res_frame *f)
{
	if (!frame_ok(a, f, ITEST_RES_RESULT_END) ||
	    f->payload_len != ITEST_RES_PAYLOAD_MAX) {
		set_reason(a, ITEST_RES_R_PROTO);
		return -EPROTO;
	}
	if (a->begin_seen == 0) {
		set_reason(a, ITEST_RES_R_PROTO);
		return -ENOMSG;
	}
	a->end_seen++;
	a->end_total = (uint16_t)itest_res_get_u16(&f->payload[0]);
	a->end_crc = itest_res_get_u16(&f->payload[2]);
	a->end_flags = f->payload[8];
	return 0;
}

static uint16_t received_crc(const struct itest_res_agg *a)
{
	uint16_t crc = 0xFFFFu;

	for (uint16_t i = 0; i < a->received; i++) {
		uint8_t buf[ITEST_RES_RECORD_SIZE];

		itest_res_put_u32(&buf[0], a->cases[i].case_id);
		buf[4] = a->cases[i].status;
		buf[5] = a->cases[i].flags;
		itest_res_put_u16(&buf[6], a->cases[i].reason);
		crc = itest_res_crc16(crc, buf, sizeof(buf));
	}
	return crc;
}

static uint16_t count_missing(const struct itest_res_agg *a)
{
	uint16_t missing = 0;

	if (a->cfg.expect == NULL) {
		return 0;
	}
	for (uint16_t i = 0; i < a->cfg.expect_count; i++) {
		uint32_t id = a->cfg.expect[i].case_id;
		bool found = false;

		for (uint16_t k = 0; k < a->received; k++) {
			if (a->cases[k].case_id == id) {
				found = true;
				break;
			}
		}
		if (!found) {
			/* 候选条目（编译期静态枚举、次核可能根本没编）缺席
			 * 不算缺片；它若出现仍是正常记录。 */
			if ((a->cfg.expect[i].flags & ITEST_RES_CF_OPTIONAL) != 0u) {
				continue;
			}
			missing++;
		}
	}
	return missing;
}

void itest_res_agg_report(const struct itest_res_agg *a,
			  struct itest_res_agg_report *out)
{
	bool truncated = (a->end_flags & ITEST_RES_F_TRUNCATED) != 0u;

	memset(out, 0, sizeof(*out));
	out->identity_ok = a->identity_ok;
	out->proto_ver = a->proto_ver;
	out->run_id = a->run_id;
	out->declared = a->declared;
	out->received = a->received;
	out->unknown = a->unknown;
	out->duplicate = a->duplicate;
	out->missing = count_missing(a);
	out->reason = a->reason;
	for (int i = 0; i < 4; i++) {
		out->counts[i] = a->counts[i];
	}

	/* 搬运层：三帧齐、条数对上、CRC 对上、没被截断。ACK 收到与否不在
	 * 这里 —— 收到 ACK 只说明对面听懂了，不说明结果搬完了。 */
	out->transport_ok = (a->begin_seen == 1) && (a->end_seen == 1) &&
			    !truncated && (a->end_total == a->received) &&
			    (a->end_crc == received_crc(a)) &&
			    (a->declared == a->received) &&
			    (a->decl_crc == a->end_crc);

	/* 功能层：优先级 FAIL > INCOMPLETE > PASS。 */
	if (out->unknown != 0 || out->duplicate != 0 || a->reason == ITEST_RES_R_AGG) {
		out->verdict = ITEST_RES_VERDICT_INCOMPLETE;
	} else if (!out->identity_ok) {
		out->verdict = ITEST_RES_VERDICT_INCOMPLETE;
	} else if (!out->transport_ok) {
		out->verdict = ITEST_RES_VERDICT_INCOMPLETE;
	} else if (out->counts[ITEST_RES_FAIL] != 0) {
		out->verdict = ITEST_RES_VERDICT_FAIL;
	} else if (out->received == 0) {
		/* 零执行：ztest 对 0 个用例返回成功，这里必须自己判死。 */
		out->verdict = ITEST_RES_VERDICT_INCOMPLETE;
		if (out->reason == ITEST_RES_R_NONE) {
			out->reason = ITEST_RES_R_ZERO_CASE;
		}
	} else if (out->counts[ITEST_RES_PASS] == 0) {
		/* 全 SKIP / 全 NOT_RUN：没有一条功能结论，不能报 PASS。 */
		out->verdict = ITEST_RES_VERDICT_INCOMPLETE;
		if (out->reason == ITEST_RES_R_NONE) {
			out->reason = ITEST_RES_R_SKIPPED;
		}
	} else if (out->missing != 0) {
		out->verdict = ITEST_RES_VERDICT_INCOMPLETE;
		if (out->reason == ITEST_RES_R_NONE) {
			out->reason = ITEST_RES_R_AGG;
		}
	} else {
		out->verdict = ITEST_RES_VERDICT_PASS;
	}
}

const char *itest_res_status_str(uint8_t status)
{
	switch (status) {
	case ITEST_RES_PASS:
		return "PASS";
	case ITEST_RES_FAIL:
		return "FAIL";
	case ITEST_RES_SKIP:
		return "SKIP";
	case ITEST_RES_NOT_RUN:
		return "NOT_RUN";
	default:
		return "?";
	}
}

const char *itest_res_reason_str(uint16_t reason)
{
	switch (reason) {
	case ITEST_RES_R_NONE:
		return "none";
	case ITEST_RES_R_ASSERT:
		return "assertion failed";
	case ITEST_RES_R_TIMEOUT:
		return "timeout";
	case ITEST_RES_R_ZERO_CASE:
		return "suite ran no case";
	case ITEST_RES_R_SKIPPED:
		return "skipped";
	case ITEST_RES_R_NOT_RUN:
		return "not run";
	case ITEST_RES_R_AGG:
		return "aggregate check failed";
	case ITEST_RES_R_IDENTITY:
		return "identity mismatch";
	case ITEST_RES_R_PROTO:
		return "protocol error";
	case ITEST_RES_R_ABORTED:
		return "aborted";
	case ITEST_RES_R_PEER:
		return "peer unreachable";
	default:
		return "?";
	}
}

uint16_t itest_res_expect_check(const struct itest_res_expect *tbl,
				uint16_t n, uint32_t *first_dup)
{
	uint32_t dup = 0;

	if (first_dup != NULL) {
		*first_dup = 0;
	}
	if (tbl == NULL) {
		return 0;
	}
	for (uint16_t i = 0; i < n; i++) {
		for (uint16_t k = 0; k < i; k++) {
			if (tbl[i].case_id == tbl[k].case_id) {
				dup = tbl[i].case_id;
				if (first_dup != NULL) {
					*first_dup = dup;
				}
				return n;
			}
		}
	}
	return n;
}
