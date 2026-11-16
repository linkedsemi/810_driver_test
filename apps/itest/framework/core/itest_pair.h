/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 双核绑定身份 —— 平台骨架侧的唯一入口。
 *
 * 数字全部来自构建期生成的 itest_pair_identity.h（源头是平台 platform.yaml 的
 * 核角色与 packs/<包>/suite.yaml 的 peer 段，由测试装配生成器校验两侧一致后
 * 才算数）。两个核各自把自己的三个字写进共享内存握手块，cpu1 在驱动 cpu2 之前
 * 逐个比对；不一致就拒绝这次双核运行，绝不拿一半证据拼出 PASS。
 *
 * 为什么用哈希而不是字符串：握手块一共 32 字节（struct itest_peer_shm），
 * 原来就有 reserved[3] 三个空闲字，改用途不改变平台内存布局；字符串塞不进去。
 *
 * 为什么 0 表示"没绑定"：没有声明 peer 的单核包不参与绑定，生成器写 0。
 * FNV-1a("") 是 0x811C9DC5 而不是 0，所以 0 不会和真实哈希撞车。
 */
#ifndef ITEST_PAIR_H
#define ITEST_PAIR_H

#if defined(ITEST_PAIR_IDENTITY_FILE)
#include ITEST_PAIR_IDENTITY_FILE
#endif

/* 没有生成文件时（例如有人单独编译这几个 .c 做语法检查）退化成"未绑定"，
 * 于是闸门对所有运行都返回 NOT_BOUND，行为与旧固件一致。 */
#ifndef ITEST_PAIR_ID_HASH
#define ITEST_PAIR_ID_HASH 0u
#endif
#ifndef ITEST_PAIR_PROTO_HASH
#define ITEST_PAIR_PROTO_HASH 0u
#endif
#ifndef ITEST_PAIR_VERSION
#define ITEST_PAIR_VERSION 0
#endif
#ifndef ITEST_PAIR_IS_PRIMARY
#define ITEST_PAIR_IS_PRIMARY 0
#endif
#ifndef ITEST_PAIR_IS_SECONDARY
#define ITEST_PAIR_IS_SECONDARY 0
#endif
#ifndef ITEST_SELECTION_HASH
#define ITEST_SELECTION_HASH 0u
#endif
#ifndef ITEST_PEER_PAIR_ID_HASH
#define ITEST_PEER_PAIR_ID_HASH 0u
#endif
#ifndef ITEST_PEER_PAIR_VERSION
#define ITEST_PEER_PAIR_VERSION 0
#endif
#ifndef ITEST_PAIR_ID_STR
#define ITEST_PAIR_ID_STR ""
#endif
#ifndef ITEST_PAIR_PROTO_STR
#define ITEST_PAIR_PROTO_STR ""
#endif
#ifndef ITEST_SELECTION_STR
#define ITEST_SELECTION_STR ""
#endif

/* 本镜像是否声明了双核绑定。0 = 单核镜像（没有双核 peer 包）。 */
#define ITEST_PAIR_BOUND (ITEST_PAIR_ID_HASH != 0u)

/* 比对结论。顺序即"先查哪一项"，报错只报第一处不一致。 */
enum itest_pair_verdict {
	ITEST_PAIR_OK = 0,
	/** 本镜像没有绑定双核对核：无事可做，不算失败。 */
	ITEST_PAIR_NOT_BOUND,
	/** 对核握手块里的 pair_id 还是 0：它那份镜像没有绑定双核。 */
	ITEST_PAIR_PEER_UNBOUND,
	/** pair.id 不一致：两侧不是同一对测试包。 */
	ITEST_PAIR_ID_MISMATCH,
	/** 协议版本不一致：test-id 表 / 结果结构改过一边。 */
	ITEST_PAIR_VERSION_MISMATCH,
	/** 选择面不一致：两份镜像不是同一份 selection.json 装出来的。 */
	ITEST_PAIR_SELECTION_MISMATCH,
};

#endif /* ITEST_PAIR_H */
