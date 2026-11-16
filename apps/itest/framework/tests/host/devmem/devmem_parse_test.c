/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 主机回归：devmem 的解析与读写只打在“受控 RAM”上（任务 87）。
 *
 * 被编译的是仓库里那份真源码
 *   zephyr/subsys/shell/modules/devmem_service.c
 * 它通过 #include 直接进本 TU：这样 cmd_devmem / cmd_dump / cmd_load 与
 * bypass_cb 这些 static 函数能被调用，拼接缓冲 chunk 也能被直接检查 ——
 * 不需要为了测试往生产文件里加 host 钩子。
 *
 * 受控 RAM 的做法：stub 的 sys_read* / sys_write* 全部落到本文件的 ram[]，
 * 只有落在 [ram_base, ram_base + RAM_SIZE) 的访问才真的读写，其余返回
 * 哨兵值。于是 `devmem <addr>` 与 `devmem load <addr>` 走的都是固件真路径，
 * 却一根真实物理地址都没碰。
 *
 * 钉住的行为：
 *   1. devmem 读/写：width 8/16/32、非法 width 报 -EINVAL；
 *   2. devmem dump：间接读路径（受控 RAM 上的 hexdump 行数/字节数）；
 *   3. devmem load 的解析缓冲安全性（任务 201 恢复）：拼接缓冲必须有位置放
 *      终止符（2 个十六进制字符 + 1 个 NUL），且填满两个字符后缓冲内真的出现
 *      '\0'，strtoul() 才能在界内停下。
 *      纯净 Zephyr 的 zephyr/subsys/shell/modules/devmem_service.c 仍是
 *      `static char chunk[2];`：既没有终止符的位置、也没有实际终止 ——
 *      strtoul() 会读过数组边界。这是上游缺陷，测试侧用 XFAIL /
 *      KNOWN-DEFECT 记录，绝不报告成安全通过；同时也不把“只有 2 字节”当成
 *      正确要求：谁把缓冲改成有终止符位置却没写 NUL，会在这里硬失败。
 *   4. devmem load 解析：两个十六进制字符拼成一个字节（功能回归）；
 *   5. devmem load 收尾：ctrl-x ctrl-q 之后按 -e / 默认大端做字序翻转，
 *      并解除 bypass。
 *
 * 结果行（机器可读，供 tests/host/run.sh 汇总）：
 *   RESULT devmem.safety.chunk-nul-terminator=PASS|FAIL|NOT-PASS (XFAIL: ...)
 *   RESULT devmem.functional=PASS|FAIL
 *   RESULT devmem.suite=PASS|FAIL|NOT-PASS (functional PASS, ... known defect(s))
 * 退出码：0=全 PASS；2=功能 PASS 但有已知缺陷（安全项未达成）；
 *         1=出现非预期失败（不得被 XFAIL 掩盖）。
 */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "devmem_service.c"

#define RAM_SIZE 256

/* 4 字节对齐：cmd_load 收尾时把同一地址当 uint32_t * 用（*data 翻转字序）。 */
_Alignas(4) static uint8_t ram[RAM_SIZE];
static uintptr_t ram_base;
static char ram_addr[32];

static char out[512];
static size_t out_len;

static shell_bypass_cb_t installed_bypass;
static int hexdump_calls;
static size_t hexdump_bytes;
static int failures;
static int known_defects;

#define CHECK(cond)                                                                \
	do {                                                                       \
		if (!(cond)) {                                                     \
			failures++;                                                \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,     \
				#cond);                                            \
		}                                                                  \
	} while (0)

/* ------------------------------------------------------------ 受控 RAM */

static bool ram_within(uintptr_t addr, size_t len)
{
	if (addr < ram_base || len > RAM_SIZE) {
		return false;
	}

	return (addr - ram_base) <= (RAM_SIZE - len);
}

uint8_t host_devmem_ram_read8(uintptr_t addr)
{
	return ram_within(addr, 1) ? ram[addr - ram_base] : 0xa5U;
}

uint16_t host_devmem_ram_read16(uintptr_t addr)
{
	uint16_t value = 0;

	if (ram_within(addr, 2)) {
		size_t off = (size_t)(addr - ram_base);

		value = (uint16_t)ram[off];
		value |= (uint16_t)((uint16_t)ram[off + 1] << 8);
	}

	return value;
}

