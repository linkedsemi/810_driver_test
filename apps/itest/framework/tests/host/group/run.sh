#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
#
# 主机回归：组运行器（选择器 / 逻辑清单 / 期待集 / 0-0 会话门 / deadline
# 与停组 / 超时锁存后的公共门禁）。
#
# 跑的是固件真代码：
#   core/itest_run.c            （每套 fixture 编一次，宏不同）
#   core/itest_logic.c          （每套 fixture 编一次：生成表来自 include 路径）
#   core/itest_casecap.c        （逐 case 增量的唯一实现，公共编一次）
#   core/itest_watchdog.c       （deadline 监督线程，真源码）
#   core/itest_gate.c           （测试执行许可闸门，真源码）
#   common/itest_res_agg.c      （判定层，真源码）
#   core/itest_shell.c          （只有 shell 目标编：-DITEST_HOST_TEST=1）
# 加上 tests/host/group/group_rt.c —— 只替内核面 / ztest 注册表 / 对核会话。
#
# 目标：
#   run_group_driver  driver_test 形状（34 条 I3C 双端映射 + 单端）
#   run_group_qspi    QSPI 形状（一个父组折四个套件 = 34 条真实用例）
#   run_group_anon    匿名形状（父组/套件/用例名与框架无关）
#   run_group_crypto  crypto_test 形状（同包折叠 + 显式 alone + 超时）
#   run_group_logic   纯逻辑层契约（六种类别，与任何协议无关）
#   run_group_shell   `itest run <name>` 的路由结论（NOT AVAILABLE / NOT
#                     ENABLED / 转发 / 本核跑）
#
# 四套 fixture 用 include 路径区分（同名的 itest_catalog.h）：一份权威
# catalog 同时供 list / run / summary 使用，运行时只有 group / case /
# endpoint mask 三级。分类（safe/peer/...）也从 case 行的 klass 列读，
# 框架里没有任何按名字猜分类的分支。
set -e

here=$(cd "$(dirname "$0")" && pwd)
itest=$(cd "$here/../../.." && pwd)
out=${OUT_DIR:-$here/build}
cc=${CC:-cc}

mkdir -p "$out"

inc="-I$here/../stub -I$here -I$itest/core -I$itest/common"
# 固件构建（Zephyr 默认选项）不把“未用形参”当错误；这里保留 -Wall/-Wextra
# 的其余全部检查，只对形参豁免（parse_inventory 的 name_len 就是这种）。
cflags="-std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -pthread $inc"

# 两侧共用的身份/协议宏（真实构建里来自生成的 itest_pair_identity.h）。
# 分类/归属/端点集合都不在这里 —— 它们是 catalog 的列。
#
# 拆成 ids + peer 两段：ids 是两核共用的身份，peer 只有主核有。
# 次核目标（run_secondary）用 ids，**不**定义 ITEST_HAS_PEER_CTRL，
# 与 cpu2 的真实编译条件一致。
ids="-DITEST_CORE_ID_STR=\"cpu1\" \
-DITEST_APP_ID_STR=\"itest_host\" \
-DITEST_IMAGE_ID=\"host_group_fixture\" \
-DITEST_ASSEMBLY_DIGEST=0x5a5a5a5au \
-DITEST_SELECTION_HASH=0x12345678u \
-DITEST_PAIR_ID_STR=\"host-pair\""
common="$ids -DITEST_HAS_PEER_CTRL=1"

# 每个 fixture 的唯一一份权威 catalog（生成器 itest_catalog.h 的同形）。
catalog="-DITEST_CATALOG_FILE=\"itest_catalog.h\""

if [ -n "${HOST_VERBOSE:-}" ]; then
	set -x
fi

# 与 fixture 无关的公共目标文件。
$cc $cflags -c "$itest/core/itest_gate.c" -o "$out/itest_gate.o"
$cc $cflags -c "$itest/core/itest_watchdog.c" -o "$out/itest_watchdog.o"
$cc $cflags -c "$itest/common/itest_res_agg.c" -o "$out/itest_res_agg.o"
$cc $cflags $common -c "$itest/core/itest_casecap.c" -o "$out/itest_casecap.o"
# 对核清单裁剪（case_active/group_active）是逻辑层的真实现；传输端由
# group_rt.c 的 itest_peer_request_inventory() 替身提供（永远返回未取到）。
$cc $cflags $common -c "$itest/core/itest_inventory.c" -o "$out/itest_inventory.o"
$cc $cflags $common -c "$here/group_rt.c" -o "$out/group_rt.o"

# build_one <fixture> <main.c> <binary>
#
# 每套 fixture 编三份 TU：itest_run.c、itest_logic.c、测试主程序。三者必须
# 用同一份 catalog（同一个 -I 路径），否则表与运行期算出的 case_id 会各说
# 各话。
build_one() {
	fixture=$1
	main=$2
	binary=$3
	defs="$common $catalog -I$here/fixtures/$fixture"

	$cc $cflags $defs -c "$itest/core/itest_run.c" \
		-o "$out/itest_run_$fixture.o"
	$cc $cflags $defs -c "$itest/core/itest_logic.c" \
		-o "$out/itest_logic_$fixture.o"
	$cc $cflags $defs -c "$here/$main.c" -o "$out/$main.o"
	$cc $cflags $defs "$out/itest_run_$fixture.o" \
		"$out/itest_logic_$fixture.o" "$out/itest_casecap.o" \
		"$out/itest_inventory.o" \
		"$out/itest_watchdog.o" "$out/itest_gate.o" \
		"$out/itest_res_agg.o" \
		"$out/group_rt.o" "$out/$main.o" \
		-o "$out/$binary"
}

