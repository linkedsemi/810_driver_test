#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
#
# 主机回归：结果回传状态机（FINISH / BEGIN + DATA* + END）。
#
# 跑的是固件真代码。core/itest_rsync.c 里主控(cpu1)与应答(cpu2)两半用
# ITEST_PEER_SECONDARY 分开，编译时会各编一次：
#
#   次核 TU: -DITEST_PEER_SECONDARY=1        （生成 itest_res_q / handle_*）
#   主核 TU: 把主控的那几个外部符号改成 host_primary_*，并把它自己的
#            接收队列改名成 host_primary_res_q —— 这样两份真代码能链到
#            一起，副核工作线程与主控轮询线程各跑各的状态机。
#
# 两核之间没有任何替身协议：host_rt.c 的 itest_peer_res_send() 只是把帧
# 放进对端那根真实的 K_MSGQ，丢帧/迟到帧也在这层注入。
set -e

here=$(cd "$(dirname "$0")" && pwd)
itest=$(cd "$here/../.." && pwd)
out=${OUT_DIR:-$here/build}
cc=${CC:-cc}

mkdir -p "$out"

inc="-I$here/stub -I$here -I$itest/core -I$itest/common"
cflags="-std=c11 -O1 -g -Wall -Wextra -Werror -pthread $inc"

# 双核绑定身份（任务 99）：真实构建里 ITEST_PAIR_ID_HASH /
# ITEST_PEER_PAIR_ID_HASH / ITEST_ASSEMBLY_DIGEST 都是非零的，而
# core/itest_pair.h 的兜底会把它们全写成 0。没有这份 fixture 的话，
# “登记身份不符要被拒”在主机上退化成 0 == 0，那条契约根本不会被编译到。
# 三份 TU（主核半边 / 次核半边 / host 底座）必须用**同一个**身份文件，
# 否则两核的 HELLO 会各说各话。
ident="-DITEST_PAIR_IDENTITY_FILE=\"host_pair_identity.h\" -I$here/fixtures/identity"

# 日志只有一条路（任务 71/76）：框架 core/common 里不得再出现 RLOG 中继，
# 也不得出现第二套日志方案（deferred 排空器 / 屏障）。新代码想转发或攒日志
# 会在这里先停住。
if grep -rIl "rlog\|RLOG" "$itest/core" "$itest/common" >/dev/null 2>&1; then
	echo "FAIL: RLOG was removed on purpose; core/common must not mention it:" >&2
	grep -rIn "rlog\|RLOG" "$itest/core" "$itest/common" >&2
	exit 1
fi

