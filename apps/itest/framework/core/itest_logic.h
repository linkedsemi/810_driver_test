/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 运行时只有三级：**父组** / **逻辑 case** / **执行端**。
 *
 *   1. 父组      catalog 的 group 行（ITEST_CATALOG_GROUPS）。一行 =
 *              selection.json 的一个选择项，**唯一可执行单元**：
 *              `itest run <selection_id>`。它不再绑定单个包，也不再有
 *              套件短名或单 case 入口。
 *   2. 逻辑 case catalog 的 logical 行（ITEST_CATALOG_LOGICAL_CASES）。一行 =
 *              组内一个测试语义单元（I3C = 一条 protocol_key，其余 = 一条
 *              真实 ZTEST 用例），由一到多条执行端共同裁决。
 *   3. 执行端    catalog 的 case 行（ITEST_CATALOG_CASES）。一行 =
 *              逻辑 case 在某一核、某一套件上的一次执行，端点 mask（CPU1 /
 *              CPU2 / 双端）就是这些行 cpu 列的并集。
 *
 * 用户看到的每一条结论都落在**父组**上；父组内部的 PASS 计数按**逻辑
 * case** 数，不按执行端数（否则双端父组的分数会因“两端各一条”而变形）。
 *
 * service / multi_role / boot_state 之类的特殊语义由测试包内部消化：它们
 * 最终仍然表现为普通执行端，不出现在任何运行时分类分支里。
 *
 * CPU1 只保留每个父组的**最近一次完整快照**：整组一次性定稿（同一 run），
 * 不跨批拼接。没跑过的父组就是 NOT RUN。
 *
 * 数据来源只有一张生成表（ITEST_CATALOG_FILE，由 tools/itest_pkg 产出）：
 *   ITEST_CATALOG_GROUPS        父组行（label == selection_id）
 *   ITEST_CATALOG_PARENTS       父组契约（selector / 完整预算 / 计数）
 *   ITEST_CATALOG_LOGICAL_CASES 逻辑 case 行
 *   ITEST_CATALOG_CASES         执行端行
 *   ITEST_CATALOG_OFF           选择面里明确关闭的名字
 * 本文件不出现任何测试名、前缀或“第几个数组元素”的判断。
 */
#ifndef ITEST_LOGIC_H
#define ITEST_LOGIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 生成表是硬依赖：没有它就只剩“猜”。宁可编不过，也不要静默退回启发式。 */
#ifndef ITEST_CATALOG_FILE
#error "ITEST_CATALOG_FILE 未定义：由 cmake/itest_app.cmake 注入生成的 itest_catalog.h"
#endif
#include ITEST_CATALOG_FILE

/* 编译期静态枚举出的对核候选行（生成器拿不到对核真实登记时使用）。
 * 次核是否真的编入由运行期结果流确认；缺席不算缺片。 */
#ifndef ITEST_CAT_CANDIDATE
#define ITEST_CAT_CANDIDATE 0x10u
#endif

/* 逻辑测试结论。前三个与 itest_run.h 的 ITEST_RUN_* 同值，方便直接互转；
 * NOT_RUN 表示这条 group 还没有任何一次结果。 */
#define ITEST_LOGIC_PASS       0
#define ITEST_LOGIC_FAIL       1
#define ITEST_LOGIC_INCOMPLETE 2
#define ITEST_LOGIC_NOT_RUN    3

/* 逻辑层自己的原因码（>= 0x100），低值直接沿用 itest_res_reason。
 * 分开命名是为了让“缺片/运输不完整”与“断言失败”在输出里读得出区别。 */
#define ITEST_LOGIC_R_MISSING   0x101u /* 该 group 的 case 本轮没收到 */
#define ITEST_LOGIC_R_TRANSPORT 0x102u /* 对核结果运输/校验不完整 */

/* catalog 的三级行在 C 侧的形状。字段与生成宏逐列对应。 */

/* 第一级：父组（ITEST_CATALOG_GROUPS）。label == selection_id，是这个行
 * 唯一对用户可见的名字（`itest run <label>`）。 */
struct itest_group {
	uint16_t index;
	const char *label;   /* 用户可见名字 = selection_id */
	const char *pack;    /* 成员包实例，逗号分隔 */
	const char *command; /* 执行选择器 = selection_id（无套件短名） */
	const char *suites;  /* 成员套件，逗号分隔（含对核成员） */
	uint32_t budget_ms;  /* 完整执行预算 = 成员包 timeout 之和 */
	const char *key;     /* 双端协议名，单端为 "" */
};

/* 父组级契约（ITEST_CATALOG_PARENTS）。selector 是稳定 16 位数字，只由
 * selection_id 决定（重排不变），0 表示“无选择器”。 */
