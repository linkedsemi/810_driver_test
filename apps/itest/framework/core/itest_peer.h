/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Integrated test peer protocol (cpu1 <-> cpu2).
 *
 * The ready handshake lives in shared SRAM and does NOT use mbox, so cpu2 can
 * report readiness before the mbox consumer is initialized. The control
 * channel is a separate 32-byte mbox consumer (see itest_ctrl_msg).
 *
 * Layout of struct itest_peer_shm is compatible with the prot v0 word array:
 *   +0 magic, +4 ident, +8 heartbeat. v1 adds boot_stage and error_code.
 */
#ifndef ITEST_PEER_H
#define ITEST_PEER_H

#include <stdint.h>

#include "itest_pair.h"
#include "itest_res_proto.h"
#include "itest_inventory.h"

/* Little-endian memory layout must read as ASCII "ITES" (0x49 0x54 0x45 0x53),
 * matching the prot v0 word array. Do not write 0x49544553 here: on this
 * little-endian core that stores "SETI". */
#define ITEST_PEER_MAGIC        0x53455449u
#define ITEST_PEER_VERSION      1u

#define ITEST_PEER_IDENT(v, s)  ((((uint32_t)(v)) << 16) | ((uint32_t)(s) & 0xffffu))
#define ITEST_PEER_IDENT_VERSION(i) (((uint32_t)(i)) >> 16)
#define ITEST_PEER_IDENT_STATE(i)   (((uint32_t)(i)) & 0xffffu)

enum itest_peer_state {
	ITEST_PEER_BOOT     = 0,
	ITEST_PEER_READY    = 1,
	ITEST_PEER_ERROR    = 2,
	ITEST_PEER_STOPPING = 3,
};

/* Shared-SRAM ready block. The address comes from port caps.peer_shm_addr.
 *
 * Ordering: cpu2 writes ident/heartbeat first and magic last, then flushes the
 * range; cpu1 invalidates before reading and only accepts READY after seeing
 * the heartbeat advance. Both cores may run with caches enabled.
 */
struct itest_peer_shm {
	uint32_t magic;              /* +0  ITEST_PEER_MAGIC */
	uint32_t ident;              /* +4  version << 16 | state */
	volatile uint32_t heartbeat; /* +8  incremented by cpu2 every 100 ms */
	uint32_t boot_stage;         /* +12 cpu2 boot progress */
	uint32_t error_code;         /* +16 negative errno */
	/* +20 双核绑定身份。原先这三个字叫 reserved[3]，改成身份用途后
	 * 块大小、地址、字段偏移全不变（下面仍有 32 字节的 _Static_assert）。
	 * cpu2 在宣称 READY 之前写好，cpu1 在驱动它之前逐个比对；
	 * 0 表示"本镜像没有绑定双核测试"。 */
	uint32_t pair_id;            /* +20 FNV-1a(pair.id) */
	uint32_t pair_ver;           /* +24 协议版本 pair.version */
	uint32_t selection_hash;     /* +28 FNV-1a(selection.json)：两侧必须同一份 */
};

/* Control channel message, carried by a dedicated 32-byte mbox consumer. */
/* Little-endian memory layout reads as ASCII "ICTL" (0x49 0x43 0x54 0x4c). */
#define ITEST_CTRL_MAGIC 0x4C544349u

enum itest_ctrl_type {
	ITEST_CTRL_START      = 1,
	ITEST_CTRL_DONE       = 2,
	ITEST_CTRL_MODE_SET   = 3,
	ITEST_CTRL_MODE_ACK   = 4,
	ITEST_CTRL_ABORT      = 5,
	/* Ask the peer which reset reason it latched at boot. Answered with
	 * MODE_ACK plus the reason in `arg0` -- cpu1 keeps the single console, so
	 * this is how cpu2's APP_IWDT_* verdict reaches it. */
	ITEST_CTRL_RESET_INFO = 6,
	/* Ask the peer to arm a watchdog and let it reset that hart.  `arg0` is
	 * the target id (see ITEST_HWRESET_*); no ACK is expected because the
	 * peer reboots. */
	ITEST_CTRL_HWRESET    = 7,
	/* Ask the peer to read `arg0` and answer with the value.  The peer arms a
	 * short watchdog first, so a denied access (which traps and parks the
	 * hart) turns into a hart reset instead of a dead board.
	 * Answered with MODE_ACK + the value in `arg0` when the read succeeds;
	 * NO answer at all when the IOPMP denied it. */
	ITEST_CTRL_IOPMP_PROBE = 8,
	/* Ask the peer for the cumulative pass/fail/cases of its
	 * dispatcher-driven suites (the I3C target ones).  Answered with
	 * MODE_ACK: pass in `arg0`, fail in the first payload word, executed
	 * case count in the second (same packing as START). */
	ITEST_CTRL_TARGET_STATS = 9,
	/* 主核 -> 次核：取本核注册用例清单。arg0 = 起始下标；应答 MODE_ACK，
	 * arg0 = 清单总条数，reserved[16] 装最多 4 个 case_id。由框架自己应答
	 * （ctrl_dispatch 里直接接住），不进入应用胶水的业务 handler。 */
	ITEST_CTRL_INVENTORY  = 10,
};

