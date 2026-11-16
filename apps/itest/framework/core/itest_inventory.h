/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 对核用例清单的运行期协商。
 *
 * 两核各自把“自己这个镜像里注册了哪些用例”算成一张 case_id 清单：
 *   - 次核（cpu2）在主核请求时按需应答；
 *   - 主核（cpu1）启动后（对核 READY）一次性取回，用来裁剪编译期静态枚举
 *     出的候选行（ITEST_CAT_CANDIDATE）。
 *
 * 为什么要有这一层：两核的构建不再互相消费 registration.json，主核的权威
 * 表里对核那一半只是按 packs.cmake + suite.yaml 枚举出的“候选”。候选到底
 * 有没有编进对核镜像，只有对核自己知道；启动后问一次，答案就是清单。
 *
 * 传输：复用现有 32 字节控制通道（同一 mbox consumer、同一 magic 分流），
 * 请求/应答停等。请求 arg0 = 起始下标；应答 arg0 = 清单总条数，reserved[16]
 * 按 4 字节装最多 4 个 case_id。主核按 4 个一批取完。
 *
 * 清单粒度是“执行端用例”（与结果帧同一个 case_id）。同名父组不会因为两核
 * 各有一半而变成两行——父组本来就只有一行，清单只决定这一行里哪些执行端
 * 真的存在。
 */
#ifndef ITEST_INVENTORY_H
#define ITEST_INVENTORY_H

#include <stdbool.h>
#include <stdint.h>

struct itest_ctrl_msg;

/* 单核注册用例清单的容量。与 itest_casecap 的快照容量同量级（实测驱动全集
 * 约 300 条）；超出时主核按“清单不可信”处理，候选行保持存在（保守）。 */
#define ITEST_INVENTORY_MAX 384

/* 一帧能装几个 case_id：控制消息 reserved[16] / sizeof(case_id)。两核共用。 */
#define ITEST_INVENTORY_CHUNK 4

#if defined(ITEST_PEER_SECONDARY)

/* 次核：应答一次清单请求。框架在 ctrl_dispatch() 里直接调用它，不进入
 * 应用胶水的控制 handler（那些 handler 只处理业务帧）。 */
void itest_inventory_handle(const struct itest_ctrl_msg *req);

#else /* 主核 */

/* 取回对核清单（分片请求）。成功返回 0；失败返回负 errno，调用方保持
 * “清单未知”状态（候选行一律按存在处理，绝不因协商失败裁掉真实用例）。
 * 清单条数超过 ITEST_INVENTORY_MAX 时同样按失败处理。 */
int itest_inventory_fetch(uint32_t timeout_ms);

/* 清单是否可用（只有 fetch 成功后才为 true）。 */
bool itest_inventory_ready(void);

/* case_id 是否在对核清单里（二分查找；清单未就绪时恒为 false）。 */
bool itest_inventory_has(uint32_t case_id);

/* 清单条数（未就绪时为 0）。 */
uint16_t itest_inventory_count(void);

#endif /* ITEST_PEER_SECONDARY */

#endif /* ITEST_INVENTORY_H */