struct itest_parent {
	uint16_t selector;
	uint16_t group;      /* 在 GROUPS 里的下标 */
	const char *selection_id;
	const char *packs;   /* 成员包，逗号分隔 */
	uint32_t budget_ms;  /* 与 group 行同一值 */
	uint16_t logical_cases;
	uint16_t endpoints;
	uint8_t fullmatch;
};

/* 第二级：逻辑 case（ITEST_CATALOG_LOGICAL_CASES）。key 是它在组内的定位
 * 键（I3C = protocol_key，其余 = 套件名或 套件/用例）。执行端行靠
 * (group, key) 归到它下面。 */
struct itest_logical {
	uint16_t index;
	uint16_t group;
	const char *key;
	const char *category;
	uint16_t endpoints;
	uint16_t cases;
	uint8_t fullmatch;
};

/* 第三级：执行端（ITEST_CATALOG_CASES）。一行只属于一核。 */
struct itest_case {
	uint32_t id;    /* 规范身份串的 FNV-1a，跨核唯一 */
	uint16_t group; /* 所属父组在 GROUPS 里的下标 */
	uint8_t cpu;    /* ITEST_CAT_CPU1 / ITEST_CAT_CPU2，mask 的位 */
	const char *suite;
	const char *test;  /* 生成期归一化的用例 token，"*" = 套件级合成 */
	const char *klass; /* safe / peer / manual / destructive / blocked */
	uint8_t flags;     /* DISPATCH / SYNTHETIC / DRIVE / FULLMATCH */
	const char *key;   /* 所属逻辑 case 的键（与 LOGICAL_CASES 同值） */
};

/* 一条逻辑 case 在**最近一次整组快照**里的结论。 */
struct itest_logic_logical_state {
	uint8_t verdict;   /* ITEST_LOGIC_* */
	uint16_t reason;   /* 首要原因码 */
	const char *suite; /* 首个失败/缺片的套件；NULL = 没有 */
};

/* 一个父组最近一次**整组**结果的快照（冻结后不变，下一次运行整份覆盖）。
 * 快照带 run：它只可能来自一次完整的、同一个 run 的执行，不跨批拼接。 */
struct itest_logic_latest {
	uint8_t verdict;   /* ITEST_LOGIC_* */
	uint8_t mask;      /* 本父组的端点集合：ITEST_CAT_CPU1|CPU2 */
	uint16_t reason;   /* 首要原因码 */
	const char *suite; /* 首个失败/缺片的套件；NULL = 没有 */
	uint32_t run;      /* 产生这份快照的 run_id（0 = 从未运行） */
	uint16_t pass;     /* 快照里 PASS 的逻辑 case 数 */
	uint16_t total;    /* 快照里的逻辑 case 总数 */
};

/* 名字归属（Shell 路由用）。只回答事实，不做猜测。 */
enum itest_name_state {
	ITEST_NAME_LOCAL = 0, /* 本核有 case -> 本核跑 */
	ITEST_NAME_REMOTE,    /* 只有对核有 case -> 交给同一个 runner */
	ITEST_NAME_DISABLED,  /* selection.json 里明确关闭 -> NOT ENABLED */
	ITEST_NAME_UNKNOWN,   /* 没有任何登记 -> NOT AVAILABLE */
};

/* ------------------------------------------------------------- catalog 视图 */

uint16_t itest_logic_group_count(void);
const struct itest_group *itest_logic_group(uint16_t index);

/* 父组契约（selector / 完整预算 / 计数）。 */
uint16_t itest_logic_parent_count(void);
const struct itest_parent *itest_logic_parent(uint16_t index);

/* group 下标 -> 父组下标（找不到返回 -1）。 */
int itest_logic_parent_of_group(uint16_t group);

/* 稳定 selector -> group 下标（找不到返回 -1）。START_GROUP 只认它：
 * 名字不参与线格式，也不做前缀/截断匹配。 */
int itest_logic_group_by_selector(uint16_t selector);
const struct itest_parent *itest_logic_parent_by_selector(uint16_t selector);

/* 父组的完整执行预算（catalog 的 budget_ms）；越界返回 0。 */
uint32_t itest_logic_group_budget(uint16_t group);

uint16_t itest_logic_logical_count(void);
const struct itest_logical *itest_logic_logical(uint16_t index);

/* 本父组的逻辑 case 数（= 快照分母）。 */
uint16_t itest_logic_logical_count_of_group(uint16_t group);

uint16_t itest_logic_case_count(void);
const struct itest_case *itest_logic_case(uint16_t index);

/* 这一条执行端行在当前镜像组合里是否存在（运行期对核清单裁剪候选行）。
 * 越界返回 false；清单不可用时候选行按存在处理。 */