# driver fixture：带 controller 的镜像，run all 必须含 34 条 I3C target。
#
# cpu1 的计划里没有派发清单：对核那 34 条只存在于 catalog 的 case 行里
# （flags 带 DISPATCH 位），路由与期待集必须靠这张表，不能靠本核宏。
build_one driver run_driver run_group_driver

# qspi fixture：一个父组装四个套件（id 8 / rw 10 / stg 10 / calib 6）。
# 父组分数按 34 条逻辑 case 计，套件只是执行端的分组方式；run all 只跑
# safe 的 spif，四个 manual 套件必须点名父组才启动。
build_one qspi run_qspi run_group_qspi

# anon fixture：父组 anvil / beacon、套件 s_one..s_four、用例 w1/w2。
# 名字与任何真实包/协议无关，结论却与 QSPI 那份一致：分类来自 klass 列、
# 分数按逻辑 case 计、选择面只认 selection_id。
build_one anon run_anon run_group_anon

# crypto fixture：对核零用例的镜像（合法的 0/0），同包多套件归到一条 group，
# manual 只在点名时跑，slow 包用来注入“卡住”。
build_one crypto run_crypto run_group_crypto

# 纯逻辑层：只链 itest_logic.c + 判定层 + 运行时替身。它不需要对核会话 ——
# 断言打的是“一条 group 如何由 catalog 与逐 case 结果合成”。
$cc $cflags $common $catalog -I"$here/fixtures/logic" \
	-c "$itest/core/itest_logic.c" -o "$out/itest_logic_logic.o"
$cc $cflags $common $catalog -I"$here/fixtures/logic" \
	-c "$here/run_logic.c" -o "$out/run_logic.o"
$cc $cflags $common "$out/itest_logic_logic.o" "$out/itest_inventory.o" \
	"$out/itest_res_agg.o" \
	"$out/group_rt.o" "$out/run_logic.o" -o "$out/run_group_logic"

# Shell 路由：itest_shell.c 原封不动地编进来（薄包装见文件末尾的
# ITEST_HOST_TEST 段），配上 driver 那份真实形状的 catalog。
$cc $cflags $common $catalog -DITEST_HOST_TEST=1 \
	-I"$here/fixtures/driver" -c "$itest/core/itest_shell.c" \
	-o "$out/itest_shell_driver.o"
$cc $cflags $common $catalog -I"$here/fixtures/driver" \
	-c "$here/run_shell.c" -o "$out/run_shell.o"
$cc $cflags $common $catalog "$out/itest_run_driver.o" \
	"$out/itest_logic_driver.o" "$out/itest_casecap.o" \
	"$out/itest_inventory.o" \
	"$out/itest_watchdog.o" "$out/itest_gate.o" "$out/itest_res_agg.o" \
	"$out/group_rt.o" \
	"$out/itest_shell_driver.o" "$out/run_shell.o" \
	-o "$out/run_group_shell"

# 次核形状：cpu2 的编译条件（ITEST_PEER_SECONDARY=1，没有
# ITEST_HAS_PEER_CTRL），跑同一份 driver catalog。
# 断言的是“本核日志只在本地输出、不开对核会话”这条分工。
$cc $cflags $ids $catalog -DITEST_PEER_SECONDARY=1 \
	-I"$here/fixtures/driver" -c "$itest/core/itest_run.c" \
	-o "$out/itest_run_secondary.o"
# 次核上 itest_logic.c 的判定/打印整体是空实现（快照只由交付核持有），
# CPU1 专用状态已在源文件里按 ITEST_PEER_SECONDARY 裁掉；这里与固件构建
# 用同一条边界，不再对未使用告警做任何放行。
$cc $cflags $ids $catalog -DITEST_PEER_SECONDARY=1 \
	-I"$here/fixtures/driver" \
	-c "$itest/core/itest_logic.c" -o "$out/itest_logic_secondary.o"
$cc $cflags $ids $catalog -DITEST_PEER_SECONDARY=1 \
	-I"$here/fixtures/driver" -c "$here/run_secondary.c" \
	-o "$out/run_secondary.o"
$cc $cflags $ids $catalog "$out/itest_run_secondary.o" \
	"$out/itest_logic_secondary.o" "$out/itest_casecap.o" \
	"$out/itest_watchdog.o" "$out/itest_gate.o" "$out/itest_res_agg.o" \
	"$out/group_rt.o" "$out/run_secondary.o" \
	-o "$out/run_group_secondary"

echo
"$out/run_group_driver"
echo
"$out/run_group_qspi"
echo
"$out/run_group_anon"
echo
"$out/run_group_crypto"
echo
"$out/run_group_logic"
echo
"$out/run_group_shell"
echo
"$out/run_group_secondary"
