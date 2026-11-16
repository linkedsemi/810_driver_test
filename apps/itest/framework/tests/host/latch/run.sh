#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
#
# 主机回归：超时锁存之后的**远端绕过**（任务 29）。
#
# 这里与 tests/host/group 是两套互补的 fixture，各跑真代码：
#   group/  真 itest_run.c + 真 watchdog + 真 agg
#           -> 本地组 / run all / 单组 的门禁（对核面是桩，只能数“开了几次
#              会话”，数不到“帧有没有出门”）；
#   latch/  真 itest_peer.c + 真 itest_rsync.c + 真 itest_gate.c +
#           真 itest_watchdog.c，对核那端是 mbox 替身
#           -> CPU2-only 转发、通用 CTRL_START、低层 START_GROUP 三条**不走
#              itest_run_group()** 的路径，判据是“通道计数动不动”。
#
# 不能把这两套并成一个二进制：group_rt.c 已经把 itest_peer_* / itest_rsync_*
# 整体替换成桩，真实现链不进来。
set -e

here=$(cd "$(dirname "$0")" && pwd)
itest=$(cd "$here/../../.." && pwd)
out=${OUT_DIR:-$here/build}
cc=${CC:-cc}

mkdir -p "$out"

inc="-I$here/../stub -I$here -I$itest/core -I$itest/common -I$itest/port"
# 固件构建（Zephyr 默认选项）不把“未用形参”当错误；其余 -Wall/-Wextra 全保留。
# -Wno-comment：port.h 的注释里写了 `core/*.c`，gcc 会把它当“注释里嵌套 /*”，
# 而固件构建不报这条——不为测试调参去改生产头文件。
# -D_DEFAULT_SOURCE：-std=c11 下 MAP_ANONYMOUS 默认不可见（latch_rt.c 要用）。
cflags="-std=c11 -D_DEFAULT_SOURCE -O1 -g -Wall -Wextra -Werror \
-Wno-unused-parameter -Wno-comment -pthread $inc"

if [ -n "${HOST_VERBOSE:-}" ]; then
	set -x
fi

for src in core/itest_gate.c core/itest_watchdog.c core/itest_peer.c \
	   core/itest_rsync.c common/itest_res_agg.c; do
	obj=$(basename "$src" .c)
	$cc $cflags -c "$itest/$src" -o "$out/$obj.o"
done
$cc $cflags -c "$here/latch_rt.c" -o "$out/latch_rt.o"
$cc $cflags -c "$here/run_latch.c" -o "$out/run_latch.o"

$cc $cflags "$out/itest_gate.o" "$out/itest_watchdog.o" \
	"$out/itest_peer.o" "$out/itest_rsync.o" \
	"$out/itest_res_agg.o" "$out/latch_rt.o" "$out/run_latch.o" \
	-o "$out/run_latch"

"$out/run_latch"