# cpu1 测试固件的日志模型（任务 80）：单队列 + 单 owner。
#   LOG_MODE_DEFERRED=y     —— LOG_* 与 printk 进同一条 logging 队列（MPSC pbuf）；
#   LOG_PRINTK=y            —— printk 也走 logging，itest/ztest 行与驱动 LOG_* 行
#                              同队同序；
#   LOG_PROCESS_THREAD=y    —— 唯一的消费者（owner），配 TRIGGER_THRESHOLD=1 每条
#                             消息都唤醒它；常态队列是空的，只有它被 UART 拖住
#                             时才会堆起来；
#   SHELL_THREAD_PRIORITY=5 —— ZTEST_SHELL 默认把 shell 定到 0（比 owner 的 2 还高，
#                              prompt 会抢在队列尾巴前出去）；钉到 5 后 owner(2) 严格
#                              高于 prompt 写入者 ⇒ 命令返回时队列必为空，prompt 不插行；
#   LOG_BUFFER_SIZE=8192    —— 8KB 静态缓冲，是 248KB RAM 预算里固定的那一块；
#   LOG_BLOCK_IN_THREAD=y   —— 队列满时线程上下文无限等（-1 → K_FOREVER），
#   + TIMEOUT_MS=-1            itest/ztest/printk 报告必须等到空间并成功入队；
#   LOG_MODE_OVERFLOW=n     —— 非覆盖模式：ISR 满载只丢**当前新诊断**，
#                              drop_item_locked 直接返 false，旧报告一个字节不改；
#                              （超时也不会回退成覆盖：超时就是丢这一条）
#   UART 后端非 ASYNC、唯一  —— 不挂 shell 日志后端（那是第二级队列）。
# 注意：“丢什么”与“提示”都不保证：ISR 极端满载时丢的是尾部新诊断，已入队的
# 报告不会被动过；而 drop 提示来自 log core 的 dropped_cnt，受
# LOG_FAILURE_REPORT_PERIOD 节流且 last_failure_report 每轮无条件前推，密集
# 输出里可能不打印。权威判据是报告序列本身有没有缺行。
# 只要这几项还在，就不需要（也不允许）任何 flush/屏障代码；下面同时证明
# 那套代码已经不存在、也没有被调用，也没有被 immediate 方案顶替。
for prj in "$itest/../driver_test/cpu1/prj.conf" "$itest/../crypto_test/cpu1/prj.conf"; do
	for want in "CONFIG_LOG_MODE_DEFERRED=y" "CONFIG_LOG_PRINTK=y" \
		    "CONFIG_LOG_PROCESS_THREAD=y" \
		    "CONFIG_LOG_PROCESS_TRIGGER_THRESHOLD=1" \
		    "CONFIG_LOG_BUFFER_SIZE=8192" \
		    "CONFIG_LOG_BLOCK_IN_THREAD=y" \
		    "CONFIG_LOG_BLOCK_IN_THREAD_TIMEOUT_MS=-1" \
		    "CONFIG_LOG_MODE_OVERFLOW=n" \
		    "CONFIG_LOG_BACKEND_UART=y" \
		    "CONFIG_LOG_BACKEND_UART_AUTOSTART=y" \
		    "CONFIG_LOG_BACKEND_UART_ASYNC=n" \
		    "CONFIG_SHELL_LOG_BACKEND=n" \
		    "CONFIG_SHELL_THREAD_PRIORITY_OVERRIDE=y" \
		    "CONFIG_SHELL_THREAD_PRIORITY=5"; do
		if ! grep -qx "$want" "$prj"; then
			echo "FAIL: $prj must pin $want (single queue, single owner)" >&2
			exit 1
		fi
	done
	if grep -qx "CONFIG_LOG_MODE_IMMEDIATE=y" "$prj"; then
		echo "FAIL: $prj must not fall back to LOG_MODE_IMMEDIATE" >&2
		exit 1
	fi
	if grep -qx "CONFIG_LOG_PROCESS_THREAD=n" "$prj"; then
		echo "FAIL: $prj must keep the logging thread as the only owner" >&2
		exit 1
	fi
	# 覆盖模式会让 ISR 扔掉已入队的旧报告（可能在报告中间挖洞），必须关。
	if grep -qx "CONFIG_LOG_MODE_OVERFLOW=y" "$prj"; then
		echo "FAIL: $prj must keep LOG_MODE_OVERFLOW=n (never overwrite queued reports)" >&2
		exit 1
	fi
	# 有限超时就是“超时丢这一条”，权威报告不允许这种失败方式。
	if grep -qx "CONFIG_LOG_BLOCK_IN_THREAD_TIMEOUT_MS=[0-9]*" "$prj"; then
		echo "FAIL: $prj must block forever (-1) on a full log queue" >&2
		exit 1
	fi
	done

# 屏障/排空器必须整块消失：没有源文件，也没有调用点。
if [ -e "$itest/core/itest_logflush.c" ] || [ -e "$itest/core/itest_logflush.h" ]; then
	echo "FAIL: the deferred-log flush helper was removed on purpose" >&2
	exit 1
fi
if hits=$(grep -rIn "itest_log_flush\|itest_log_pump\|log_buffered_cnt\|z_impl_log_process" \
	"$itest/core" "$itest/common"); then
	echo "FAIL: the log barrier/drainer must not come back:" >&2
	printf '%s\n' "$hits" >&2
	exit 1
fi

