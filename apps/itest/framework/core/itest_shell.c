/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * `itest` shell commands。公共命令只有三条：list / run / summary。
 *
 * 三者读的是同一张 catalog（itest_catalog.h），但**运行时只有三级**：
 *   list    每个**父组**一行：selection_id / 端点 mask / 逻辑 case 数 / 协议键
 *   run     唯一可执行单元 = 父组；整组跑完，结论只给三态
 *   summary 每个父组的最近一次**整组**快照（没跑过 = NOT RUN）
 *
 * `run` 的选择器只有两个保留字加一个形状：
 *   无参数 / `all-local`  本核整批
 *   `all`                  双核整批
 *   `<selection_id>`       精确命中一个父组（组内全部逻辑 case 一起跑）
 *
 * 名字只做**精确**比较：套件名前缀、包名、单 case 名和任何尾随字符都
 * 不是选择器。它们在任何帧发出去之前被拒（零发送）—— 一个误敲的尾随
 * 字符不得变成“问了对核一句”，也不得变成“跑了一个组”。
 *
 * 没有 diag 命令，也没有“常规/诊断”两套输出：运输层细节只用于内部
 * 判定 INCOMPLETE，不作为 Shell 字段出现。板上状态不可信时，公共门禁只
 * 提示整板复位，没有复位/解锁命令。
 */
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <errno.h>
#include <string.h>

#include "itest_logic.h"
#include "itest_run.h"

static int cmd_list(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(sh);
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	itest_run_list();
	return 0;
}

static int cmd_summary(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(sh);
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	itest_run_summary();
	return 0;
}

static int cmd_run(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(sh);

	/* 无参数 = 本核整批。 */
	if (argc < 2) {
		return itest_run_group("all-local");
	}

	if (strcmp(argv[1], "all") == 0) {
		return itest_run_group("all");
	}

	/* 名字只接受**精确**的 selection_id（父组）。判断读的是 catalog，
	 * 不认套件名、包名、前缀或单 case 名（itest_logic_group_by_name 的
	 * 唯一职责就是这个）。命中之后组内**全部**逻辑 case 一起跑 —— 没有
	 * “只跑组里某一个套件”的次级入口。 */
	if (itest_logic_group_by_name(argv[1]) >= 0) {
		return itest_run_group(argv[1]);
	}

	/* 未命中：把“为什么”说清楚，但一帧都不发。
	 *
	 * 这里不向对核转发任何尝试：不存在的名字不能被丢给 cpu2 试一遍，
	 * 一个只剩套件名（或带尾随空格）的字符串也不该在那个核上变得“可执行”。 */
	switch (itest_logic_name_state(argv[1])) {
	case ITEST_NAME_DISABLED:
		printk("[itest] %s: NOT ENABLED (turned off in this image's "
		       "selection.json)\n", argv[1]);
		return -ENOENT;
	case ITEST_NAME_LOCAL:
	case ITEST_NAME_REMOTE:
	case ITEST_NAME_UNKNOWN:
	default:
		printk("[itest] %s: NOT AVAILABLE (not a parent selection_id in "
		       "this image)\n", argv[1]);
		return -ENOENT;
	}
}

SHELL_STATIC_SUBCMD_SET_CREATE(sub_itest,
	SHELL_CMD_ARG(list, NULL,
		      "List parent groups (selection_id, endpoints, logical cases)",
		      cmd_list, 1, 0),
	SHELL_CMD_ARG(run, NULL,
		      "Run tests: no argument = this core's batch; 'all' = both "
		      "cores; <selection_id> = one whole parent group",
		      cmd_run, 1, 1),
	SHELL_CMD_ARG(summary, NULL,
		      "Per parent group: the latest whole-group result (NOT RUN "
		      "until it has run)",
		      cmd_summary, 1, 0),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(itest, &sub_itest, "Integrated test commands", NULL);

#if defined(ITEST_HOST_TEST)
/* --------------------------------------------------------- 主机回归钩子
 *
 * 只在主机回归构建（-DITEST_HOST_TEST=1）里存在。对外的仍然是上面那个
 * static 命令处理函数本身：路由结论（本核跑 / 转发对核 / NOT AVAILABLE /
 * NOT ENABLED）只有一处实现，测试断言打在它上面，而不是打在副本上。
 */
int itest_shell_host_run(const char *name)
{
	char *argv[2];

	argv[0] = (char *)"run";
	argv[1] = (char *)name;
	return cmd_run(NULL, (name == NULL) ? 1u : 2u, argv);
}

/* 公共命令面本身：主机回归用它证明“只有三条命令、没有 diag”。 */
int itest_shell_host_cmd_count(void)
{
	int n = 0;

	while (sub_itest[n].name != NULL) {
		n++;
	}
	return n;
}

const char *itest_shell_host_cmd_name(int idx)
{
	if (idx < 0) {
		return NULL;
	}
	return sub_itest[idx].name;
}
#endif /* ITEST_HOST_TEST */