bool itest_logic_case_active(uint16_t index);

/* 本核某个套件的 catalog 行（分类/派发位都从它读）；没有返回 NULL。 */
const struct itest_case *itest_logic_case_of_suite(const char *suite);

/* group 的端点 mask（0 / CPU1 / CPU2 / 双端）。 */
uint8_t itest_logic_group_mask(uint16_t index);

/* 这个父组在**当前镜像组合**里是否真实存在：至少有一个执行端行不是
 * “编译期静态枚举、启动后被对核清单裁掉的候选”。全部执行端都被裁掉的
 * 父组不进 `itest list` / `itest summary`，`itest run <id>` 回 NOT ENABLED。
 * 对核清单没取到时候选行按存在处理，所以这个函数只在确知缺席时才为 false。 */
bool itest_logic_group_active(uint16_t index);

/* 名字 -> group 下标。只接受**精确**的 selection_id（label）；
 * 套件名、包名、前缀、单 case 名一律不算命中（返回 -1）。 */
int itest_logic_group_by_name(const char *name);

/* 父组 -> 成员套件清单（逗号分隔，catalog 的静态字串）。 */
const char *itest_logic_members(const char *name);

enum itest_name_state itest_logic_name_state(const char *name);

/* ------------------------------------------------------------ 一轮的生命周期 */

/* 开始一轮：清空本轮 case 状态、参与标记与运输结论（上一轮结果保留）。 */
void itest_logic_begin(uint32_t run_id);

/* 本地时钟兜底用的单调 run_id（对核会话另有 itest_rsync_next_run_id）。 */
uint32_t itest_logic_next_run_id(void);
uint32_t itest_logic_run_id(void);

/* 记一条逐 case 结果（本地 stats 增量或对核结果帧都走这里）。
 * 不在 catalog 里的 case_id 直接丢弃（那是别的镜像的用例）。 */
void itest_logic_note_case(uint32_t case_id, uint8_t status, uint16_t reason);

/* 这个套件本轮会被执行 —— 本核 runner 在调 ztest 之前、或开对核会话前
 * 按期待集标记。作用是让“参与了但一条结果都没回来”（卡死 / 零执行 /
 * 对核不应答 / CRC 坏）与“本轮根本没涉及”读得出来。 */
void itest_logic_note_suite_started(const char *suite);

/* 对核整体运输结论（身份 / CRC / 分片 / 丢帧）。ok=false 时该批涉及的对核
 * 端点都判 INCOMPLETE，不会被“收到的那几条是 PASS”拼成 PASS。
 * 这只是内部判定输入，不产生任何 Shell 字段。 */
/* 对核运输结论，按父组记账：一次命令里逐组跑 `all` 时，每组各写各的，
 * 后一组的缺失不能污染前一组的判定。group < 0 = 应用到所有组。 */
void itest_logic_note_remote(int group, bool ok, uint16_t reason);

/* 本轮结束：把每个被触及的 group 冻结成“最近一次结果”。幂等。 */
void itest_logic_freeze(void);

/* 本轮结论（freeze 之后有效）：FAIL > INCOMPLETE > PASS；没有触及任何
 * group 时返回 ITEST_LOGIC_NOT_RUN（调用方不应把它当成通过）。 */
uint8_t itest_logic_run_verdict(void);

/* 本组**当前轮**（未冻结）的即时结论：与 freeze 时同一套 group_eval 规则。
 * 逐组 `run all` 用它合成每组的返回值 —— 批跑的 freeze 在最后一组之后才做，
 * 在那之前 itest_logic_run_verdict() 还是上一轮的值，SKIP / NOT_RUN 这类
 * 只体现在逻辑层的问题会被漏成 PASS。未触及返回 NOT_RUN。 */
uint8_t itest_logic_group_current_verdict(uint16_t group);

/* ------------------------------------------------------------- 输出（仅主核） */

/* `itest list`：**每个父组一行**（名字 / 端点 mask / 逻辑 case 数 / 协议键）。 */
void itest_logic_print_list(void);

/* `itest summary`：每个父组一行（最近一次整组快照：判定 + PASS 数/逻辑 case
 * 总数）；只展开 FAIL / INCOMPLETE 的逻辑 case 与必需端点状态。没跑过的是
 * NOT RUN（没有快照，也就不显示分数）。 */
void itest_logic_print_summary(void);

const struct itest_logic_latest *itest_logic_latest(uint16_t index);

/* 一条逻辑 case 在最近一次整组快照里的结论（越界返回 NULL）。 */
const struct itest_logic_logical_state *itest_logic_logical_latest(
	uint16_t index);

#endif /* ITEST_LOGIC_H */
