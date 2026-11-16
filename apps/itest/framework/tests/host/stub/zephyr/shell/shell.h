/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的最小 shell 替身。
 *
 * 目的：让 core/itest_shell.c **原封不动**地在主机上编译，于是
 * “`itest run <name>` 这个路由到底是本核跑、转发对核、还是只输出一条
 * NOT AVAILABLE / NOT ENABLED”这条断言打在固件真代码上。
 *
 * 只做到“能编译、注册表能形成”为止：
 *   - 子命令集合展开成一个静态数组，cmd_* 函数因此都被引用（不会被
 *     -Wunused-function 判成死代码）；
 *   - 注册宏什么都不做（主机上没有 shell 线程，也不需要它）。
 * 命令处理函数通过 itest_shell.c 末尾的 ITEST_HOST_TEST 薄包装暴露。
 */
#ifndef HOST_STUB_ZEPHYR_SHELL_SHELL_H_
#define HOST_STUB_ZEPHYR_SHELL_SHELL_H_

#include <stddef.h>

struct shell {
	int unused;
};

struct shell_cmd_entry {
	const char *name;
	int (*handler)(const struct shell *sh, size_t argc, char **argv);
};

/* 与真实 Zephyr 一致：条目**不带**尾逗号 —— 逗号由 SHELL_CMD_ARG(...) 调用
 * 后面的源码给出（itest_shell.c 就是这么写的）。若这里也加一个逗号，展开后
 * 就是两个连续逗号，整张子命令表都成了语法错误，而报错位置只指向
 * `cmd_list, 1, 0)` 这种调用行。 */
#define SHELL_CMD_ARG(name, subcmd, help, handler, mandatory, optional)       \
	{ #name, handler }

#define SHELL_STATIC_SUBCMD_SET_CREATE(set_name, ...)                          \
	static const struct shell_cmd_entry set_name[] = { __VA_ARGS__ }

#define SHELL_SUBCMD_SET_END { NULL, NULL }

#define SHELL_CMD_REGISTER(name, subcmd, help, handler)                        \
	static const void *const shell_registered_##name[]                        \
		__attribute__((unused)) = { (subcmd), (handler) }

#endif /* HOST_STUB_ZEPHYR_SHELL_SHELL_H_ */
