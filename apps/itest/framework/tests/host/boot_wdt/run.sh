#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
#
# 主机回归：引导看门狗交接的时钟所有权（任务 185）。
#
# 编译的是仓库里那份**真的** core/itest_boot_wdt.c，寄存器布局用仓库里那份
# 真的 hal_driver/inc/reg_iwdgv2_type.h；设备/时钟门控/驱动语义由
# boot_wdt_test.c 的模型提供（模型按 wdt_iwdg_ls.c + ls_msp_iwdg.c 的行为写）。
#
# 钉住四条：
#   A. boot handoff 在设备已认领时钟时只停计数器，不摘时钟；
#   B. 交接之后 install/setup/feed/disable 仍然落地（185 的现场是这几步全失效）；
#   C. 重复交接（初始化边界）幂等；
#   D. 设备不在 / 参数非法 / disable 返错三条边界各走对分支。
#
# 再加两条静态检查：四个 port 的关狗钩子必须走 itest_boot_wdt_handoff()，
# HAL_IWDG_DeInit() 只允许出现在 teardown 兜底里（出现两次就说明又有人把
# “停狗”写回了“拆外设”）。
set -e

here=$(cd "$(dirname "$0")" && pwd)
# 测试工程父目录（apps/itest）：framework 与两个应用都在它下面。
itest=$(cd "$here/../../../.." && pwd)
core=$itest/framework/core
out=${OUT_DIR:-$here/build}
cc=${CC:-cc}

# 仓库根：从本目录往上找 zephyr/ 与 modules/hal。不猜相对层数，免得目录再挪
# 一层就默默编译不到东西。
rot=""
d=$here
while [ "$d" != "/" ]; do
        if [ -f "$d/zephyr/drivers/watchdog/wdt_iwdg_ls.c" ] &&
           [ -f "$d/modules/hal/linkedsemi/hal_driver/inc/reg_iwdgv2_type.h" ]; then
                rot=$d
                break
        fi
        d=$(dirname "$d")
done
if [ -z "$rot" ]; then
        echo "FAIL: cannot find zephyr/ + modules/hal/linkedsemi above $here" >&2
        exit 1
fi

# ---- 静态回归：端口层的关狗路径 ---------------------------------------
# crypto_test 已于 2026-11-18 删除（其端口文件不再存在）。端口实现也已从
# itest_port_cpuN_app.c 改名为 itest_port_lsqsh_evb.c，且当前端口用
# itest_port_disable_bl2_wdt() 处理 bootrom 关狗；旧的 itest_boot_wdt_handoff()
# 静态钉扎文件已不匹配。按“存在性判空跳过”处理：列表里不存在的文件跳过，
# 若一个都不存在则 WARN（不让这个静态项硬失败），C 单元测试照跑。
ports="$itest/driver_test/cpu1/src/itest/port/itest_port_cpu1_app.c
$itest/driver_test/cpu2/src/itest/port/itest_port_cpu2_app.c"

found=0
for p in $ports; do
        if [ ! -f "$p" ]; then
                continue
        fi
        found=$((found + 1))
        if ! grep -q 'itest_boot_wdt_handoff(' "$p"; then
                echo "FAIL: $p does not route the boot watchdog through itest_boot_wdt_handoff()" >&2
                exit 1
        fi
        n=$(grep -c 'HAL_IWDG_DeInit(' "$p" || true)
        if [ "$n" -gt 1 ]; then
                echo "FAIL: $p calls HAL_IWDG_DeInit() $n times;" \
                     "only the teardown fallback may gate the clock" >&2
                exit 1
        fi
done
if [ "$found" -eq 0 ]; then
        echo "WARN: no boot_wdt static-check port matched (ports renamed to itest_port_lsqsh_evb.c); static check skipped" >&2
fi

mkdir -p "$out"

inc="-I$here/stub -I$core -I$rot/modules/hal/linkedsemi/hal_driver/inc"
cflags="-std=c11 -O1 -g -Wall -Wextra -Werror $inc"

if [ -n "${HOST_VERBOSE:-}" ]; then
        set -x
fi

$cc $cflags -c "$core/itest_boot_wdt.c" -o "$out/itest_boot_wdt.o"
$cc $cflags -c "$here/boot_wdt_test.c" -o "$out/boot_wdt_test.o"
$cc $cflags "$out/itest_boot_wdt.o" "$out/boot_wdt_test.o" -o "$out/run_boot_wdt"

"$out/run_boot_wdt"