# cpu2 仍是本核最小日志：本地 UART、无 shell 后端、无 RLOG 中继（不恢复 Shell）。
for prj in "$itest/../driver_test/cpu2/prj.conf" "$itest/../crypto_test/cpu2/prj.conf"; do
	if ! grep -qx "CONFIG_LOG_MODE_MINIMAL=y" "$prj"; then
		echo "FAIL: $prj must stay LOG_MODE_MINIMAL (local UART, no queue)" >&2
		exit 1
	fi
	if grep -q "CONFIG_SHELL_LOG_BACKEND=y\|RLOG" "$prj"; then
		echo "FAIL: $prj must not add a shell log backend or RLOG relay" >&2
		exit 1
	fi
done

# devmem 关闭（任务 87）：itest 镜像不开放物理内存读写命令。
# 四个 prj.conf 显式钉住 n；包的 conf/ 在 prj.conf **之后**叠加，所以包也
# 不许把 CONFIG_DEVMEM_SHELL 再打开。cpu1 保留 ZTEST_SHELL=y（ztest_shell.c 的
# 用例过滤 + main 不自动跑测试）；纯净 Zephyr 在这个开关下会连带注册原生
# `ztest run-all / run-testsuite / list-*` 命令，没有第二级开关可关——这是上游
# 行为，测试侧接受它，测试权威入口仍是 `itest ...`；cpu2 保持 ZTEST_SHELL=n
# （无 itest / ztest 命令）。
for prj in "$itest/../driver_test/cpu1/prj.conf" "$itest/../crypto_test/cpu1/prj.conf"; do
	if ! grep -qx "CONFIG_DEVMEM_SHELL=n" "$prj"; then
		echo "FAIL: $prj must pin CONFIG_DEVMEM_SHELL=n" >&2
		exit 1
	fi
	if grep -qx "CONFIG_DEVMEM_SHELL=y" "$prj"; then
		echo "FAIL: $prj must not expose devmem" >&2
		exit 1
	fi
	if ! grep -qx "CONFIG_ZTEST_SHELL=y" "$prj"; then
		echo "FAIL: $prj must keep the ZTEST_SHELL backend" >&2
		exit 1
	fi
done
for prj in "$itest/../driver_test/cpu2/prj.conf" "$itest/../crypto_test/cpu2/prj.conf"; do
	if ! grep -qx "CONFIG_DEVMEM_SHELL=n" "$prj"; then
		echo "FAIL: $prj must pin CONFIG_DEVMEM_SHELL=n" >&2
		exit 1
	fi
	if ! grep -qx "CONFIG_ZTEST_SHELL=n" "$prj"; then
		echo "FAIL: $prj must stay ZTEST_SHELL=n (no itest/ztest commands)" >&2
		exit 1
	fi
done

if hits=$(grep -rIn --include="*.conf" "^[[:space:]]*CONFIG_DEVMEM_SHELL=y" \
	"$itest/../driver_test/cpu1/src" "$itest/../driver_test/cpu2/src" \
	"$itest/../crypto_test/cpu1/src" "$itest/../crypto_test/cpu2/src"); then
	echo "FAIL: test packs must not re-enable DEVMEM_SHELL (conf/ is applied after prj.conf):" >&2
	printf '%s\n' "$hits" >&2
	exit 1
fi
# 自定义的 CONFIG_ZTEST_SHELL_COMMANDS 已随 Zephyr 回退消失（任务 198）。
# 纯净 Zephyr 里没有这个符号，任何 prj.conf / 包 conf 再写它就是往未定义符号
# 赋值；这里只做测试侧的静态检查，不碰 zephyr 本身。
if hits=$(grep -rIn --include="*.conf" "^[[:space:]]*CONFIG_ZTEST_SHELL_COMMANDS=" \
	"$itest/../driver_test" "$itest/../crypto_test"); then
	echo "FAIL: CONFIG_ZTEST_SHELL_COMMANDS does not exist in pure Zephyr; drop the assignment:" >&2
	printf '%s\n' "$hits" >&2
	exit 1
fi