#define ITEST_HWRESET_APP_IWDG 1u

struct itest_ctrl_msg {
	uint32_t magic;      /* ITEST_CTRL_MAGIC */
	uint8_t  type;       /* enum itest_ctrl_type */
	uint8_t  group;      /* project group id */
	uint16_t seq;        /* sequence number */
	uint32_t status;     /* 0 = OK, negative errno otherwise */
	uint32_t arg0;       /* MODE_SET: 0 = I3C, 1 = I2C */
	uint8_t  reserved[16];
};

_Static_assert(sizeof(struct itest_peer_shm) == 32, "peer shm must be 32 bytes");
_Static_assert(sizeof(struct itest_ctrl_msg) == 32, "ctrl msg must be 32 bytes");

/* Primary (cpu1) side. */
void itest_peer_init_primary(void);
int  itest_peer_wait_ready(uint32_t timeout_ms);

/* 双核绑定闸门。0 = 可以驱动对核（包括 *verdict = ITEST_PAIR_NOT_BOUND
 * 这种"本镜像根本没绑定双核"的情形）；-EPROTO = 两侧镜像不是同一对，
 * 调用方必须拒绝这次双核运行。*verdict 可选，用来打出具体原因。 */
int itest_peer_pair_check(enum itest_pair_verdict *verdict);

/* verdict 的可读名字，只用于日志。 */
const char *itest_peer_pair_verdict_str(enum itest_pair_verdict v);

int  itest_peer_ctrl_init(void);
int  itest_peer_ctrl_send(const struct itest_ctrl_msg *msg);
typedef void (*itest_peer_ctrl_cb_t)(const struct itest_ctrl_msg *msg);
void itest_peer_ctrl_set_handler(itest_peer_ctrl_cb_t cb);

/* ---- 结果面（逐 case 结果分片同步） ----------------------------------
 *
 * 它与控制面**共用同一条 32 字节通道**，靠 magic 分流（"ICTL" / "ITRM"）。
 * 不新增 mbox 消费者、不动 MBOX/SHMEM 布局，正是任务要求的"现有通道运输"。
 *
 * 单一接收分发器：ISR 里只做一次 magic 比较，然后交给对应的 handler。
 * handler 在 ISR 上下文，必须自行把重活推给线程（itest_rsync 就是这样做的）。
 */
int  itest_peer_res_send(const struct itest_res_frame *f);
typedef void (*itest_peer_res_cb_t)(const struct itest_res_frame *f);
void itest_peer_res_set_handler(itest_peer_res_cb_t cb);

/* Blocking request/response.  This module owns the control callback so tests
 * and the shell do not fight over it; the peer answers with MODE_ACK carrying
 * the operation's status.  Returns 0 when an ACK arrived, -ETIMEDOUT otherwise;
 * *status (optional) receives the peer's status field. */
int itest_peer_request(uint8_t type, uint32_t arg0, uint32_t timeout_ms,
		       uint32_t *status);

/* Same, and also hands back the peer's `arg0` (the ACK payload).  Both out
 * parameters are optional. */
int itest_peer_request_ex(uint8_t type, uint32_t arg0, uint32_t timeout_ms,
			  uint32_t *status, uint32_t *peer_arg);

/* Same, but carries a parent-group selector (<=15 chars) in the message
 * payload - the low-level one-shot path for "run this group on the peer".
 * The public shell entry is `itest run <selection_id>` and it goes through
 * the result plane (protocol v2 START), not through this frame. */
int itest_peer_request_run(const char *group, uint32_t timeout_ms,
			   uint32_t *status);

/* Same, and also hands back the peer's totals for that run: pass in ACK
 * arg0, fail in payload word 0, number of suites it actually executed in
 * payload word 1.  The suite count is what tells a real run from a peer that
 * silently selected nothing (zero items must never read as PASS).
 * All out parameters are optional. */
int itest_peer_request_run_ex(const char *group, uint32_t timeout_ms,
			      uint32_t *status, uint32_t *pass,
			      uint32_t *fail, uint32_t *suites);

/* Cumulative totals of the peer's dispatcher-driven (I3C target) suites.
 * Same packing as request_run_ex; `cases` is the executed case count and
 * `total` the number of target suites the peer registered (a constant for
 * its image), so the caller can tell a full round from a partial one. */
int itest_peer_request_target_stats(uint32_t timeout_ms, uint32_t *pass,
				    uint32_t *fail, uint32_t *cases,
				    uint32_t *total);

/* 取对核注册用例清单的一片。`start` 是对核清单里的下标；成功时 *total 收到
 * 清单总条数，ids[] 收到 [start, start+ITEST_INVENTORY_CHUNK) 的 case_id
 * （越过末尾的位置填 0）。返回 0 = 收到 MODE_ACK，负值 = 负 errno。 */
int itest_peer_request_inventory(uint32_t start, uint32_t timeout_ms,
				 uint32_t *total,
				 uint32_t ids[ITEST_INVENTORY_CHUNK]);

/* Secondary (cpu2) side. */
void itest_peer_announce_ready(void);
void itest_peer_heartbeat_start(void);

#endif /* ITEST_PEER_H */