uint32_t host_devmem_ram_read32(uintptr_t addr)
{
	uint32_t value = 0;

	if (ram_within(addr, 4)) {
		size_t off = (size_t)(addr - ram_base);

		for (int i = 3; i >= 0; i--) {
			value = (value << 8) | (uint32_t)ram[off + i];
		}
	}

	return value;
}

void host_devmem_ram_write8(uint8_t value, uintptr_t addr)
{
	if (ram_within(addr, 1)) {
		ram[addr - ram_base] = value;
	}
}

void host_devmem_ram_write16(uint16_t value, uintptr_t addr)
{
	if (ram_within(addr, 2)) {
		size_t off = (size_t)(addr - ram_base);

		ram[off] = (uint8_t)value;
		ram[off + 1] = (uint8_t)(value >> 8);
	}
}

void host_devmem_ram_write32(uint32_t value, uintptr_t addr)
{
	if (ram_within(addr, 4)) {
		size_t off = (size_t)(addr - ram_base);

		for (int i = 0; i < 4; i++) {
			ram[off + i] = (uint8_t)(value >> (8 * i));
		}
	}
}

/* --------------------------------------------------------- shell 替身 */

static void out_append(const char *fmt, va_list ap)
{
	int n;

	if (out_len >= sizeof(out) - 1) {
		return;
	}

	n = vsnprintf(out + out_len, sizeof(out) - out_len, fmt, ap);
	if (n > 0) {
		out_len += (size_t)n;
		if (out_len >= sizeof(out)) {
			out_len = sizeof(out) - 1;
		}
	}
}

void shell_fprintf(const struct shell *sh, enum shell_color color, const char *fmt, ...)
{
	va_list ap;

	(void)sh;
	(void)color;
	va_start(ap, fmt);
	out_append(fmt, ap);
	va_end(ap);
}

void shell_print(const struct shell *sh, const char *fmt, ...)
{
	va_list ap;

	(void)sh;
	va_start(ap, fmt);
	out_append(fmt, ap);
	va_end(ap);
}

void shell_error(const struct shell *sh, const char *fmt, ...)
{
	va_list ap;

	(void)sh;
	va_start(ap, fmt);
	out_append(fmt, ap);
	va_end(ap);
}

void shell_hexdump_line(const struct shell *sh, uintptr_t addr, const uint8_t *data,
			size_t len)
{
	(void)sh;
	(void)addr;
	(void)data;

	hexdump_calls++;
	hexdump_bytes += len;
}

void shell_set_bypass(const struct shell *sh, shell_bypass_cb_t cb)
{
	(void)sh;
	installed_bypass = cb;
}

/* ------------------------------------------------------------- helpers */

static void ram_reset(void)
{
	memset(ram, 0, sizeof(ram));
}

static void out_reset(void)
{
	out_len = 0;
	out[0] = '\0';
}

static void load_begin(const char *addr_arg)
{
	char *argv[] = {"load", (char *)addr_arg};

	out_reset();
	CHECK(cmd_load(NULL, 2, argv) == 0);
	CHECK(bytes == ram);
	CHECK(data == (uint32_t *)ram);
	CHECK(sum == 0);
	CHECK(chunk_element == 0);
	CHECK(installed_bypass == bypass_cb);
}

/* bypass_cb 只看 recv[0]，所以一个字符一帧正好是它的真实输入形态。 */
static void feed(const char *hex)
{
	for (const char *p = hex; *p != '\0'; p++) {
		uint8_t ch = (uint8_t)*p;

		bypass_cb(NULL, &ch, 1);
	}
}

static void feed_escape(void)
{
	uint8_t can = (uint8_t)CHAR_CAN;
	uint8_t dc1 = (uint8_t)CHAR_DC1;

	bypass_cb(NULL, &can, 1);
	bypass_cb(NULL, &dc1, 1);
}

/* ------------------------------------------------ devmem <addr> 读写 */