# zephyr 保持纯净：只读检查它的 ztest Kconfig 里不再有那个自定义开关。
repo=$itest
while [ "$repo" != "/" ] && [ ! -f "$repo/zephyr/subsys/testsuite/ztest/Kconfig" ]; do
	repo=$(dirname "$repo")
done
kconf="$repo/zephyr/subsys/testsuite/ztest/Kconfig"
if [ ! -f "$kconf" ]; then
	echo "FAIL: cannot find zephyr/subsys/testsuite/ztest/Kconfig" >&2
	exit 1
fi
if grep -q "ZTEST_SHELL_COMMANDS" "$kconf"; then
	echo "FAIL: $kconf must stay pure upstream (no local ZTEST_SHELL_COMMANDS switch)" >&2
	exit 1
fi

# 主核半边的改名表：与 rsync_finish_host.c 里的 extern 声明一一对应。
rename=""
for sym in next_run_id hello start finish abort session_open; do
	rename="$rename -Ditest_rsync_$sym=host_primary_$sym"
done
rename="$rename -Ditest_res_q=host_primary_res_q"

if [ -n "${HOST_VERBOSE:-}" ]; then
	set -x
fi
# 次核半边从任务 89 起真的会读 catalog：START_GROUP 的线上只有父组 selector，
# 收到后要把它反查成本核的可执行单元（label / budget / 行数）。线上不能传名字，
# 所以这里用 group 套件那份权威 catalog（driver 形状）供两半边共用。
catdefs="-DITEST_CATALOG_FILE=\"itest_catalog.h\" -I$here/group/fixtures/driver"
$cc $cflags $ident $rename -c "$itest/core/itest_rsync.c" -o "$out/rsync_primary.o"
$cc $cflags $ident $catdefs -DITEST_PEER_SECONDARY=1 \
	-c "$itest/core/itest_rsync.c" -o "$out/rsync_secondary.o"
# 次核上的逻辑层是只读查询面（快照/判定/打印都是空实现），供 selector -> 父组
# 反查与行数统计；CPU1 专用状态已在源文件里按 ITEST_PEER_SECONDARY 裁掉，
# 这里不再放行任何未使用告警（与固件构建同一条边界）。
$cc $cflags $catdefs -DITEST_PEER_SECONDARY=1 \
	-c "$itest/core/itest_logic.c" -o "$out/itest_logic_secondary.o"
# 主核半边的 START_GROUP 现在要过公共门禁（itest_gate），所以它必须一起链。
# 这个 fixture 从不锁存：这里验的是“未锁存时远端路径照常”，锁存后的拒绝
# 在 tests/host/latch 与 tests/host/group 里验。
$cc $cflags -c "$itest/core/itest_gate.c" -o "$out/itest_gate.o"
$cc $cflags -c "$itest/common/itest_res_agg.c" -o "$out/itest_res_agg.o"
$cc $cflags $ident -c "$here/host_rt.c" -o "$out/host_rt.o"
$cc $cflags $ident -c "$here/rsync_finish_host.c" -o "$out/rsync_finish_host.o"
$cc $cflags "$out/rsync_primary.o" "$out/rsync_secondary.o" \
	"$out/itest_logic_secondary.o" \
	"$out/itest_gate.o" "$out/itest_res_agg.o" "$out/host_rt.o" \
	"$out/rsync_finish_host.o" -o "$out/rsync_finish_host"

# ---------------- 套件执行与汇总（任务 201）----------------
# 每个套件都跑完再判：devmem 的安全项在纯净 Zephyr 上只能是 XFAIL（rc=2），
# 不能因为 set -e 把后面的套件提前截断，也绝不能被当成 PASS；其余非零仍算
# 非预期失败，不被 XFAIL 掩盖。
summary="$out/host_summary.txt"
: > "$summary"

suite_pass=0
suite_known=0
suite_fail=0
suite_last_rc=0
# 先给一个“未跑/失败”值：万一 devmem 套件根本没走到，汇总也不会空着。
devmem_rc=1

