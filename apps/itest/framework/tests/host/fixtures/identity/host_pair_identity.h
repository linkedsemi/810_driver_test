/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的**非零**双核绑定身份（形状与生成器写出的
 * itest_pair_identity.h 完全一致，见 tools/itest_pkg/generate.py 的
 * write_identity_header()）。
 *
 * 为什么必须有这一份：真实构建里 ITEST_PAIR_ID_HASH / ITEST_PEER_PAIR_ID_HASH
 * / ITEST_ASSEMBLY_DIGEST 都是非零的，而“没有生成文件时退化成 0”的兜底会让
 * HELLO 的身份校验在主机上变成 0 == 0 —— 那样“登记身份不符要被拒”这条契约
 * 根本没有被编译进去。这份 fixture 把三条非零身份钉在主机套件上：
 *
 *   pair  : host_pair / itest-res-v2 / v1（primary）
 *   peer  : host_pair / itest-res-v2 / v1（secondary）
 *
 * 两核报的是**同一个** pair id：真实生成器对同一个 pair 的两个核写同一个
 * 哈希（cpu1 与 cpu2 的 pair 段是同一份 id），所以 HELLO 的登记身份字在两
 * 个方向上相等。这一点正是 hello_mask() 能对两核共用一份谓词的前提。
 *
 * 数值故意选成互相不同、且都非零：任何一项被漏填或错填，主机套件都会在
 * NACK reason 上暴露出来，而不是悄悄通过。
 */
#ifndef ITEST_PAIR_IDENTITY_H
#define ITEST_PAIR_IDENTITY_H

/* 本镜像：pair id 为 0 表示本核没有绑定双核测试。 */
#define ITEST_PAIR_ID_HASH      2654435761u /* 0x9E3779B1 */
#define ITEST_PAIR_PROTO_HASH   2246822519u /* 0x85EBCA6B */
#define ITEST_PAIR_VERSION      1
#define ITEST_PAIR_IS_PRIMARY   1
#define ITEST_PAIR_IS_SECONDARY 0

/* 本镜像由哪一份 selection.json 装配出来（对核必须相同）。 */
#define ITEST_SELECTION_HASH    305419896u /* 0x12345678 */

/* 装配摘要：覆盖 selection / 包内容 / 协议版本 / 平台配置输入。 */
#define ITEST_ASSEMBLY_DIGEST   3235839489u /* 0xC0FFEE01 */

/* 逐 case 结果的身份段（规范串就是 <app>/<core>/<suite>/<test>）。 */
#define ITEST_APP_ID_STR        "host_app"
#define ITEST_CORE_ID_STR       "host"

/* 对核那一侧应该报什么。 */
#define ITEST_PEER_PAIR_ID_HASH 2654435761u /* 与 ITEST_PAIR_ID_HASH 相同 */
#define ITEST_PEER_PAIR_VERSION 1
#define ITEST_PEER_EXPECT_SUITES 1

/* 报错用的可读名字（只进日志，不参与比较）。 */
#define ITEST_PAIR_ID_STR       "host_pair"
#define ITEST_PAIR_PROTO_STR    "itest-res-v2"
#define ITEST_SELECTION_STR     "host_app"
#define ITEST_IMAGE_ID_STR      "host_itest"

#endif /* ITEST_PAIR_IDENTITY_H */
