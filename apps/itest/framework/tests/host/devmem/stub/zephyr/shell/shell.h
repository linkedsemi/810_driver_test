/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归用的 shell 替身（只给 tests/host/devmem）。
 *
 * 目的：让 zephyr/subsys/shell/modules/devmem_service.c **原封不动**地在
 * 主机上编译并跑它的命令处理函数，于是“两个十六进制字符被拼成一个字节、
 * 并且拼接缓冲真的以 NUL 结尾”这条断言打在固件真代码上，而不是打在
 * 一份抄过来的解析器上。
 *
 * 只做到“能编译 + 输出能被捕获”为止：
 *   - shell_print / shell_error / shell_fprintf / shell_hexdump_line 由
 *     devmem_parse_test.c 实现，输出进内存缓冲供断言；
 *   - 注册宏什么都不做，只保证 cmd_* 与子命令表都被引用，不会被
 *     -Wunused-function 当成死代码。
 */
#ifndef HOST_STUB_DEVMEM_SHELL_H_
#define HOST_STUB_DEVMEM_SHELL_H_

#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

struct shell {
	int unused;
};

/* 真实 Zephyr 的颜色枚举；devmem 只用到 SHELL_NORMAL。 */
enum shell_color {
	SHELL_NORMAL,
	SHELL_INFO,
	SHELL_WARNING,
	SHELL_ERROR,
};

/* 与 zephyr/shell/shell.h 一致：每行的字节数。 */
#define SHELL_HEXDUMP_BYTES_IN_LINE 16

typedef void (*shell_bypass_cb_t)(const struct shell *sh, uint8_t *recv, size_t len);

void shell_print(const struct shell *sh, const char *fmt, ...);
void shell_error(const struct shell *sh, const char *fmt, ...);
void shell_fprintf(const struct shell *sh, enum shell_color color, const char *fmt, ...);
void shell_hexdump_line(const struct shell *sh, uintptr_t addr, const uint8_t *data,
			size_t len);
void shell_set_bypass(const struct shell *sh, shell_bypass_cb_t cb);

struct shell_cmd_entry {
	const char *name;
	int (*handler)(const struct shell *sh, size_t argc, char **argv);
};

/* 条目**不带**尾逗号 —— 与真实 Zephyr 一致，逗号由调用处给出。 */
#define SHELL_CMD_ARG(name, subcmd, help, handler, mandatory, optional) \
	{ #name, handler }

#define SHELL_STATIC_SUBCMD_SET_CREATE(set_name, ...)                          \
	static const struct shell_cmd_entry set_name[] = { __VA_ARGS__ }

#define SHELL_SUBCMD_SET_END { NULL, NULL }

#define SHELL_CMD_ARG_REGISTER(name, subcmd, help, handler, mandatory, optional) \
	static const void *const shell_registered_##name[]                       \
		__attribute__((unused)) = { (subcmd), (handler) }

#endif /* HOST_STUB_DEVMEM_SHELL_H_ */