static void test_devmem_rw(void)
{
	char *w32[] = {"devmem", ram_addr, "32", "deadbeef"};
	char *r32[] = {"devmem", ram_addr};
	char *w16[] = {"devmem", ram_addr, "16", "1234"};
	char *r16[] = {"devmem", ram_addr, "16"};
	char *w8[] = {"devmem", ram_addr, "8", "5a"};
	char *r8[] = {"devmem", ram_addr, "8"};
	char *bad[] = {"devmem", ram_addr, "24"};

	ram_reset();
	CHECK(cmd_devmem(NULL, 4, w32) == 0);
	CHECK(ram[0] == 0xef && ram[1] == 0xbe && ram[2] == 0xad && ram[3] == 0xde);
	CHECK(strstr(out, "Using data width 32") != NULL);
	CHECK(strstr(out, "Writing value 0xdeadbeef") != NULL);

	out_reset();
	CHECK(cmd_devmem(NULL, 2, r32) == 0);
	CHECK(strstr(out, "Read value 0xdeadbeef") != NULL);

	CHECK(cmd_devmem(NULL, 4, w16) == 0);
	CHECK(ram[0] == 0x34 && ram[1] == 0x12);

	out_reset();
	CHECK(cmd_devmem(NULL, 3, r16) == 0);
	CHECK(strstr(out, "Read value 0x1234") != NULL);

	CHECK(cmd_devmem(NULL, 4, w8) == 0);
	CHECK(ram[0] == 0x5a);

	out_reset();
	CHECK(cmd_devmem(NULL, 3, r8) == 0);
	CHECK(strstr(out, "Read value 0x5a") != NULL);

	out_reset();
	CHECK(cmd_devmem(NULL, 3, bad) == -EINVAL);
	CHECK(strstr(out, "Incorrect data width") != NULL);
}

/* ---------------------------------------------------- devmem dump 读 */

static void test_devmem_dump(void)
{
	char *d8[] = {"dump", "-a", ram_addr, "-s", "4", "-w", "8"};
	char *d32[] = {"dump", "-a", ram_addr, "-s", "8", "-w", "32"};
	char *bad_width[] = {"dump", "-a", ram_addr, "-s", "4", "-w", "24"};
	char *no_addr[] = {"dump", "-s", "4"};

	ram_reset();
	hexdump_calls = 0;
	hexdump_bytes = 0;
	out_reset();
	CHECK(cmd_dump(NULL, 7, d8) == 0);
	CHECK(hexdump_calls == 1);
	CHECK(hexdump_bytes == 4);

	hexdump_calls = 0;
	hexdump_bytes = 0;
	CHECK(cmd_dump(NULL, 7, d32) == 0);
	CHECK(hexdump_calls == 1);
	CHECK(hexdump_bytes == 8);

	out_reset();
	CHECK(cmd_dump(NULL, 7, bad_width) == -EINVAL);
	CHECK(strstr(out, "Incorrect data width") != NULL);

	out_reset();
	CHECK(cmd_dump(NULL, 3, no_addr) == -EINVAL);
	CHECK(strstr(out, "'-a <address>' is mandatory") != NULL);
}

/* ------------------------------------- devmem load 解析缓冲安全性 */

/*
 * 安全要求（任务 201）：两个十六进制字符 + 一个终止符。
 * 这跟“上游现在恰好是 char[2]”是两件事：char[2] 是缺陷事实，不是要求。
 */
#define CHUNK_HEX_CHARS 2
#define CHUNK_MIN_BYTES (CHUNK_HEX_CHARS + 1)

static bool chunk_has_terminator_space(void)
{
	return sizeof(chunk) >= CHUNK_MIN_BYTES;
}

static bool chunk_is_terminated(void)
{
	if (!chunk_has_terminator_space()) {
		/* 连放终止符的位置都没有，读 chunk[2] 本身就是越界。 */
		return false;
	}

	/* 搜索范围限定在数组内，不构成越界读。 */
	if (memchr(chunk, '\0', sizeof(chunk)) == NULL) {
		return false;
	}

	return chunk[CHUNK_HEX_CHARS] == '\0';
}

static void test_devmem_chunk_safety(void)
{
	ram_reset();
	load_begin(ram_addr);

	/* 两对字符：每填满两个十六进制字符就是一次真实的 strtoul() 调用。 */
	feed("0f");
	CHECK(sum == 1);
	CHECK(chunk_element == 0);
	feed("3c");
	CHECK(sum == 2);
	CHECK(chunk[0] == '3' && chunk[1] == 'c');
	CHECK(chunk_element == 0);

	feed_escape();
	CHECK(installed_bypass == NULL);

	if (!chunk_has_terminator_space()) {
		known_defects++;
		printf("RESULT devmem.safety.chunk-nul-terminator=NOT-PASS"
		       " (XFAIL: upstream-devmem-chunk-has-no-terminator-space)\n");
		printf("XFAIL devmem.safety.chunk-nul-terminator"
		       " code=upstream-devmem-chunk-has-no-terminator-space"
		       " detail=\"zephyr devmem_service.c keeps `static char chunk[2]`;"
		       " strtoul(chunk, NULL, 16) reads past the array because no byte"
		       " is reserved for a NUL terminator\"\n");
		return;
	}

	if (!chunk_is_terminated()) {
		/* 有位置却没写终止符：这是必须拦住的新缺陷，不是已知缺陷。 */
		printf("RESULT devmem.safety.chunk-nul-terminator=FAIL"
		       " (buffer has room for a terminator but is not NUL-terminated)\n");
		CHECK(chunk_is_terminated());
		return;
	}

	printf("RESULT devmem.safety.chunk-nul-terminator=PASS"
	       " (buffer=%zu bytes, NUL at index %d)\n",
	       sizeof(chunk), CHUNK_HEX_CHARS);
}

