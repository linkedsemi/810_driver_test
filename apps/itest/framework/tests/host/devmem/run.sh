#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
#
# 主机回归：devmem 的解析/读写（任务 87，安全项按任务 201 恢复）。
#
# 编译的是仓库里那份真源码 zephyr/subsys/shell/modules/devmem_service.c，
# 头文件用本目录 stub/（shell 输出进内存缓冲、sys_read*/sys_write* 落到
# 受控 RAM），所以下面几条不是注释里的说法，而是主机上真跑出来的：
#   - `devmem <addr> [width] [value]` 的 8/16/32 读写与非法 width；
#   - `devmem dump` 的间接读；
#   - `devmem load` 两个十六进制字符拼一个字节（功能回归）；
#   - “解析缓冲必须有终止符位置、且实际终止”的安全要求：纯净 Zephyr 的
#     chunk 是 char[2]、无 NUL，strtoul() 会读过边界 —— 无法满足要求，
#     测试以 XFAIL / KNOWN-DEFECT 报出，不报安全通过；如果以后有人把缓冲
#     改成有位置却不写 NUL，那是新缺陷，会硬失败（rc=1）；
#   - ctrl-x ctrl-q 之后的 -e / 大端字序翻转。
#
# 固件侧对应四行：四个 itest prj.conf 的 CONFIG_DEVMEM_SHELL=n
# （tests/host/run.sh 里连同“包 conf 不得重开”一起守）。
#
# 退出码：0=全 PASS；2=功能 PASS 但安全项 XFAIL（已知上游缺陷，不是 PASS）；
#         1=非预期失败（不得被 XFAIL 掩盖）。
set -e

here=$(cd "$(dirname "$0")" && pwd)
out=${OUT_DIR:-$here/build}
cc=${CC:-cc}

# 真源码在仓库根的 zephyr/ 里。从本目录往上找，找不到就要求显式给
# ZEPHYR_BASE —— 不猜相对层数。
src=${ZEPHYR_BASE:+$ZEPHYR_BASE/subsys/shell/modules/devmem_service.c}
if [ -z "$src" ]; then
	d=$here
	while [ "$d" != "/" ]; do
		if [ -f "$d/zephyr/subsys/shell/modules/devmem_service.c" ]; then
			src=$d/zephyr/subsys/shell/modules/devmem_service.c
			break
		fi
		d=$(dirname "$d")
	done
fi

if [ ! -f "$src" ]; then
	echo "FAIL: cannot find zephyr/subsys/shell/modules/devmem_service.c (set ZEPHYR_BASE)" >&2
	exit 1
fi

mkdir -p "$out"

# 顺序要紧：本目录 stub 在前（提供 sys/util.h、sys/byteorder.h 与
# shell 替身），共享 stub 在后（提供 zephyr/device.h）。
inc="-I$here/stub -I$here/../stub -I$here -I$(dirname "$src")"
# CONFIG_NATIVE_LIBC：让 devmem_service.c 走 <unistd.h> 的 getopt（cmd_dump）。
# -D_DEFAULT_SOURCE + -std=c11：_POSIX_C_SOURCE 之外还要 optind/optarg 可见。
# -Wno-sign-compare：上游 devmem_service.c 里 size_t/mem_addr_t 与 -1、
# int 与 size_t 的比较本来就存在，固件构建不报，这里也不替上游改代码。
cflags="-std=c11 -D_DEFAULT_SOURCE -DCONFIG_NATIVE_LIBC -O1 -g \
-Wall -Wextra -Werror -Wno-sign-compare -Wno-unused-parameter $inc"

if [ -n "${HOST_VERBOSE:-}" ]; then
	set -x
fi

# devmem_parse_test.c 自己 #include 那份 .c（为了够到 static 的 cmd_* / chunk），
# 所以只有一次编译。
$cc $cflags "$here/devmem_parse_test.c" -o "$out/devmem_parse_test"

rc=0
"$out/devmem_parse_test" || rc=$?

case $rc in
0)
	echo "RESULT devmem.run=PASS"
	;;
2)
	echo "KNOWN-DEFECT devmem: safety item NOT-PASS (XFAIL), functional regression PASS"
	;;
*)
	echo "FAIL devmem: unexpected failure (rc=$rc)" >&2
	;;
esac

exit $rc