record_suite()
{
	_name=$1
	_rc=$2
	suite_last_rc=$_rc
	case $_rc in
	0)
		_verdict=PASS
		suite_pass=$((suite_pass + 1))
		;;
	2)
		_verdict="NOT-PASS (known defect)"
		suite_known=$((suite_known + 1))
		;;
	*)
		_verdict="FAIL (rc=$_rc)"
		suite_fail=$((suite_fail + 1))
		;;
	esac
	printf 'RESULT suite.%s=%s\n' "$_name" "$_verdict"
	printf 'suite.%s=%s\n' "$_name" "$_verdict" >> "$summary"
}

run_suite()
{
	_name=$1
	shift
	_rc=0
	"$@" || _rc=$?
	record_suite "$_name" "$_rc"
	return 0
}

# 第一个套件：结果回传状态机（跑刚编好的二进制）。
echo
run_suite rsync_finish_host "$out/rsync_finish_host"

# 第二个套件：组运行器（选择器 / 期待集 / 合法 0-0 / deadline 与停组）。
# 它自己带 fixtures 与 run.sh。
echo
run_suite group "$here/group/run.sh"

# 第三个套件：超时锁存后的**远端绕过**（真 itest_peer.c / itest_rsync.c /
# itest_watchdog.c，对核那端是 mbox 替身，判据是通道计数）。
echo
run_suite latch "$here/latch/run.sh"

# 第四个套件：日志队列**满载时丢谁**（任务 81）。编译仓库里那份真
# zephyr/lib/os/mpsc_pbuf.c，把上面这些 prj.conf 依据的四条语义钉成主机行为：
# 非覆盖+ISR 只丢当前新诊断、有限超时不回退成覆盖、K_FOREVER 等到空间后成功
# 入队、覆盖模式会把最旧的已入队报告挖掉（反例）。
echo
run_suite mpsc "$here/mpsc/run.sh"

# 第五个套件：devmem 的解析与读写（任务 87，安全项任务 201 恢复）。编译
# 仓库里那份真的 zephyr/subsys/shell/modules/devmem_service.c，sys_read* /
# sys_write* 落到测试自己的受控 RAM：功能回归真跑；安全项要求“缓冲必须有
# 终止符位置且实际终止”，当前纯净 Zephyr 的 chunk[2] 做不到，套件以
# XFAIL / KNOWN-DEFECT（rc=2）报出 —— 不报安全通过，也不把 char[2] 当要求。
echo
run_suite devmem "$here/devmem/run.sh"
devmem_rc=$suite_last_rc

# 第六个套件：引导看门狗交接的时钟所有权（任务 185）。编译真的
# core/itest_boot_wdt.c + 真的 reg_iwdgv2_type.h，设备/时钟门控/驱动语义
# 用模型，把“停狗不摘设备时钟”“交接后 setup/feed/disable 仍落地”“重复交接
# 幂等”“无设备才走拆外设兜底”钉在主机上；同时静态检查四个 port 的关狗钩子。
echo
run_suite boot_wdt "$here/boot_wdt/run.sh"

# ---------------- 汇总：已知缺陷不得算 PASS ----------------
echo
echo "================ host regression summary ================"
cat "$summary"
case $devmem_rc in
0)
	echo "RESULT host.devmem_safety=PASS"
	;;
2)
	echo "RESULT host.devmem_safety=NOT-PASS (XFAIL/KNOWN-DEFECT: pure zephyr devmem_service.c chunk[2] has no room for a NUL terminator, so strtoul() reads past it; this is not a PASS)"
	;;
*)
	echo "RESULT host.devmem_safety=UNKNOWN (devmem suite failed unexpectedly)"
	;;
esac

if [ "$suite_fail" -ne 0 ]; then
	echo "RESULT host.regression=FAIL ($suite_fail suite(s) failed unexpectedly, $suite_pass PASS, $suite_known known-defect NOT-PASS)" >&2
	exit 1
fi

if [ "$suite_known" -ne 0 ]; then
	echo "RESULT host.regression=NOT-PASS ($suite_pass suite(s) PASS; devmem safety item is XFAIL/KNOWN-DEFECT, not a PASS)"
	exit 2
fi

echo "RESULT host.regression=PASS ($suite_pass suites)"
exit 0