/* ------------------------------------------------ devmem load 解析 */

static void test_devmem_load_parse(void)
{
	uintptr_t base = ram_base;

	/*
	 * 缓冲安全性由 test_devmem_chunk_safety() 单独判定（PASS / XFAIL / FAIL）。
	 * 这里只做解析功能回归，不再用 sizeof(chunk) == 2 钉上游形状。
	 */

	ram_reset();
	load_begin(ram_addr);
	feed("1a");
	CHECK(sum == 1);
	CHECK(ram[0] == 0x1a);
	CHECK(chunk_element == 0);
	CHECK(chunk[0] == '1' && chunk[1] == 'a');

	feed("2B");
	CHECK(sum == 2);
	CHECK(ram[1] == 0x2b);

	/* 非十六进制字符不进 chunk，也不会打乱计数。 */
	feed("zz");
	CHECK(sum == 2);
	CHECK(chunk_element == 0);

	/* 'g' 不在 is_ascii() 的 0-9/a-f/A-F 里，按原样丢弃。 */
	feed("c");
	CHECK(chunk_element == 1);
	feed("g");
	CHECK(chunk_element == 1);
	feed("d");
	CHECK(sum == 3);
	CHECK(ram[2] == 0xcd);

	/* ctrl-x ctrl-q：收尾、打印计数、解除 bypass。sum=3 → BSWAP_24。 */
	feed_escape();
	CHECK(installed_bypass == NULL);
	CHECK(strstr(out, "Number of bytes read: 3") != NULL);
	CHECK(ram[0] == 0xcd && ram[1] == 0x2b && ram[2] == 0x1a);

	/* -e：保持字符流原序，不做任何字序翻转。 */
	ram_reset();
	{
		char *argv_e[] = {"load", "-e", ram_addr};

		out_reset();
		CHECK(cmd_load(NULL, 3, argv_e) == 0);
	}
	CHECK(littleendian);
	CHECK(bytes == ram);
	feed("12345678");
	CHECK(sum == 4);
	CHECK(ram[0] == 0x12 && ram[1] == 0x34 && ram[2] == 0x56 && ram[3] == 0x78);
	feed_escape();
	CHECK(installed_bypass == NULL);
	CHECK(ram[0] == 0x12 && ram[1] == 0x34 && ram[2] == 0x56 && ram[3] == 0x78);

	/* 默认（非 -e）：sum=4 → BSWAP_32，整字翻转。 */
	ram_reset();
	load_begin(ram_addr);
	CHECK(!littleendian);
	feed("12345678");
	CHECK(sum == 4);
	feed_escape();
	CHECK(ram[0] == 0x78 && ram[1] == 0x56 && ram[2] == 0x34 && ram[3] == 0x12);

	CHECK((uintptr_t)bytes == base + 4);
	CHECK(data == (uint32_t *)ram);
}

int main(void)
{
	ram_base = (uintptr_t)ram;
	snprintf(ram_addr, sizeof(ram_addr), "0x%lx", (unsigned long)ram_base);

	test_devmem_rw();
	test_devmem_dump();
	test_devmem_chunk_safety();
	test_devmem_load_parse();

	if (failures != 0) {
		printf("RESULT devmem.functional=FAIL\n");
		printf("RESULT devmem.suite=FAIL (unexpected failure)\n");
		fprintf(stderr, "devmem regression: %d unexpected check(s) failed\n",
			failures);
		return 1;
	}

	printf("RESULT devmem.functional=PASS\n");

	if (known_defects != 0) {
		printf("RESULT devmem.suite=NOT-PASS (functional PASS, %d known"
		       " defect(s): safety item not met)\n", known_defects);
		return 2;
	}

	printf("RESULT devmem.suite=PASS\n");
	return 0;
}
