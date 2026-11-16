#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
#
# 主机回归：日志队列满载时的“丢谁”（任务 81）。
#
# 本套件编译的是**仓库里那份真源码** zephyr/lib/os/mpsc_pbuf.c，头文件用
# stub/zephyr/sys/mpsc_pbuf.h + mpsc_packet.h（字段布局逐条照抄真头）。于是
# “非覆盖模式丢当前 / 覆盖模式吃最旧 / K_FOREVER 等空间”这几条结论不是注释
# 里的说法，而是主机上真跑出来的。
#
# 对应固件里的三行配置：
#   CONFIG_LOG_MODE_OVERFLOW=n                    -> 用例 A/B/C
#   CONFIG_LOG_BLOCK_IN_THREAD=y + TIMEOUT_MS=-1   -> 用例 C
#   （反例）LOG_MODE_OVERFLOW=y                    -> 用例 D
set -e

here=$(cd "$(dirname "$0")" && pwd)
out=${OUT_DIR:-$here/build}
cc=${CC:-cc}

# 被编译的真源码在仓库根的 zephyr/ 里。从本目录往上找，找不到就要求显式给
# ZEPHYR_BASE —— 不猜相对层数，免得目录再挪一层就默默编译不到东西。
src=${ZEPHYR_BASE:+$ZEPHYR_BASE/lib/os/mpsc_pbuf.c}
if [ -z "$src" ]; then
	d=$here
	while [ "$d" != "/" ]; do
		if [ -f "$d/zephyr/lib/os/mpsc_pbuf.c" ]; then
			src=$d/zephyr/lib/os/mpsc_pbuf.c
			break
		fi
		d=$(dirname "$d")
	done
fi

if [ ! -f "$src" ]; then
	echo "FAIL: cannot find zephyr/lib/os/mpsc_pbuf.c (set ZEPHYR_BASE)" >&2
	exit 1
fi

mkdir -p "$out"

inc="-I$here/../stub -I$here"
# -Wno-unused-parameter / -Wno-unused-function：上游源码在 host 上会留几个
# “这个配置组合用不到”的函数，固件构建不报，这里也不替上游改代码。
# -D_DEFAULT_SOURCE：-std=c11 下 nanosleep/clock_gettime 默认不可见。
cflags="-std=c11 -D_DEFAULT_SOURCE -O1 -g -Wall -Wextra -Werror \
-Wno-unused-parameter -Wno-unused-function -pthread $inc"

if [ -n "${HOST_VERBOSE:-}" ]; then
	set -x
fi

$cc $cflags -c "$src" -o "$out/mpsc_pbuf.o"
$cc $cflags -c "$here/mpsc_full_test.c" -o "$out/mpsc_full_test.o"
$cc $cflags "$out/mpsc_pbuf.o" "$out/mpsc_full_test.o" -o "$out/mpsc_full_test"

"$out/mpsc_full_test"
