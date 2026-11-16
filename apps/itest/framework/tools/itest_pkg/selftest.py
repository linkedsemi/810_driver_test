# SPDX-License-Identifier: Apache-2.0
"""itest_pkg.selftest —— 生成器离线自测（不需要 Zephyr、不需要板子）。

覆盖的都是"装配语义"本身：
* 一行 enabled 决定一个逻辑测试是否进入源码/conf/overlay/依赖/能力/预算；
* 每一行 selection（true 或 false）都必须真的有包：只登记空行不算迁移；
* 未迁入的目录可以登记为 false，true 时必须报"没有已适配的包"；
* 校验分 basic / semantic 两层：**每一个登记包**（含 false）都要过 basic
  （YAML 解析、字段与类型、包内路径、扩展名、文件存在、包边界、
  selection_id 映射、迁移状态三件套）；semantic（ZTEST_SUITE 交叉校验、套件/用例
  枚举）只对装配清单里 true 的项做（不论 status）—— 于是被关掉的包的
  语义缺口不会把 check-all 误判成 schema 失败，但“关了就不查”的漏洞也不存在；
* ``status: blocked`` 只是**迁移状态与诊断元数据**，不是装配闸门：selection=true
  就真的编入（源码/conf/overlay/依赖/资源/预算/平台边界照常校验），原因与
  可执行的解除条件进构建告警、summary 与 manifest；且 blocked 必须同时给出原因
  与解除条件（结构化 ``unblock_conditions:``，或 blocked_reason 里的 legacy
  「解除条件：」段落），false 时完全不参与源码/conf/overlay/依赖/能力/预算；
* ``execution.class: blocked`` 是另一件事：编入但 runner 禁止启动（catalog 行
  的 class 列）；两种 blocked 可以同时存在而且互不替代；
* 同核 shared/exclusive 资源的冲突结论只依赖集合，与包的遍历/声明顺序无关；
* 同 selection_id 的 controller/target/helper 自动闭合，缺半边必须失败；
* 依赖闭包、互斥资源、破坏性能力、预算、overlay 守卫在构建期拦截；
* 包边界（只允许 src/ conf/ overlay/ suite.yaml）对 disabled / blocked 的包同样成立；
* 产物内容稳定（内容不变不重写），换一行选择 selection_hash 就变；
* 逐 case 权威表：case_id 只由规范身份串决定（不用链接序号）、两核不撞号、
  生成器与运行期对单用例套件的 token 规则一致（"*"）；
* 逐 case 结果的重组与判定（common/itest_res_agg.c）在**主机上**真编译真跑：
  正常 34 项 / 零项 / 全 SKIP / 缺片 / 重复片 / CRC 错 / 未知 id / 错误
  run_id / run_id=0 / run_id=0xFFFF / 迟到 ACK / 身份不匹配 / 超时 /
  普通 FAIL 后继续 —— 这十四种情况是“什么情况都不能报 PASS”的底线，
  比在板上试出来更可靠；
* 真实应用（driver_test）的三级 catalog 与源码里的 ZTEST 宏逐条对账：父组
  映射、I3C 整组 34 条、QSPI 四套件 34 条（8/10/10/6）都不是手抄的数字，
  而是从包里数出来的；
* 标识必须**整串**匹配：`\n` 这种“Python 的 $ 会放过”的尾巴在 selection
  键、selection_id、suite 名上都要报错 —— 放过它等于生成期与运行期拿着两个
  身份各自说话。

每条用例都在临时目录里造一棵最小应用树，跑 model + generate，断言错误文本
或产物内容。失败会列出所有 case，最后返回非 0。
"""

import contextlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import textwrap

from . import generate, model, registration

PLATFORM = """schema: itest-platform/2
description: selftest 平台
cores:
  - id: cpu1
    role: primary
    limit:
      rom_kb: 640
      ram_kb: 248
    reserve:
      rom_kb: 100
      ram_kb: 100
  - id: cpu2
    role: secondary
    limit:
      rom_kb: 924
      ram_kb: 924
    reserve:
      rom_kb: 100
      ram_kb: 100
protected_nodes:
  - sram
  - mbox
protected_labels:
  - memory
protected_ranges:
  - [0x08000000, 0x0fffffff]
forbidden_props:
  - mboxes
budget:
  max_mbox_channels: 0
  max_shmem_bytes: 0
destructive_capabilities:
  - hwreset
not_provided: []
"""

PACK = """schema: itest-suite/1
id: {pid}
selection_id: {sid}
name: {name}
command: {cmd}
description: selftest 包
core: {core}
sources:
  - test.c
includes:
  - .
conf: []
overlay: {overlay}
defines: []
features: {features}
capabilities: {caps}
suites:
  - name: {suite}
execution:
  class: {klass}
  dispatch: {dispatch}
  reset: {reset}
dependencies: {deps}
resources: {resources}
budget:
  rom_kb: {rom}
  ram_kb: {ram}
  stack_bytes: 1024
  mbox_channels: 0
  shmem_bytes: 0
{extra}"""

PEER = """peer:
  role: {role}
  protocol: {protocol}
  version: {version}
"""

SRC = """#include <ztest.h>

ZTEST_SUITE({suite}, NULL, NULL, NULL, NULL, NULL);

ZTEST({suite}, test_case_1)
{{
	zassert_true(1);
}}
"""


def _pack(root, pid, sid, suite, core="primary", klass="safe", reset="none",
          rom=4, ram=4, deps="[]", caps="[]", resources="[]", features="[]",
          overlay="[]", peer=None, dispatch="false", extra="", overlay_text=None,
          status=None, blocked_reason=None, unblock=None):
    pdir = os.path.join(root, "packs", pid)
    os.makedirs(os.path.join(pdir, "src"), exist_ok=True)
    tail = PEER.format(**peer) if peer else extra
    if status is not None:
        tail += "status: %s\n" % status
    if blocked_reason is not None:
        tail += "blocked_reason: |\n  %s\n" % blocked_reason
    if unblock is not None:
        items = unblock if isinstance(unblock, list) else [unblock]
        tail += "unblock_conditions:\n"
        tail += "".join("  - %s\n" % item for item in items)
    body = PACK.format(pid=pid, sid=sid, name=pid, cmd=pid, core=core,
                       suite=suite, klass=klass, reset=reset, rom=rom, ram=ram,
                       deps=deps, caps=caps, resources=resources,
                       features=features, overlay=overlay, dispatch=dispatch,
                       extra=tail)
    with open(os.path.join(pdir, "suite.yaml"), "w", encoding="utf-8") as fh:
        fh.write(body)
    with open(os.path.join(pdir, "src", "test.c"), "w", encoding="utf-8") as fh:
        fh.write(SRC.format(suite=suite))
    if overlay_text is not None:
        os.makedirs(os.path.join(pdir, "overlay"), exist_ok=True)
        with open(os.path.join(pdir, "overlay", "p.overlay"), "w",
                  encoding="utf-8") as fh:
            fh.write(overlay_text)
    return pdir


def _app(tmp, tests, packs=None, platform=PLATFORM):
    root = os.path.join(tmp, "app")
    os.makedirs(root, exist_ok=True)
    with open(os.path.join(root, "platform.yaml"), "w", encoding="utf-8") as fh:
        fh.write(platform)
    with open(os.path.join(root, "selection.json"), "w", encoding="utf-8") as fh:
        json.dump({"schema": "itest-selection/1", "app": "selftest",
                   "tests": tests}, fh, indent=2)
    os.makedirs(os.path.join(root, "packs"), exist_ok=True)
    for spec in (packs or []):
        _pack(root, **spec)
    return root


def _plan(root):
    """校验失败返回 (None, diag)：自测关心的是错误文本，不是异常类型。"""
    diag = model.Diagnostics()
    try:
        return model.build_app_plan(root, "selftest", diag), diag
    except model.ValidationError:
        return None, diag


def _expect_error(root, needle):
    plan, diag = _plan(root)
    if plan is not None:
        return "期望失败但校验通过（%s）" % needle
    blob = "\n".join(diag.errors)
    if needle not in blob:
        return "错误信息里没有 %r，实际：%s" % (needle, blob)
    return None


def _pack_files(root, pid, body, files):
    """写一个“完全手写”的包：body 是 suite.yaml 全文，files 是包内相对路径。"""
    pdir = os.path.join(root, "packs", pid)
    os.makedirs(os.path.join(pdir, "src"), exist_ok=True)
    with open(os.path.join(pdir, "suite.yaml"), "w", encoding="utf-8") as fh:
        fh.write(body)
    for rel, text in files.items():
        path = os.path.join(pdir, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as fh:
            fh.write(text)
    return pdir


MULTI_PACK = """schema: itest-suite/1
id: {pid}
selection_id: {pid}
name: {pid}
command: {pid}
description: 一套源码多核实例化
core:
{cores}
sources:
{sources}
includes:
  - .
conf: []
overlay: []
defines: []
features: []
capabilities: []
suites:
{suites}
execution:
  class: safe
  dispatch: false
  reset: none
dependencies: []
resources: []
budget:
  rom_kb: 4
  ram_kb: 4
  stack_bytes: 1024
  mbox_channels: 0
  shmem_bytes: 0
{extra}"""


TWO_SUITES_SRC = """#include <ztest.h>

ZTEST_SUITE(hash, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(pointops, NULL, NULL, NULL, NULL, NULL);

ZTEST(hash, one)
{
	zassert_true(1);
}

ZTEST(pointops, one)
{
	zassert_true(1);
}
"""


# 一个“手写全文字”的 blocked 包：用来验证**基础 schema 对 false / blocked 也成立**。
# 它只声明声明层的东西（字段/路径/扩展名/类型），不保证能被装配 —— 后者是语义层。
BLOCKED_PACK = """schema: itest-suite/1
id: {pid}
selection_id: {sid}
name: {pid}
command: {pid}
core: {core}
sources:
{sources}
includes:
  - .
conf: {conf}
overlay: []
defines: []
suites:
{suites}
execution:
  class: manual
  reset: none
dependencies: []
resources: []
budget:
  rom_kb: 4
  ram_kb: 4
  stack_bytes: 1024
  mbox_channels: 0
  shmem_bytes: 0
{tail}"""

BLOCKED_TAIL = """status: blocked
blocked_reason: |
  语义阻塞：用例由宏在构建期生成，静态数不出 ZTEST 条目。
unblock_conditions:
  - 改成逐条 ZTEST 并在板上实测一遍
{extra}"""

READY_TAIL = """{extra}"""


# ------------------------------------------------------------------- cases

def case_two_cores(tmp, verbose):
    root = _app(tmp, {"trng": True, "i3c": True, "flash": False}, packs=[
        dict(pid="trng", sid="trng", suite="trng1"),
        dict(pid="i3c_controller", sid="i3c", suite="i3c", core="primary",
             peer=dict(role="primary", protocol="i3c_dual", version=1)),
        dict(pid="i3c_target", sid="i3c", suite="write_8", core="secondary",
             dispatch="true",
             peer=dict(role="secondary", protocol="i3c_dual", version=1)),
        # false 的一行也必须有真包（全目录映射），但它不能进任何一侧的计划。
        dict(pid="flash", sid="flash", suite="flash", rom=64, ram=64),
    ])
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    cpu1, cpu2 = plan["plans"]["cpu1"], plan["plans"]["cpu2"]
    if [p["id"] for p in cpu1["packs"]] != ["i3c_controller", "trng"]:
        return "cpu1 装错：%s" % [p["id"] for p in cpu1["packs"]]
    if [p["id"] for p in cpu2["packs"]] != ["i3c_target"]:
        return "cpu2 装错：%s" % [p["id"] for p in cpu2["packs"]]
    if plan["dual"]["selection_id"] != "i3c":
        return "双核绑定没闭合：%s" % plan["dual"]
    if cpu1["peer_expect"] != ["write_8"]:
        return "对核期待表错：%s" % cpu1["peer_expect"]
    if "flash" in [p["id"] for p in cpu1["packs"]]:
        return "false 的 flash 包不该进计划（它的 64 KB 预算也不该被算进去）"
    if len(plan["case_table"]) != 3:
        return "case 表条数错：%d" % len(plan["case_table"])
    if cpu1["peer_pair"]["role"] != "secondary":
        return "peer_pair 应该是对核身份（secondary）：%s" % cpu1["peer_pair"]
    return None


def case_enabled_without_pack(tmp, verbose):
    root = _app(tmp, {"flash": True}, packs=[
        dict(pid="trng", sid="trng", suite="trng1"),
    ])
    return _expect_error(root, "没有任何已适配的包")


def case_missing_selection_line(tmp, verbose):
    root = _app(tmp, {"trng": True}, packs=[
        dict(pid="dma", sid="dma", suite="dma", core="secondary"),
    ])
    return _expect_error(root, "没有这一行")


def case_dual_missing_side(tmp, verbose):
    root = _app(tmp, {"i3c": True}, packs=[
        dict(pid="i3c_controller", sid="i3c", suite="i3c",
             peer=dict(role="primary", protocol="i3c_dual", version=1)),
    ])
    return _expect_error(root, "恰好一个 primary 包与一个 secondary 包")


def case_dependency_disabled(tmp, verbose):
    root = _app(tmp, {"base": True, "helper": False}, packs=[
        dict(pid="base", sid="base", suite="base_s", deps="[helper]"),
        dict(pid="helper", sid="helper", suite="helper_s"),
    ])
    return _expect_error(root, "依赖闭包不完整")


def case_budget_overflow(tmp, verbose):
    root = _app(tmp, {"big": True}, packs=[
        dict(pid="big", sid="big", suite="big_s", ram=200),
    ])
    return _expect_error(root, "预算超限")


def case_overlay_guard(tmp, verbose):
    root = _app(tmp, {"evil": True}, packs=[
        dict(pid="evil", sid="evil", suite="evil_s",
             overlay="[overlay/p.overlay]",
             overlay_text="&sram {\n\tstatus = \"okay\";\n};\n"),
    ])
    return _expect_error(root, "正式布局归平台")


def case_resource_conflict(tmp, verbose):
    root = _app(tmp, {"uart_a": True, "uart_b": True}, packs=[
        dict(pid="uart_a", sid="uart_a", suite="uart_a_s",
             resources="\n  - id: uart1\n    mode: exclusive"),
        dict(pid="uart_b", sid="uart_b", suite="uart_b_s",
             resources="\n  - id: uart1\n    mode: exclusive"),
    ])
    return _expect_error(root, "互斥资源")


def case_capability_unknown(tmp, verbose):
    root = _app(tmp, {"flash_erase": True}, packs=[
        dict(pid="flash_erase", sid="flash_erase", suite="flash_erase_s",
             caps="[flash_erase]"),
    ])
    return _expect_error(root, "不在 platform.destructive_capabilities")


def case_blocked_and_disabled(tmp, verbose):
    """class: blocked 是“编进镜像但不进批量”，与 status: blocked（装不进去）不同。"""
    root = _app(tmp, {"blk": True, "later": False}, packs=[
        dict(pid="blk", sid="blk", suite="blk_s", klass="blocked"),
        dict(pid="later", sid="later", suite="later_s"),
    ])
    plan, diag = _plan(root)
    if plan is None:
        return "blocked 与 false 共存应当通过，实际：%s" % diag.errors
    if plan["plans"]["cpu1"]["classes"]["blocked"] != ["blk_s"]:
        return "blocked 分类错：%s" % plan["plans"]["cpu1"]["classes"]
    return None


BLOCKED_REASON = "设备归属在另一核，源码已迁入但编不进来"
BLOCKED_UNBLOCK = "平台书面确认该控制器归 cpu1，并在 cpu1 板级 dtsi 登记这些实例"


def case_status_blocked_assembles(tmp, verbose):
    """status: blocked 是迁移状态，不是装配闸门：selection=true 就真的编入。

    同时钉住三件事：包进了本核计划（源码/套件/分类都在）、summary 的
    requested/assembled/migration 三栏自洽（无“effective 裁剪”）、告警把原因与
    解除条件说出来了。false 的那一行仍然完全不参与。
    """
    root = _app(tmp, {"flaky": True, "later": False}, packs=[
        dict(pid="flaky", sid="flaky", suite="flaky_s", status="blocked",
             blocked_reason=BLOCKED_REASON, unblock=[BLOCKED_UNBLOCK]),
        dict(pid="later", sid="later", suite="later_s", status="blocked",
             blocked_reason=BLOCKED_REASON, unblock=[BLOCKED_UNBLOCK]),
    ])
    plan, diag = _plan(root)
    if plan is None:
        return "selection=true 的 blocked 包应当能装配，实际：%s" % diag.errors
    cpu1 = plan["plans"]["cpu1"]
    if [p["id"] for p in cpu1["packs"]] != ["flaky"]:
        return "blocked 包没有进入真实装配：%s" % [p["id"] for p in cpu1["packs"]]
    if cpu1["classes"]["safe"] != ["flaky_s"]:
        return "blocked 包的套件没进计划：%s" % cpu1["classes"]
    if not any("flaky" in item for item in cpu1["srcs"]):
        return "blocked 包的源码没进计划：%s" % list(cpu1["srcs"])

    pk = plan["summary"]["packs"]
    if pk["requested"] != ["flaky"]:
        return "summary.requested 不对：%s" % pk["requested"]
    if pk["assembled"] != {"cpu1": ["flaky"], "cpu2": []}:
        return "summary.assembled 不对（blocked 被自动裁掉了？）：%s" % pk["assembled"]
    mig = {m["pack"]: m for m in pk["migration"]}
    if mig["flaky"]["status"] != "blocked" or not mig["flaky"]["requested"] \
            or mig["flaky"]["assembled"] != ["flaky"]:
        return "blocked 包的迁移状态/装配结果记录不对：%s" % mig["flaky"]
    if mig["flaky"]["unblock_conditions"] != [BLOCKED_UNBLOCK]:
        return "解除条件没有进 summary：%s" % mig["flaky"]
    if mig["later"]["assembled"] or mig["later"]["requested"]:
        return "false 的那一行不该被请求/装配：%s" % mig["later"]

    hinted = [w for w in diag.warnings if "blocked" in w and "flaky" in w]
    if not hinted:
        return "构建告警里没有说明 blocked 仍被编入：%s" % diag.warnings
    blob = " ".join(hinted)
    for needle in (BLOCKED_REASON, BLOCKED_UNBLOCK, "已按请求编入"):
        if needle not in blob:
            return "告警里没有 %r：%s" % (needle, blob)
    return None


def case_status_blocked_disabled(tmp, verbose):
    """blocked + false：源码/conf/overlay/依赖/能力/预算全都不参与任何计算。"""
    root = _app(tmp, {"ok": True, "flaky": False}, packs=[
        dict(pid="ok", sid="ok", suite="ok_s"),
        dict(pid="flaky", sid="flaky", suite="flaky_s", rom=100, ram=200,
             deps="[nonexistent]", resources="\n  - id: uart9\n    mode: exclusive",
             caps="[hwreset]", overlay="[overlay/p.overlay]",
             overlay_text="&sram {\n\tstatus = \"okay\";\n};\n",
             status="blocked", blocked_reason="容量不够，先把别的包改 false",
             unblock=["平台给出 cpu1 RW 窗扩容方案后再测"]),
    ])
    plan, diag = _plan(root)
    if plan is None:
        return "blocked 且 false 的包不该影响校验：%s" % diag.errors
    cpu1 = plan["plans"]["cpu1"]
    if [p["id"] for p in cpu1["packs"]] != ["ok"]:
        return "blocked 包进了计划：%s" % [p["id"] for p in cpu1["packs"]]
    touched = list(cpu1["srcs"]) + list(cpu1["confs"]) + list(cpu1["overlays"])
    if any("flaky" in item for item in touched):
        return "blocked 包的源码/conf/overlay 进了计划：%s" % touched
    if plan["summary"]["cores"]["cpu1"]["suites"] != 1:
        return "blocked 包的套件被算进摘要：%s" % plan["summary"]["cores"]["cpu1"]
    blocked = plan["summary"]["inventory"]["blocked"]
    if [b["pack"] for b in blocked] != ["flaky"]:
        return "inventory 没把 blocked 包列出来：%s" % blocked
    if blocked[0]["unblock_conditions"] != ["平台给出 cpu1 RW 窗扩容方案后再测"]:
        return "inventory 里的解除条件不对：%s" % blocked
    return None


def case_blocked_without_reason(tmp, verbose):
    root = _app(tmp, {"noreason": False}, packs=[
        dict(pid="noreason", sid="noreason", suite="noreason_s",
             status="blocked",
             unblock=["平台给出核归属结论后重评"]),
    ])
    return _expect_error(root, "必须写 blocked_reason")


def case_blocked_without_unblock(tmp, verbose):
    """blocked 只有原因不够：必须同时给出**可执行的解除条件**。

    原因不带「解除条件：」段落、也没写 unblock_conditions:，就是“说不清怎么解除”，
    当场硬失败（与 true/false 无关）。
    """
    root = _app(tmp, {"stuck": False}, packs=[
        dict(pid="stuck", sid="stuck", suite="stuck_s", status="blocked",
             blocked_reason="设备归属未定，实测还没做"),
    ])
    return _expect_error(root, "必须给出可执行的解除条件")


def case_blocked_legacy_unblock(tmp, verbose):
    """旧包把解除条件写在 blocked_reason 里：仍然认，但要提示迁移。"""
    root = _app(tmp, {"legacy": True}, packs=[
        dict(pid="legacy", sid="legacy", suite="legacy_s", status="blocked",
             blocked_reason="核归属未定。解除条件：平台书面确认归 cpu1 并在板级登记"),
    ])
    plan, diag = _plan(root)
    if plan is None:
        return "legacy 解除条件应当被接受：%s" % diag.errors
    mig = {m["pack"]: m for m in plan["summary"]["packs"]["migration"]}
    if mig["legacy"]["unblock_source"] != "reason":
        return "legacy 来源标记不对：%s" % mig["legacy"]
    conds = mig["legacy"]["unblock_conditions"]
    if not conds or "平台书面确认归 cpu1" not in conds[0]:
        return "legacy 解除条件没有解析出来：%s" % conds
    if not any("unblock_conditions" in w for w in diag.warnings):
        return "没有提示迁移到 unblock_conditions:：%s" % diag.warnings
    if [p["id"] for p in plan["plans"]["cpu1"]["packs"]] != ["legacy"]:
        return "legacy blocked 包没进装配：%s" % plan["plans"]["cpu1"]["packs"]
    return None


def case_blocked_placeholder_unblock(tmp, verbose):
    """“TODO / 待定 / 无”不是解除条件：占位符一律拦下。"""
    root = _app(tmp, {"stub": False}, packs=[
        dict(pid="stub", sid="stub", suite="stub_s", status="blocked",
             blocked_reason="设备归属未定", unblock=["TODO"]),
    ])
    return _expect_error(root, "只是占位符")


def case_unblock_without_blocked(tmp, verbose):
    """ready 的包不许挂解除条件：那是未完成状态的字段，不是备注。"""
    root = _app(tmp, {"ok": True}, packs=[
        dict(pid="ok", sid="ok", suite="ok_s", unblock=["随便写一条"]),
    ])
    return _expect_error(root, "只在 status: blocked 时允许出现")


def case_blocked_manifest_surface(tmp, verbose):
    """原因与解除条件必须落到产物里（summary.json + 逐核 manifest.json）。

    它们不是给人看的 yaml 注释，而是交接证据：谁被请求了、谁真的编进去了、
    为何仍是 blocked、做到什么可以解除。
    """
    reason = "spi1/spi4 在 cpu2 板级，cpu1 侧没有实例"
    cond = "平台书面确认这条路径归 cpu1，并在 cpu1 板级 dtsi 里登记 spi1/spi4"
    root = _app(tmp, {"blk": True}, packs=[
        dict(pid="blk", sid="blk", suite="blk_s", status="blocked",
             blocked_reason=reason, unblock=[cond])])
    out = os.path.join(tmp, "gen")
    plan, problem = _emit_plan(root, out)
    if problem:
        return problem
    adir = generate.app_dir(out, "selftest")
    with open(os.path.join(adir, "summary.json"), encoding="utf-8") as fh:
        summary = json.load(fh)
    pk = summary["packs"]
    if pk["assembled"] != {"cpu1": ["blk"], "cpu2": []}:
        return "summary.assembled 不对：%s" % pk["assembled"]
    mig = {m["pack"]: m for m in pk["migration"]}["blk"]
    if reason not in mig["blocked_reason"] or cond not in " ".join(mig["unblock_conditions"]):
        return "summary 没有带上原因/解除条件：%s" % mig

    cdir = generate.core_dir(out, "selftest", "cpu1")
    with open(os.path.join(cdir, "manifest.json"), encoding="utf-8") as fh:
        manifest = json.load(fh)
    dmig = manifest.get("migration") or {}
    if dmig.get("assembled") != ["blk"] or dmig.get("blocked_assembled") != ["blk"]:
        return "manifest.migration 的装配栏不对：%s" % dmig
    if dmig.get("requested") != ["blk"]:
        return "manifest.migration.requested 不对：%s" % dmig
    item = (dmig.get("status") or [{}])[0]
    if item.get("status") != "blocked" or reason not in (item.get("blocked_reason") or ""):
        return "manifest 没有带上迁移原因：%s" % item
    if item.get("unblock_conditions") != [cond]:
        return "manifest 没有带上解除条件：%s" % item
    # 文本报告也要能一眼看到“blocked 但已编入”。
    report = "\n".join(generate.summary_lines(summary))
    for needle in ("blocked 编入", reason, "解除："):
        if needle not in report:
            return "summary_lines 里没有 %r：\n%s" % (needle, report)
    return None


def case_status_blocked_dependency_missing(tmp, verbose):
    """blocked 不再豁免依赖闭包：依赖缺失照样硬失败。"""
    root = _app(tmp, {"blk": True, "helper": False}, packs=[
        dict(pid="blk", sid="blk", suite="blk_s", deps="[helper]",
             status="blocked", blocked_reason=BLOCKED_REASON,
             unblock=[BLOCKED_UNBLOCK]),
        dict(pid="helper", sid="helper", suite="helper_s"),
    ])
    return _expect_error(root, "依赖闭包不完整")


def case_status_blocked_resource_conflict(tmp, verbose):
    """blocked 与 ready 抢同一个互斥资源：照样硬失败（不看 status）。"""
    root = _app(tmp, {"blk": True, "ok": True}, packs=[
        dict(pid="blk", sid="blk", suite="blk_s", status="blocked",
             blocked_reason=BLOCKED_REASON, unblock=[BLOCKED_UNBLOCK],
             resources="\n  - id: uart1\n    mode: exclusive"),
        dict(pid="ok", sid="ok", suite="ok_s",
             resources="\n  - id: uart1\n    mode: shared"),
    ])
    return _expect_error(root, "互斥资源")


def case_status_blocked_budget_overflow(tmp, verbose):
    """blocked 包真的进了镜像，它的预算就真的算进去：超限照样失败。"""
    root = _app(tmp, {"blk": True}, packs=[
        dict(pid="blk", sid="blk", suite="blk_s", ram=200, status="blocked",
             blocked_reason=BLOCKED_REASON, unblock=[BLOCKED_UNBLOCK]),
    ])
    return _expect_error(root, "预算超限")


def case_status_blocked_platform_boundary(tmp, verbose):
    """blocked 包写平台保留节点：照旧被 overlay 守卫拦下（平台边界未放宽）。"""
    root = _app(tmp, {"blk": True}, packs=[
        dict(pid="blk", sid="blk", suite="blk_s", status="blocked",
             blocked_reason=BLOCKED_REASON, unblock=[BLOCKED_UNBLOCK],
             overlay="[overlay/p.overlay]",
             overlay_text="&sram {\n\tstatus = \"okay\";\n};\n"),
    ])
    return _expect_error(root, "正式布局归平台")


def case_execution_blocked_preserved(tmp, verbose):
    """两种 blocked 不能混：status=blocked 不改执行语义，class=blocked 才禁跑。"""
    root = _app(tmp, {"blk": True}, packs=[
        dict(pid="blk", sid="blk", suite="blk_s", klass="blocked",
             status="blocked", blocked_reason=BLOCKED_REASON,
             unblock=[BLOCKED_UNBLOCK])])
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    cpu1 = plan["plans"]["cpu1"]
    if [p["id"] for p in cpu1["packs"]] != ["blk"]:
        return "class=blocked 的包仍应编入（只是不允许启动）：%s" % [
            p["id"] for p in cpu1["packs"]]
    if cpu1["classes"]["blocked"] != ["blk_s"]:
        return "execution.class=blocked 丢了：%s" % cpu1["classes"]
    if cpu1["classes"]["safe"]:
        return "class=blocked 的套件不该出现在 safe：%s" % cpu1["classes"]["safe"]
    classes = {row["suite"]: row["class"] for row in plan["case_table"]}
    if classes != {"blk_s": "blocked"}:
        return "catalog 里的 class 列不对（runner 禁跑靠它）：%s" % classes
    return None


def case_resource_order_independent(tmp, verbose):
    """shared/exclusive 冲突只看集合：包的声明顺序不能改变结论。

    旧实现是“边走边记”：shared 先到就把键占住，后到的 exclusive 报冲突；
    反过来则 exclusive 先占键、后到的 shared 静默 setdefault —— 同一个集合，
    两种顺序两个结论。这里用同一份包、两种 selection 键顺序比错误集。
    """
    exclusive = "\n  - id: uart1\n    mode: exclusive"
    shared = "\n  - id: uart1\n    mode: shared"

    def build(tag, order, mode_a, mode_b):
        return _app(os.path.join(tmp, tag), {name: True for name in order}, packs=[
            dict(pid="pa", sid="pa", suite="pa_s", resources=mode_a),
            dict(pid="pb", sid="pb", suite="pb_s", resources=mode_b)])

    def outcome(root):
        plan, diag = _plan(root)
        return plan, sorted(diag.errors)

    # 1) exclusive + shared：两种顺序都必须失败，且错误集逐字相同。
    a1, e1 = outcome(build("x_ab", ["pa", "pb"], exclusive, shared))
    a2, e2 = outcome(build("x_ba", ["pb", "pa"], exclusive, shared))
    if a1 is not None or a2 is not None:
        return "exclusive 与 shared 同资源必须冲突：%s / %s" % (e1, e2)
    if not e1:
        return "exclusive + shared 没报冲突"
    if e1 != e2:
        return "冲突结论随包顺序变化：\n%s\n vs \n%s" % (e1, e2)

    # 2) exclusive + exclusive：同样必须顺序无关。
    b1, f1 = outcome(build("e_ab", ["pa", "pb"], exclusive, exclusive))
    b2, f2 = outcome(build("e_ba", ["pb", "pa"], exclusive, exclusive))
    if b1 is not None or b2 is not None:
        return "两个 exclusive 必须冲突：%s / %s" % (f1, f2)
    if f1 != f2:
        return "exclusive+exclusive 的结论随顺序变化：\n%s\n vs \n%s" % (f1, f2)

    # 3) shared + shared：两种顺序都必须通过（读到的不冲突）。
    for tag, order in (("s_ab", ["pa", "pb"]), ("s_ba", ["pb", "pa"])):
        plan, diag = outcome(build(tag, order, shared, shared))
        if plan is None:
            return "shared + shared 不该冲突（%s）：%s" % (order, diag.errors)
    return None


def case_unmigrated_row(tmp, verbose):
    """只登记一行 false、没把厂家源码搬进来：同样算声明错误。"""
    root = _app(tmp, {"ok": True, "ghost": False}, packs=[
        dict(pid="ok", sid="ok", suite="ok_s"),
    ])
    return _expect_error(root, "全目录映射要求")


def case_pack_boundary(tmp, verbose):
    """包边界（以及“只搬了 src 没写 suite.yaml”）对 disabled 的包同样成立。"""
    root = _app(tmp, {"ok": True, "off": False}, packs=[
        dict(pid="ok", sid="ok", suite="ok_s"),
        dict(pid="off", sid="off", suite="off_s"),
    ])
    pdir = os.path.join(root, "packs", "off")
    entry = os.path.join(pdir, "CMakeLists.txt")
    with open(entry, "w", encoding="utf-8") as fh:
        fh.write("target_sources(app PRIVATE src/test.c)\n")
    problem = _expect_error(root, "包内不允许 CMakeLists.txt")
    if problem:
        return problem
    os.remove(entry)
    half = os.path.join(root, "packs", "halfdone", "src")
    os.makedirs(half, exist_ok=True)
    shutil.copy(os.path.join(pdir, "src", "test.c"),
                os.path.join(half, "test.c"))
    return _expect_error(root, "缺少 suite.yaml")


def case_two_packs_one_id(tmp, verbose):
    """同一 selection_id 的双核包：一行 true 自动把两侧都装上（helper 不写 peer）。"""
    root = _app(tmp, {"pa": True}, packs=[
        dict(pid="pa_cpu1", sid="pa", suite="pa_trng", core="primary"),
        dict(pid="pa_cpu2", sid="pa", suite="pa_dma", core="secondary"),
    ])
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    got = ([p["id"] for p in plan["plans"]["cpu1"]["packs"]],
           [p["id"] for p in plan["plans"]["cpu2"]["packs"]])
    if got != (["pa_cpu1"], ["pa_cpu2"]):
        return "两侧没有自动闭合：%s" % (got,)
    if plan["dual"] is not None:
        return "没有 peer 块时不该报双核绑定：%s" % plan["dual"]


def case_disabled_pack_not_loaded(tmp, verbose):
    """false 的包只过基础 schema：语义层不查，也不进任何计算。

    这里把一个**能过基础层**的包写成“声明了一个源码里根本没有的套件” —— 那是
    语义层的事，只有这一行变成 true 才需要成立。日常 check-all 不该因为“关掉的
    那一行还没对齐套件名”而失败，但 YAML/路径/类型出错必须照样拦下（见下面
    三个 blocked 负例）。
    """
    root = _app(tmp, {"trng": True, "later": False}, packs=[
        dict(pid="trng", sid="trng", suite="trng1"),
        dict(pid="later", sid="later", suite="later_s"),
    ])
    # 源码里换成另一个套件名：声明与源码对不上（纯语义层差异）。
    with open(os.path.join(root, "packs", "later", "src", "test.c"), "w",
              encoding="utf-8") as fh:
        fh.write(SRC.format(suite="other_s"))
    plan, diag = _plan(root)
    if plan is None:
        return "未启用的包不应因语义层差异报错，实际：%s" % diag.errors
    touched = [p["id"] for p in plan["plans"]["cpu1"]["packs"]]
    if "later" in touched:
        return "false 的包进了 cpu1 计划：%s" % touched
    layers = plan["summary"]["inventory"]["layers"]
    if "later" not in layers["basic"] or "later" in layers["semantic"]:
        return "层账目不对（later 应在 basic、不在 semantic）：%s" % layers
    return None


def case_blocked_pack_bad_sources(tmp, verbose):
    """blocked + false 的包：sources 里混 .h 同样当场失败（基础 schema）。

    只查启用的包，等于告诉下一个人“先关掉再塞进去” —— 这个包就是那种塞法。
    """
    root = _app(tmp, {"ok": True, "half": False}, packs=[
        dict(pid="ok", sid="ok", suite="ok_s"),
    ])
    _pack_files(root, "half", BLOCKED_PACK.format(
        pid="half", sid="half", core="primary",
        sources="  - test.c\n  - test.h\n", conf="[]",
        suites="  - name: half_s\n", tail=BLOCKED_TAIL.format(extra="")),
        {"src/test.c": SRC.format(suite="half_s"),
         "src/test.h": "#ifndef HALF_H\n#define HALF_H\n#endif\n"})
    return _expect_error(root, "sources 只接受 .c 文件")


def case_blocked_pack_bad_adaptations(tmp, verbose):
    """adaptations 必须是字符串列表：裸写 `core: secondary` 会被解析成映射。"""
    root = _app(tmp, {"ok": True, "half": False}, packs=[
        dict(pid="ok", sid="ok", suite="ok_s"),
    ])
    _pack_files(root, "half", BLOCKED_PACK.format(
        pid="half", sid="half", core="primary",
        sources="  - test.c\n", conf="[]",
        suites="  - name: half_s\n",
        tail=BLOCKED_TAIL.format(
            extra="adaptations:\n"
                  "  - 迁移核改动：厂家工程编在 cpu1，本包声明 core: secondary（cpu2）\n")),
        {"src/test.c": SRC.format(suite="half_s")})
    return _expect_error(root, "adaptations[] 必须是字符串")


def case_blocked_pack_missing_file(tmp, verbose):
    """缺文件 / 扩展名不对：blocked 与 ready+false 都要拦。"""
    root = _app(tmp, {"ok": True, "half": False}, packs=[
        dict(pid="ok", sid="ok", suite="ok_s"),
    ])
    src = {"src/test.c": SRC.format(suite="half_s")}
    _pack_files(root, "half", BLOCKED_PACK.format(
        pid="half", sid="half", core="primary",
        sources="  - test.c\n  - gone.c\n", conf="[]",
        suites="  - name: half_s\n", tail=BLOCKED_TAIL.format(extra="")), src)
    problem = _expect_error(root, "指向的文件不存在")
    if problem:
        return problem
    # 第二层：扩展名不对（conf 里放 .txt）—— false 不能成为豁免理由。
    _pack_files(root, "half", BLOCKED_PACK.format(
        pid="half", sid="half", core="primary",
        sources="  - test.c\n", conf="[conf/half.txt]",
        suites="  - name: half_s\n", tail=READY_TAIL.format(extra="")),
        dict(src, **{"conf/half.txt": "CONFIG_X=y\n"}))
    return _expect_error(root, "conf 只接受 .conf 文件")


def case_blocked_pack_semantics_ok(tmp, verbose):
    """合法 blocked 包的条件套件/服务半边无套件不该阻塞 check-all。

    这三个语义缺口正好是 blocked 的原因（写在 blocked_reason 里）：
      * half_macro：声明了套件，但源码里根本没有 ZTEST_SUITE；
      * half_login：有 ZTEST_SUITE 但用例由宏在构建期生成，静态枚举为空；
      * secondary：套件限定到 primary，次核实例化后一个套件都不剩。
    它们都是 semantic 层的事 —— false 的 blocked 包不该因此变成 schema 失败。
    """
    root = _app(tmp, {"ok": True, "half": False}, packs=[
        dict(pid="ok", sid="ok", suite="ok_s"),
    ])
    _pack_files(root, "half", BLOCKED_PACK.format(
        pid="half", sid="half",
        core="\n  - primary\n  - secondary",
        sources="  - test.c\n", conf="[]",
        suites="  - name: half_login\n    cores:\n      - primary\n"
               "  - name: half_macro\n",
        tail=BLOCKED_TAIL.format(extra="")),
        {"src/test.c": "#include <ztest.h>\n\n"
                       "ZTEST_SUITE(half_login, NULL, NULL, NULL, NULL, NULL);\n"})
    plan, diag = _plan(root)
    if plan is None:
        return "合法 blocked 包的语义缺口不该阻塞 check-all：%s" % diag.errors
    for cpu in ("cpu1", "cpu2"):
        ids = [p["id"] for p in plan["plans"][cpu]["packs"]]
        if "half" in ids:
            return "%s 计划被 blocked 包污染：%s" % (cpu, ids)
    if [p["id"] for p in plan["plans"]["cpu1"]["packs"]] != ["ok"]:
        return "cpu1 计划不对：%s" % [p["id"] for p in plan["plans"]["cpu1"]["packs"]]
    layers = plan["summary"]["inventory"]["layers"]
    if "half" not in layers["basic"] or "half" in layers["semantic"]:
        return "层账目不对（half 应在 basic、不在 semantic）：%s" % layers
    if plan["summary"]["cores"]["cpu1"]["suites"] != 1:
        return "blocked 包的套件被算进摘要：%s" % plan["summary"]["cores"]["cpu1"]
    return None


def case_empty_cpu2(tmp, verbose):
    """没有 cpu2 测试时仍要产出最小服务计划。"""
    root = _app(tmp, {"trng": True}, packs=[
        dict(pid="trng", sid="trng", suite="trng1"),
    ])
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    cpu2 = plan["plans"]["cpu2"]
    if cpu2["packs"] or cpu2["srcs"] or cpu2["peer_expect"]:
        return "cpu2 应是最小服务计划：%s" % cpu2["packs"]
    return None


def case_emit_stable(tmp, verbose):
    root = _app(tmp, {"trng": True}, packs=[
        dict(pid="trng", sid="trng", suite="trng1"),
    ])
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    out = os.path.join(tmp, "gen")
    first = generate.emit(plan, out)
    stamp = {}
    for cpu, items in first.items():
        for key, path in items.items():
            stamp[path] = os.stat(path).st_mtime_ns
    again = generate.emit(plan, out)
    for cpu, items in again.items():
        for key, path in items.items():
            if os.stat(path).st_mtime_ns != stamp[path]:
                return "内容未变却重写了 %s" % path
    cdir = generate.core_dir(out, "selftest", "cpu1")
    for name in ("plan.cmake", "itest_pair_identity.h", "manifest.json"):
        if not os.path.isfile(os.path.join(cdir, name)):
            return "缺少产物 %s" % name
    for name in ("itest_catalog.h", "summary.json"):
        if not os.path.isfile(os.path.join(out, "selftest", name)):
            return "缺少应用级产物 %s" % name
    # 旧的五张表不能再产出：它们已经没有任何消费者，留着就是第二真值源。
    for stale in ("itest_cases.h", "itest_logical.h", "itest_fold.h",
                  "itest_commands.h", "itest_peer_expect.h"):
        if os.path.exists(os.path.join(out, "selftest", stale)):
            return "废弃产物仍然存在：%s" % stale
    with open(os.path.join(out, "selftest", "itest_catalog.h"),
              encoding="utf-8") as fh:
        text = fh.read()
    if "#define ITEST_CATALOG_CASE_COUNT 1" not in text:
        return "catalog case 行数不对：%s" % text
    if "#define ITEST_CATALOG_GROUP_COUNT 1" not in text:
        return "catalog 父组行数不对：%s" % text
    # 单用例套件（源码里就一个 ZTEST）的 token 归一化为 "*"，与运行期
    # itest_casecap 的规则一致；flags = synthetic(0x02) | fullmatch(0x08)
    # —— 一行就覆盖了该套件全部真实用例，drive=0。最后一列是所属逻辑
    # case 的组内键（自动聚合时 = 套件名或 套件/用例）。
    if '"trng1", "*", "safe", 0x02u, "")' in text:
        return "catalog case 行还带着旧的 flags/key（没有 fullmatch）：%s" % text
    if '"trng1", "*", "safe", 0x0au, "trng1")' not in text:
        return "catalog case 行内容不对：%s" % text
    # 父组行：label/command 都是 selection_id，pack 是成员包串（不是套件名），
    # suites 才是组内套件 —— 这就是“只有父组可执行”的落盘形态。
    if 'X(0u, "trng", "trng", "trng", "trng1", 120000u, "")' not in text:
        return "父组行内容不对：%s" % text
    return None


def case_case_table_identity(tmp, verbose):
    """逐 case 权威表：稳定 case_id、不用链接序号、两核不撞号、drive 列。"""
    root = _app(tmp, {"trng": True, "i3c": True}, packs=[
        dict(pid="trng", sid="trng", suite="trng1"),
        dict(pid="i3c_controller", sid="i3c", suite="i3c", core="primary",
             peer=dict(role="primary", protocol="i3c_dual", version=1)),
        dict(pid="i3c_target", sid="i3c", suite="write_8", core="secondary",
             dispatch="true",
             peer=dict(role="secondary", protocol="i3c_dual", version=1)),
    ])
    plan_a, diag = _plan(root)
    if plan_a is None:
        return "校验失败：%s" % diag.errors

    # 同一棵源树重算一次：case_id 必须逐条相同（它是身份的哈希，不是序号）。
    plan_b, _ = _plan(root)
    ids_a = [c["case_id"] for c in plan_a["case_table"]]
    ids_b = [c["case_id"] for c in plan_b["case_table"]]
    if ids_a != ids_b:
        return "两次装配算出的 case_id 不一致：%s / %s" % (ids_a, ids_b)
    if len(set(ids_a)) != len(ids_a):
        return "case_id 有重复：%s" % ids_a

    by_key = {(c["core"], c["suite"]): c for c in plan_a["case_table"]}
    ctrl = by_key.get(("cpu1", "i3c"))
    tgt = by_key.get(("cpu2", "write_8"))
    if ctrl is None or tgt is None:
        return "case 表缺行：%s" % list(by_key)
    if ctrl["case_id"] == tgt["case_id"]:
        return "两核同名套件算出了同一个 id"
    if ctrl["canonical"] != "selftest/cpu1/i3c/*":
        return "规范身份串不对：%s" % ctrl["canonical"]
    if ctrl["drive"] is not True:
        return "controller 套件应标为 drive（它才是触发 target 的那一方）"
    if ctrl["dispatch"] or tgt["drive"]:
        return "dispatch/drive 列被搞反了：%s / %s" % (ctrl, tgt)
    if not tgt["dispatch"]:
        return "target 套件应标为 dispatch"
    return None


# ------------------------------------------------------------ 三级 catalog
#
# 父组（selection_id，唯一可执行单元）/ 逻辑 case / 执行端。这一节钉住三件事：
#   1. 父组只按 selection_id 聚合 —— 多包同 id 是一个父组，成员包与预算都
#      完整；套件名、display 都不参与分组，所以产物里不可能出现“套件短名”
#      或“单 case”执行入口；
#   2. 组内 case 的粒度只由**结构事实**决定：写了 logical: 就按 protocol_key
#      （I3C），没写就是一条真实 ZTEST 用例一条 —— QSPI / eMMC / TRNG /
#      sec_iwdg / crypto 多套件全部走同一条路径，零名字特判；
#   3. 父组契约可被机器检查：稳定数字 selector、完整执行预算（成员包
#      timeout 之和）、fullmatch 位，以及 CMake 标量/list 的无损序列化。

CATALOG_PACK = """schema: itest-suite/1
id: {pid}
selection_id: {sid}
name: {pid}
command: {pid}
description: selftest 多套件包
core: {core}
sources:
  - test.c
includes:
  - .
conf: []
overlay: []
defines: {defines}
features: []
capabilities: []
suites:
{suites}
execution:
  class: {klass}
  dispatch: {dispatch}
  reset: none
{timeout}dependencies: []
resources: []
budget:
  rom_kb: 4
  ram_kb: 4
  stack_bytes: 1024
  mbox_channels: 0
  shmem_bytes: 0
{tail}"""

PAIR_PEER = """peer:
  role: {role}
  protocol: px_dual
  version: 1
"""

PAIR_LOGICAL = """logical:
  - id: px_k1
    label: px_k1
    category: pair
    protocol: px_dual
    protocol_key: k1
    endpoints:
      - role: controller
        suite: px_ctrl
        tests: [case_a]
      - role: target
        pack: px_tgt
        suite: px_t1
  - id: px_k2
    label: px_k2
    category: pair
    protocol: px_dual
    protocol_key: k2
    endpoints:
      - role: controller
        suite: px_ctrl
        tests: [case_b]
      - role: target
        pack: px_tgt
        suite: px_t2
"""


def _suite_block(suites):
    """套件声明块：元素可以是 "name" 或 ("name", "display")。"""
    out = []
    for item in suites:
        name, display = (item, None) if isinstance(item, str) else item
        out.append("  - name: %s\n" % name)
        if display:
            out.append("    display: %s\n" % display)
    return "".join(out)


def _ztest_src(specs):
    """specs = [(suite, [case...]), ...]：用例名就是权威 case 表的来源。"""
    out = ["#include <ztest.h>\n\n"]
    for name, _ in specs:
        out.append("ZTEST_SUITE(%s, NULL, NULL, NULL, NULL, NULL);\n" % name)
    out.append("\n")
    for name, cases in specs:
        for case in cases:
            out.append("ZTEST(%s, %s) { zassert_true(1); }\n" % (name, case))
    return "".join(out)


def _multi_pack(root, pid, sid, suites, source, core="primary", klass="safe",
                dispatch="false", timeout=None, defines="[]", tail=""):
    """手写一个多套件包（"完全手写" 的 suite.yaml + 真实 ZTEST 源码）。"""
    body = CATALOG_PACK.format(
        pid=pid, sid=sid, core=core, klass=klass, dispatch=dispatch,
        defines=defines, suites=_suite_block(suites),
        # timeout=0 是非法值，必须先写进声明才会被校验拒绝：用 is not None
        # 判断，别让 0 被当成“没写”。
        timeout=("  timeout_ms: %d\n" % timeout) if timeout is not None else "",
        tail=tail)
    return _pack_files(root, pid, body, {"src/test.c": source})


def _emit_plan(root, out):
    """校验 + 生成（含 catalog），返回 (plan, problem)。"""
    plan, diag = _plan(root)
    if plan is None:
        return None, "校验失败：%s" % diag.errors
    generate.emit(plan, out, tables=True)
    return plan, None


def _read_catalog(out):
    with open(os.path.join(out, "selftest", "itest_catalog.h"),
              encoding="utf-8") as fh:
        return fh.read()


def _catalog_table(text, name):
    """取出某张 X 表的行（去掉行首缩进与行尾续行符）。"""
    head = "#define ITEST_CATALOG_%s(X) \\" % name
    if head not in text:
        return []
    rest = text[text.index(head):]
    nxt = rest.find("#define ITEST_CATALOG_", len(head))
    body = rest if nxt < 0 else rest[:nxt]
    rows = []
    for line in body.splitlines():
        line = line.strip()
        if not line.startswith("X("):
            continue
        rows.append(line[:-1].strip() if line.endswith("\\") else line)
    return rows


_ZTEST_CASE_RE = re.compile(
    r"(?m)^\s*ZTEST(?:_USER)?\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s*,\s*"
    r"([A-Za-z_][A-Za-z0-9_]*)\s*\)")


def _ztest_cases(pack_dir):
    """从包源码里数真实 ZTEST 用例：{suite: set(case)}。

    这是“按真实用例计数”的独立证据：生成器的逻辑 case 必须与源码里的
    ``ZTEST(suite, case)`` 逐条一致，而不是拿生成器自己的输出自证。
    ``ZTEST_SUITE(...)`` 不会被匹配（ZTEST 后面跟的是 ``_SUITE``，不是括号）。
    """
    found = {}
    # 旧布局是 packs/<id>/src/，平铺布局的源码就在包目录里。
    src = os.path.join(pack_dir, "src")
    if not os.path.isdir(src):
        src = pack_dir
    for dirpath, _, filenames in os.walk(src):
        for name in sorted(filenames):
            if not name.endswith(".c"):
                continue
            with open(os.path.join(dirpath, name), encoding="utf-8") as fh:
                text = fh.read()
            for suite, case in _ZTEST_CASE_RE.findall(text):
                found.setdefault(suite, set()).add(case)
    return found


def _apps_root():
    """apps/itest 的绝对路径（真实应用在这里，不是临时树）。"""
    return os.path.dirname(os.path.dirname(os.path.dirname(
        os.path.dirname(os.path.abspath(__file__)))))


def _real_app_projection(tmp, name):
    """真实应用的只读投影：真实 cpu1/cpu2 与 platform.yaml 软链到临时根。

    为什么需要它：真实应用的装配清单（packs.cmake）是**产品选择面**，可以与
    “这一次能不能一次装完”无关 —— 全量装配会因互斥资源/预算/overlay 守卫失败。
    那是产品选择面的真实状态，不是本用例的断言对象。

    包目录就是真实的 ``cpuN/src/test_<id>/``（源码、套件、预算、平台常量都是
    真的），只是装配清单由调用方直接以 selected_packs 给出，不落任何文件。
    """
    app = os.path.join(_apps_root(), "driver_test")
    root = os.path.join(tmp, name)
    os.makedirs(root, exist_ok=True)
    for item in ("cpu1", "cpu2", "platform.yaml", "resources.yaml"):
        link = os.path.join(root, item)
        if os.path.lexists(link):
            continue
        src = os.path.join(app, item)
        if os.path.exists(src):
            os.symlink(src, link)
    return root


def case_parent_mapping(tmp, verbose):
    """父组映射：每个包只属于一个父组，下标连续，label 就是 selection_id。"""
    root = _app(tmp, {"grp_b": True, "grp_a": True, "off_one": False})
    _multi_pack(root, "a_dev", "grp_a", ["s_a1", "s_a2"],
                _ztest_src([("s_a1", ["c1"]), ("s_a2", ["c1"])]))
    _multi_pack(root, "b_dev", "grp_b", ["s_b1"],
                _ztest_src([("s_b1", ["c1"])]))
    _multi_pack(root, "b_aux", "grp_b", ["s_b2"],
                _ztest_src([("s_b2", ["c1"])]))
    _multi_pack(root, "off_dev", "off_one", ["s_off"],
                _ztest_src([("s_off", ["c1"])]))
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    parents = plan["logical"]
    if sorted(p["selection_id"] for p in parents) != ["grp_a", "grp_b"]:
        return "父组集合应是 selection.json 里启用的两项：%s" % [
            p["selection_id"] for p in parents]
    for i, p in enumerate(parents):
        if p["index"] != i:
            return "父组下标必须连续：%s 的下标是 %s" % (p["selection_id"],
                                                          p["index"])
        if p["label"] != p["selection_id"]:
            return "父组 label 必须是 selection_id：%s / %s" % (
                p["label"], p["selection_id"])
        if p["selector"] != model._parent_selector(p["selection_id"]):
            return "%s 的 selector 不是稳定值：0x%04x" % (
                p["selection_id"], p["selector"])
        if p["budget_ms"] != sum(p["timeouts"]):
            return "%s 的预算不是成员包 timeout 之和：%s != %s" % (
                p["selection_id"], p["budget_ms"], p["timeouts"])
        if not p["logical"]:
            return "父组 %s 没有任何逻辑 case" % p["selection_id"]
        keys = [lg["key"] for lg in p["logical"]]
        if len(keys) != len(set(keys)):
            return "父组 %s 内的 case 键重复：%s" % (p["selection_id"], keys)
    owner = {}
    for p in parents:
        for pid in p["packs"]:
            if pid in owner:
                return "包 %s 同时属于 %s 与 %s 两个父组" % (
                    pid, owner[pid], p["selection_id"])
            owner[pid] = p["selection_id"]
    want = {"a_dev": "grp_a", "b_dev": "grp_b", "b_aux": "grp_b"}
    if owner != want:
        return "包到父组的映射不对：%s != %s" % (owner, want)
    if "off_one" in [p["selection_id"] for p in parents]:
        return "selection=false 的项仍占了一个父组"
    return None


def case_real_ztest_counts(tmp, verbose):
    """真实 driver_test：父组映射完整，计数与源码 ZTEST 宏逐条对齐。"""
    app = os.path.join(_apps_root(), "driver_test")
    if not os.path.isfile(os.path.join(app, "packs.cmake")):
        return "找不到真实应用：%s" % app
    # 不对“产品清单能不能一次装完”做前提：清单是产品交付物，全选时资源/预算/
    # overlay 守卫本来就该报错。本用例只对账“真实包的 ZTEST 计数 == 逻辑 case
    # 计数”，所以用只读投影 + 临时装配清单：只打开下面真正被断言的 i3c 与
    # qspi_flash。
    packs = ["i3c_controller", "i3c_target", "qspi_flash"]
    root = _real_app_projection(tmp, "real_counts")
    diag = model.Diagnostics()
    plan = model.build_app_plan(root, "driver_test", diag,
                               selected_packs=packs)
    if plan is None:
        return "真实 driver_test（独立临时选择）校验失败：%s" % diag.errors
    summary = plan["summary"]["logical"]
    parents = plan["logical"]
    if summary["parents"] != len(parents) or summary["groups"] != len(parents):
        return "父组数与 summary 不一致：%s / %s" % (summary["parents"],
                                                    summary["groups"])
    if len(plan["case_table"]) != summary["endpoints"]:
        return "执行端行数与 summary 不一致：%s != %s" % (
            len(plan["case_table"]), summary["endpoints"])
    built = {x["pack_id"] for core in ("cpu1", "cpu2")
             for x in plan["plans"][core]["packs"]}
    owner = {pid for p in parents for pid in p["packs"]}
    if built != owner:
        return "装配的包与父组成员包不一致：多 %s / 少 %s" % (
            sorted(built - owner), sorted(owner - built))
    if {p["selection_id"] for p in parents} != set(
            plan["selection"]["enabled"]):
        return "父组集合与装配清单的 enabled 不一致"
    by_sid = {p["selection_id"]: p for p in parents}

    # I3C：整组双端 34 条逻辑 case（controller 驱动 target 的 34 个被动套件）。
    i3c = by_sid.get("i3c")
    if i3c is None:
        return "真实应用里没有 i3c 父组"
    if sorted(i3c["packs"]) != ["i3c_controller", "i3c_target"]:
        return "I3C 父组成员包不对：%s" % i3c["packs"]
    if len(i3c["logical"]) != 34:
        return "I3C 整组应有 34 条逻辑 case，实际 %d" % len(i3c["logical"])
    if sum(len(lg["endpoints"]) for lg in i3c["logical"]) != 68:
        return "I3C 每条逻辑 case 都是双端，端点总数应为 68"

    # QSPI：四套件按真实 ZTEST 用例聚合（8/10/10/6 = 34），一条不多一条不少。
    qspi = by_sid.get("qspi_flash")
    if qspi is None:
        return "真实应用里没有 qspi_flash 父组"
    if qspi["suites"] != ["qspi_flash_id", "qspi_flash_rw",
                          "qspi_flash_stg", "qspi_flash_calib"]:
        return "QSPI 父组的套件不是四个真实 suite：%s" % qspi["suites"]
    qspi_dir = model.scan_pack_dirs(app).get("qspi_flash")
    if not qspi_dir:
        return "真实应用里找不到 qspi_flash 包目录"
    counted = _ztest_cases(qspi_dir)
    per_suite = {name: len(cases) for name, cases in counted.items()}
    want = {"qspi_flash_id": 8, "qspi_flash_rw": 10,
            "qspi_flash_stg": 10, "qspi_flash_calib": 6}
    if per_suite != want:
        return "源码里的 ZTEST 用例数不是 8/10/10/6：%s" % per_suite
    if len(qspi["logical"]) != sum(want.values()):
        return "QSPI 逻辑 case 数应等于源码用例数 %d，实际 %d" % (
            sum(want.values()), len(qspi["logical"]))
    got_keys = {lg["key"] for lg in qspi["logical"]}
    want_keys = {"%s/%s" % (s, c) for s, cases in counted.items()
                 for c in cases}
    if got_keys != want_keys:
        return "QSPI 逻辑 case 与源码 ZTEST 不一致：多 %s / 少 %s" % (
            sorted(got_keys - want_keys), sorted(want_keys - got_keys))
    return None


def case_identifier_tail_newline(tmp, verbose):
    """标识必须整串匹配：尾换行不能靠 Python 的 `$` 混过去。"""
    for bad in ("trng\n", "trng\r", "trng\n\n", "Trng", "1trng", "t"):
        if model.ID_RE.match(bad):
            return "非法 selection_id 通过了校验：%r" % bad
    for bad in ("s1\n", "s1\r", "1s", "s-1"):
        if model.SUITE_RE.match(bad):
            return "非法套件名通过了校验：%r" % bad
    if not model.ID_RE.match("trng") or not model.SUITE_RE.match("S_1x"):
        return "合法标识被拒了"

    # selection.json 的键：JSON 里的 "trng\\n" 解出来是真换行。
    problem = _expect_error(_app(tmp, {"trng\n": True}), "必须是 selection_id")
    if problem:
        return problem

    # suite.yaml 的 selection_id：YAML 的 "...\\n" 同样解出真换行。这里直接
    # 走包级校验（装配阶段会因为 selection_id 对不上而根本进不到这一步）。
    root2 = _app(os.path.join(tmp, "sid"), {"pn": True})
    _multi_pack(root2, "pn", r'"pn\n"', ["s1"], _ztest_src([("s1", ["c1"])]))
    diag2 = model.Diagnostics()
    model.load_pack(root2, "pn", diag2)
    blob = "\n".join(diag2.errors)
    if "selection_id 必须匹配" not in blob:
        return "包级校验没指出 selection_id 非法：%s" % blob

    # 套件名：尾换行会让“生成期登记的名字”与“运行期 shell 敲的名字”不是同一个。
    root3 = _app(os.path.join(tmp, "suite"), {"pn": True})
    _multi_pack(root3, "pn", "pn", [r'"s1\n"'],
                _ztest_src([("s1", ["c1"])]))
    return _expect_error(root3, "套件名")


def case_parent_catalog(tmp, verbose):
    """父组 = selection_id：多包同 id 合成唯一可执行单元，无单包入口。"""
    root = _app(tmp, {"grp": True})
    _multi_pack(root, "dev_a", "grp", ["s_alpha", "s_beta", "s_gamma"],
                _ztest_src([("s_alpha", ["a1"]), ("s_beta", ["b1", "b2"]),
                            ("s_gamma", ["g1"])]))
    _multi_pack(root, "dev_b", "grp", ["t_delta"],
                _ztest_src([("t_delta", ["d1"])]))
    out = os.path.join(tmp, "gen")
    plan, problem = _emit_plan(root, out)
    if problem:
        return problem
    if len(plan["logical"]) != 1:
        return "两个包同一个 selection_id 应合成一个父组：%s" % [
            p["label"] for p in plan["logical"]]
    p = plan["logical"][0]
    if p["packs"] != ["dev_a", "dev_b"]:
        return "父组成员包不对：%s" % p["packs"]
    if p["budget_ms"] != 240000:
        return "父组预算应是成员包 timeout 之和（120000+120000）：%s" % \
            p["budget_ms"]
    if p["selector"] != model._parent_selector("grp") or p["selector"] == 0:
        return "父组 selector 不是由 selection_id 决定的稳定值：0x%04x" % \
            p["selector"]
    if len(p["logical"]) != 5 or len(plan["logical_cases"]) != 5:
        return "组内逻辑 case 数不对：%s / %s" % (len(p["logical"]),
                                                 len(plan["logical_cases"]))
    got = [1 if lg["fullmatch"] else 0 for lg in p["logical"]]
    if got != [1, 0, 0, 1, 1]:
        return "fullmatch 应按“执行端是否覆盖整个套件”判：%s" % got
    text = _read_catalog(out)
    groups = _catalog_table(text, "GROUPS")
    want = ('X(0u, "grp", "dev_a,dev_b", "grp", '
            '"s_alpha,s_beta,s_gamma,t_delta", 240000u, "")')
    if groups != [want]:
        return "父组行不对：%s != [%r]" % (groups, want)
    parents = _catalog_table(text, "PARENTS")
    want = 'X(0x%04xu, 0u, "grp", "dev_a,dev_b", 240000u, 5u, 5u, 0u)' % \
        p["selector"]
    if parents != [want]:
        return "父组契约行不对：%s != [%r]" % (parents, want)

    # 重排/插入别的选择项：父组下标会变，数字 selector 不能变。
    root2 = _app(os.path.join(tmp, "reordered"), {"aaa": True, "grp": True})
    _multi_pack(root2, "aaa_pack", "aaa", ["z_first"],
                _ztest_src([("z_first", ["c1"])]))
    _multi_pack(root2, "dev_a", "grp", ["s_alpha", "s_beta", "s_gamma"],
                _ztest_src([("s_alpha", ["a1"]), ("s_beta", ["b1", "b2"]),
                            ("s_gamma", ["g1"])]))
    _multi_pack(root2, "dev_b", "grp", ["t_delta"],
                _ztest_src([("t_delta", ["d1"])]))
    plan2, problem = _emit_plan(root2, os.path.join(tmp, "gen2"))
    if problem:
        return "重排后校验失败：%s" % problem
    by_sid = {q["selection_id"]: q for q in plan2["logical"]}
    if by_sid["grp"]["selector"] != p["selector"]:
        return "selector 跟着排列漂移了：0x%04x -> 0x%04x" % (
            p["selector"], by_sid["grp"]["selector"])
    if by_sid["grp"]["budget_ms"] != p["budget_ms"]:
        return "父组预算跟着排列漂移了"
    # 只有父组可执行：产物里不能再有套件短名或单包名的执行入口。
    for bad in ('X(0u, "s_alpha"', 'X(0u, "t_delta"', 'X(0u, "dev_a"'):
        if bad in text:
            return "产物里出现了套件/单包执行入口：%s" % bad
    return None


def case_multi_suite_parent(tmp, verbose):
    """多套件包按真实 ZTEST 用例聚合：零名字特判，display 不切父组。"""
    root = _app(tmp, {"multi": True})
    _multi_pack(root, "multi", "multi",
                [("s_alpha", "alone"), ("s_beta", "alone"),
                 ("s_gamma", "alone")],
                _ztest_src([("s_alpha", ["a1"]), ("s_beta", ["b1", "b2"]),
                            ("s_gamma", ["g1"])]))
    out = os.path.join(tmp, "gen")
    plan, problem = _emit_plan(root, out)
    if problem:
        return problem
    if len(plan["logical"]) != 1:
        return "display: alone 不该把父组切开：%s" % [
            p["label"] for p in plan["logical"]]
    keys = [lg["key"] for lg in plan["logical"][0]["logical"]]
    want = ["s_alpha", "s_beta/b1", "s_beta/b2", "s_gamma"]
    if keys != want:
        return "组内 case 键应按真实用例聚合：%s != %s" % (keys, want)
    text = _read_catalog(out)
    logical = _catalog_table(text, "LOGICAL_CASES")
    want_rows = ['X(0u, 0u, "s_alpha", "single", 1u, 1u, 1u)',
                 'X(1u, 0u, "s_beta/b1", "single", 1u, 1u, 0u)',
                 'X(2u, 0u, "s_beta/b2", "single", 1u, 1u, 0u)',
                 'X(3u, 0u, "s_gamma", "single", 1u, 1u, 1u)']
    if logical != want_rows:
        return "逻辑 case 表不对：%s" % logical
    cases = _catalog_table(text, "CASES")
    got = [c.split(", ")[-1][:-1] for c in cases]
    if got != ['"s_alpha"', '"s_beta/b1"', '"s_beta/b2"', '"s_gamma"']:
        return "执行端行的 key 列应与逻辑 case 键一致：%s" % cases
    groups = _catalog_table(text, "GROUPS")
    want = ('X(0u, "multi", "multi", "multi", '
            '"s_alpha,s_beta,s_gamma", 120000u, "")')
    if groups != [want]:
        return "父组行不对：%s" % groups
    return None


def case_i3c_protocol_key(tmp, verbose):
    """有 logical: 声明时组内 case = protocol_key（I3C 形态），不是套件名。"""
    root = _app(tmp, {"pairx": True})
    _multi_pack(root, "px_ctrl", "pairx", ["px_ctrl"],
                _ztest_src([("px_ctrl", ["case_a", "case_b"])]),
                klass="peer",
                tail=PAIR_PEER.format(role="primary") + PAIR_LOGICAL)
    _multi_pack(root, "px_tgt", "pairx", ["px_t1", "px_t2"],
                _ztest_src([("px_t1", ["only"]), ("px_t2", ["only"])]),
                core="secondary", klass="peer", dispatch="true",
                tail=PAIR_PEER.format(role="secondary"))
    out = os.path.join(tmp, "gen")
    plan, problem = _emit_plan(root, out)
    if problem:
        return problem
    if len(plan["logical"]) != 1:
        return "双端应合成一个父组：%s" % [p["label"] for p in plan["logical"]]
    p = plan["logical"][0]
    if p["packs"] != ["px_ctrl", "px_tgt"] or p["budget_ms"] != 240000:
        return "父组应按两核成员包聚合：%s / %s" % (p["packs"], p["budget_ms"])
    keys = [lg["key"] for lg in p["logical"]]
    if keys != ["k1", "k2"]:
        return "组内 case 应是协议键：%s" % keys
    text = _read_catalog(out)
    if "#define ITEST_CAT_FULLMATCH 0x08u" not in text:
        return "catalog 里没有 fullmatch 位定义"
    groups = _catalog_table(text, "GROUPS")
    want = ('X(0u, "pairx", "px_ctrl,px_tgt", "pairx", '
            '"px_ctrl,px_t1,px_t2", 240000u, "px_dual")')
    if groups != [want]:
        return "父组行不对：%s" % groups
    logical = _catalog_table(text, "LOGICAL_CASES")
    want_rows = ['X(0u, 0u, "k1", "pair", 2u, 2u, 0u)',
                 'X(1u, 0u, "k2", "pair", 2u, 2u, 0u)']
    if logical != want_rows:
        return "逻辑 case 表不对：%s" % logical
    # 驱动侧只覆盖套件的一条用例（没有 fullmatch），被驱动侧整个套件只有
    # 一条用例（dispatch|synthetic|fullmatch）。
    want_rows = ['1u, "px_ctrl", "case_a", "peer", 0x04u, "k1")',
                 '2u, "px_t1", "*", "peer", 0x0bu, "k1")',
                 '1u, "px_ctrl", "case_b", "peer", 0x04u, "k2")',
                 '2u, "px_t2", "*", "peer", 0x0bu, "k2")']
    got = [c.split(", ", 2)[2] for c in _catalog_table(text, "CASES")]
    if got != want_rows:
        return "执行端行不对：%s" % got
    return None


def case_packs_selection_tokens(tmp, verbose):
    """packs.cmake 的 token：包 id 与 selection_id 等价（双核栏一行开关）。

    双核测试单列一栏后，那一栏写的是 selection_id（不在文本层猜包目录，
    CMake 侧扫 suite.yaml 落到各核）。选择面只认一条规则：一个
    selection_id 下的包全有或全无 —— 两种写法必须落到同一个结果；未知
    token 必须报错而不是被默默忽略。
    """
    by_selection = {
        "i2c_pure": ["i2c_pure_controller", "i2c_pure_target"],
        "mbox": ["mbox"],
        "mbox_ctrl": ["mbox_ctrl"],
    }
    diag = model.Diagnostics()
    by_sid = model.selection_from_packs("app", by_selection, ["i2c_pure"], diag)
    if diag.errors:
        return "selection_id token 不该报错：%s" % diag.errors
    if by_sid["enabled"] != ["i2c_pure"]:
        return "selection_id 没展开成整组：%s" % by_sid["enabled"]
    diag = model.Diagnostics()
    by_pid = model.selection_from_packs(
        "app", by_selection, ["i2c_pure_controller", "i2c_pure_target"], diag)
    if diag.errors or by_pid["tests"] != by_sid["tests"]:
        return "包 id 与 selection_id 两种写法结果不一致：%s / %s" % (
            by_pid["tests"], by_sid["tests"])
    diag = model.Diagnostics()
    half = model.selection_from_packs(
        "app", by_selection, ["i2c_pure_target"], diag)
    if diag.errors or half["enabled"] != ["i2c_pure"]:
        return "只给一侧包 id 时没把整组置 true：%s" % half["enabled"]
    diag = model.Diagnostics()
    model.selection_from_packs("app", by_selection, ["no_such_test"], diag)
    if not diag.errors:
        return "未知 token 没有报错（拼错就该当场失败）"
    return None


def case_selection_hash_changes(tmp, verbose):
    root = _app(tmp, {"trng": True, "rtc": True}, packs=[
        dict(pid="trng", sid="trng", suite="trng1"),
        dict(pid="rtc", sid="rtc", suite="rtc1"),
    ])
    plan_a, diag = _plan(root)
    if plan_a is None:
        return "校验失败：%s" % diag.errors
    with open(os.path.join(root, "selection.json"), "w", encoding="utf-8") as fh:
        json.dump({"schema": "itest-selection/1", "app": "selftest",
                   "tests": {"trng": True, "rtc": False}}, fh)
    plan_b, diag = _plan(root)
    if plan_b is None:
        return "改一行后应仍能校验：%s" % diag.errors
    if plan_a["selection_hash"] == plan_b["selection_hash"]:
        return "selection_hash 没跟着选择变"
    return None


def case_app_mismatch(tmp, verbose):
    root = _app(tmp, {"trng": True}, packs=[
        dict(pid="trng", sid="trng", suite="trng1"),
    ])
    with open(os.path.join(root, "selection.json"), "w", encoding="utf-8") as fh:
        json.dump({"schema": "itest-selection/1", "app": "other",
                   "tests": {"trng": True}}, fh)
    return _expect_error(root, "不一致")


# ------------------------------------------- 多核实例化 / 按核归属
# 厂家 itest_crypto 的 mbedtls 套件在两核上编译同一份源码（两个后端），
# itest_slots.h 的 perf 则是逐核列不同的源文件。下面八条把生成器的三个
# 通用能力钉住：core 列表按核实例化、blocked_cores 能否决单核、套件与源码/
# conf 可以按核限定。

SCOPED_PACK = """schema: itest-suite/1
id: perf
selection_id: perf
name: perf
command: perf
description: 逐核源文件
core:
  - primary
  - secondary
sources:
  - shared.c
  - primary/main.c
  - secondary/peer.c
includes:
  - .
conf:
  - conf/primary/p.conf
  - conf/secondary/s.conf
overlay: []
defines: []
features: []
capabilities: []
suites:
  - name: hash
execution:
  class: safe
  dispatch: false
  reset: none
dependencies: []
resources: []
budget:
  rom_kb: 4
  ram_kb: 4
  stack_bytes: 1024
  mbox_channels: 0
  shmem_bytes: 0
"""


def _one_suite_src(name="hash"):
    return ("#include <ztest.h>\n\nZTEST_SUITE(%s, NULL, NULL, NULL, NULL, NULL);\n\n"
            "ZTEST(%s, one)\n{\n\tzassert_true(1);\n}\n" % (name, name))


def case_core_list_two_instances(tmp, verbose):
    """一套源码两核：实例按“包 id + 核”区分，同 command 不冲突。"""
    root = _app(tmp, {"mbedtls": True})
    _pack_files(root, "mbedtls", MULTI_PACK.format(
        pid="mbedtls",
        cores="  - primary\n  - secondary",
        sources="  - test.c",
        suites="  - name: hash",
        extra=""), {"src/test.c": _one_suite_src()})
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    cpu1 = [p["id"] for p in plan["plans"]["cpu1"]["packs"]]
    cpu2 = [p["id"] for p in plan["plans"]["cpu2"]["packs"]]
    if cpu1 != ["mbedtls/primary"]:
        return "cpu1 实例键错：%s" % cpu1
    if cpu2 != ["mbedtls/secondary"]:
        return "cpu2 实例键错：%s" % cpu2
    if len(plan["case_table"]) != 2:
        return "两核各一个套件，case 表应为 2 条：%d" % len(plan["case_table"])
    for cid, cplan in (("cpu1", plan["plans"]["cpu1"]),
                       ("cpu2", plan["plans"]["cpu2"])):
        if cplan["packs"][0]["command"] != "mbedtls":
            return "%s 的 command 错了" % cid
        if cplan["packs"][0]["pack_id"] != "mbedtls":
            return "%s 的 pack_id 应该是目录名" % cid
    return None


def case_blocked_cores(tmp, verbose):
    """blocked_cores 里的核不进计划，但必须说清楚原因。"""
    root = _app(tmp, {"mbedtls": True})
    _pack_files(root, "mbedtls", MULTI_PACK.format(
        pid="mbedtls",
        cores="  - primary\n  - secondary",
        sources="  - test.c",
        suites="  - name: hash",
        extra="blocked_cores:\n  - core: secondary\n    reason: CPU2 没有本地 OTBN\n"),
        {"src/test.c": _one_suite_src()})
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    cpu2 = [p["id"] for p in plan["plans"]["cpu2"]["packs"]]
    if cpu2:
        return "blocked 的次核不该进计划：%s" % cpu2
    if [p["id"] for p in plan["plans"]["cpu1"]["packs"]] != ["mbedtls/primary"]:
        return "主核实例丢了：%s" % plan["plans"]["cpu1"]["packs"]
    if not any("CPU2 没有本地 OTBN" in w for w in diag.warnings):
        return "blocked 原因没有作为 warn 暴露：%s" % diag.warnings
    blocked = plan["plans"]["cpu1"]["packs"][0]["blocked_cores"]
    if [b["core"] for b in blocked] != ["secondary"]:
        return "计划里的 blocked_cores 没带上：%s" % blocked
    return None


def case_blocked_cores_all(tmp, verbose):
    """每个核都被挡住 = 这一行应该写 status: blocked，而不是“能装但一核不装”。"""
    root = _app(tmp, {"mbedtls": True})
    _pack_files(root, "mbedtls", MULTI_PACK.format(
        pid="mbedtls",
        cores="  - primary\n  - secondary",
        sources="  - test.c",
        suites="  - name: hash",
        extra="blocked_cores:\n  - core: primary\n    reason: a\n"
              "  - core: secondary\n    reason: b\n"),
        {"src/test.c": _one_suite_src()})
    return _expect_error(root, "每个核都被 blocked_cores 挡住")


def case_blocked_cores_no_reason(tmp, verbose):
    root = _app(tmp, {"mbedtls": True})
    _pack_files(root, "mbedtls", MULTI_PACK.format(
        pid="mbedtls",
        cores="  - primary\n  - secondary",
        sources="  - test.c",
        suites="  - name: hash",
        extra="blocked_cores:\n  - core: secondary\n"),
        {"src/test.c": _one_suite_src()})
    return _expect_error(root, "reason 不能为空")


def case_suite_cores_scope(tmp, verbose):
    """同一个源文件在两核上被 Kconfig 截断：套件可以只在某核存在。"""
    root = _app(tmp, {"mbedtls": True})
    _pack_files(root, "mbedtls", MULTI_PACK.format(
        pid="mbedtls",
        cores="  - primary\n  - secondary",
        sources="  - test.c",
        suites="  - name: hash\n  - name: pointops\n    cores:\n      - secondary",
        extra=""), {"src/test.c": TWO_SUITES_SRC})
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    names = {cid: [s["name"] for s in plan["plans"][cid]["packs"][0]["suites"]]
             for cid in ("cpu1", "cpu2")}
    if names["cpu1"] != ["hash"]:
        return "cpu1 不该有 pointops：%s" % names
    if names["cpu2"] != ["hash", "pointops"]:
        return "cpu2 应有两个套件：%s" % names
    if len(plan["case_table"]) != 3:
        return "case 表应为 1+2=3 条：%d" % len(plan["case_table"])
    return None


def case_suite_cores_undeclared(tmp, verbose):
    root = _app(tmp, {"mbedtls": True})
    _pack_files(root, "mbedtls", MULTI_PACK.format(
        pid="mbedtls",
        cores="  - primary",
        sources="  - test.c",
        suites="  - name: hash\n    cores:\n      - secondary",
        extra=""), {"src/test.c": _one_suite_src()})
    return _expect_error(root, "不在 core 清单")


def case_scoped_src_and_conf(tmp, verbose):
    """src/<角色>/ 与 conf/<角色>/ 只归那个核，其余两核共享。"""
    root = _app(tmp, {"perf": True})
    _pack_files(root, "perf", SCOPED_PACK, {
        "src/shared.c": "",
        "src/primary/main.c": _one_suite_src(),
        "src/secondary/peer.c": "",
        "conf/primary/p.conf": "CONFIG_A=y\n",
        "conf/secondary/s.conf": "CONFIG_B=y\n",
    })
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    cpu1, cpu2 = plan["plans"]["cpu1"], plan["plans"]["cpu2"]
    c1 = [os.path.basename(p) for p in cpu1["confs"]]
    c2 = [os.path.basename(p) for p in cpu2["confs"]]
    if c1 != ["p.conf"]:
        return "cpu1 拿到了错核的 conf：%s" % c1
    if c2 != ["s.conf"]:
        return "cpu2 拿到了错核的 conf：%s" % c2
    s1 = [os.path.basename(p) for p in cpu1["srcs"]]
    s2 = [os.path.basename(p) for p in cpu2["srcs"]]
    if "shared.c" not in s1 or "main.c" not in s1 or "peer.c" in s1:
        return "cpu1 的源文件集合错：%s" % s1
    if "shared.c" not in s2 or "peer.c" not in s2 or "main.c" in s2:
        return "cpu2 的源文件集合错：%s" % s2
    return None


def case_core_without_sources(tmp, verbose):
    """sources 全被某核限定走：该核实例为空，必须在校验期拒绝。"""
    root = _app(tmp, {"mbedtls": True})
    _pack_files(root, "mbedtls", MULTI_PACK.format(
        pid="mbedtls",
        cores="  - primary\n  - secondary",
        sources="  - primary/only.c",
        suites="  - name: hash",
        extra=""), {"src/primary/only.c": _one_suite_src()})
    return _expect_error(root, "没有任何源文件")


# ------------------------------------------- 真实注册集合（构建期机制）
#
# 权威表必须是“镜像里真正注册了什么”，不能靠静态扫描凑。下面三条把这条机制
# 钉住：
#   * 宏生成的用例（转发宏形参 ≥ 3）静态枚举也必须全部枚举到 —— 这就是
#     driver_test i3c 表格 27 / 真实 34 里漏掉的那 7 条；
#   * 条件编译把整套件排掉时（crypto_test 的 thread），声明与真实登记不符
#     必须 FATAL，不能“差不多就行”；
#   * 生成表与最终 ELF 的逐名比对：少一条、多一条都拦下来，且单用例套件的
#     token 归一化（"*"）不能让比对误报。

MACRO_CASE_SRC = """#include <ztest.h>

ZTEST_SUITE(i3c, NULL, NULL, NULL, NULL, NULL);

#define WRITE_STOP_READ_TEST(id, name, len) ZTEST(i3c, name)
#define READ_UNDERRUN_TEST(id, name, short_len, read_len) ZTEST(i3c, name)

WRITE_STOP_READ_TEST(1, write_stop_read_1, 1)
WRITE_STOP_READ_TEST(15, write_stop_read_15, 15)
WRITE_STOP_READ_TEST(16, write_stop_read_16, 16)
WRITE_STOP_READ_TEST(17, write_stop_read_17, 17)
WRITE_STOP_READ_TEST(32, write_stop_read_32, 32)
READ_UNDERRUN_TEST(1, read_underrun_16_32, 16, 32)
READ_UNDERRUN_TEST(2, read_underrun_8_16, 8, 16)
"""

MACRO_CASE_WANT = sorted([
    "write_stop_read_1", "write_stop_read_15", "write_stop_read_16",
    "write_stop_read_17", "write_stop_read_32",
    "read_underrun_16_32", "read_underrun_8_16"])


def case_macro_generated_cases(tmp, verbose):
    """转发宏形参个数不限：3 参/4 参宏生成的用例一条都不能漏。

    旧版 `WRAP_DEFINE_RE` 只认 1~2 个形参，i3c 的 `WRITE_STOP_READ_TEST(id,
    name, len)` 与 `READ_UNDERRUN_TEST(id, name, short_len, read_len)` 被整
    段跳过 —— 表格 27 条、真实 ELF 34 条。这里把 7 条原样钉住：多一条少一条
    都算失败，不依赖 I3C 套件的任何硬编码。
    """
    root = _app(tmp, {"i3c": True})
    _pack_files(root, "i3c", MULTI_PACK.format(
        pid="i3c",
        cores="  - primary",
        sources="  - test.c",
        suites="  - name: i3c",
        extra=""), {"src/test.c": MACRO_CASE_SRC})
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    rows = [c for c in plan["case_table"] if c["core"] == "cpu1"]
    got = sorted(c["test"] for c in rows)
    if got != MACRO_CASE_WANT:
        return "宏生成的用例枚不全：得到 %s，期望 %s" % (got, MACRO_CASE_WANT)
    # 多条用例的套件不能归一化成 "*"（只有单用例才归一化）。
    if any(c["synthetic"] for c in rows):
        return "7 条用例的套件被归一化成 '*'：%s" % \
            [c["canonical"] for c in rows]
    return None


COND_SUITE_SRC = """#include <ztest.h>

ZTEST_SUITE(hash, NULL, NULL, NULL, NULL, NULL);

ZTEST(hash, sha256)
{
	zassert_true(1);
}

ZTEST(hash, sha384)
{
	zassert_true(1);
}

ZTEST(hash, sha512)
{
	zassert_true(1);
}

#if defined(CONFIG_THREADING) && defined(CONFIG_MBEDTLS_RSA_LINKEDSEMI_OTBN_ALT)
ZTEST_SUITE(thread, NULL, NULL, NULL, NULL, NULL);

ZTEST(thread, concurrent_hash_ecdsa)
{
	zassert_true(1);
}
#endif
"""

HASH_TESTS = ["sha256", "sha384", "sha512"]



def _assemble_errors(root, regs):
    """跑一次装配，返回错误文本列表。

    校验失败可能是异常（立即中止），也可能是先攒在 diag 里再统一抛 —— 自测
    只关心“错在哪”，两种都归一成一个列表。
    """
    diag = model.Diagnostics()
    try:
        model.build_app_plan(root, "selftest", diag, regs)
    except model.ValidationError as exc:
        return list(exc.errors)
    return list(diag.errors)


def _cond_root(tmp):
    root = _app(tmp, {"mbedtls": True})
    _pack_files(root, "mbedtls", MULTI_PACK.format(
        pid="mbedtls",
        cores="  - primary\n  - secondary",
        sources="  - test.c",
        suites="  - name: hash\n  - name: thread\n    cores:\n      - secondary",
        extra=""), {"src/test.c": COND_SUITE_SRC})
    return root


def case_registration_conditions(tmp, verbose):
    """真实登记才是判据：条件编译掉的套件不能留在声明里。

    三件事一起钉：
      1. 真实登记（primary 只有 hash、secondary 多一个 thread）与 `cores:`
         限定一致时通过，且 case 表用**真实登记名**而不是静态枚举结果；
      2. 声明不限定核（primary 也声称有 thread），真实登记里没有 → FATAL；
      3. 镜像里多注册了一个没声明的套件 → FATAL（不能悄悄留着）。
    """
    root = _cond_root(tmp)
    hash_tests = list(HASH_TESTS)
    thread_tests = ["concurrent_hash_ecdsa"]
    regs = {
        "cpu1": registration.Registration({"hash": hash_tests}, "preproc", "x"),
        "cpu2": registration.Registration(
            {"hash": hash_tests, "thread": thread_tests}, "preproc", "y"),
    }
    diag = model.Diagnostics()
    plan = model.build_app_plan(root, "selftest", diag, regs)
    if plan is None or diag.errors:
        return "真实登记一致时不该失败：%s" % (diag.errors or "plan=None")
    if plan["plans"]["cpu1"].get("registration_source") != "preproc":
        return "计划没标出真实登记来源：%s" % plan["plans"]["cpu1"]
    if plan["plans"]["cpu1"]["own_cases"] != {"hash": hash_tests}:
        return "cpu1 的 own_cases 不是真实登记：%s" % \
            plan["plans"]["cpu1"]["own_cases"]
    cpu2_rows = [c for c in plan["case_table"] if c["core"] == "cpu2"]
    want_canon = ["selftest/cpu2/hash/%s" % t for t in hash_tests] + \
        ["selftest/cpu2/thread/*"]        # thread 只有一条用例，token 归一化为 "*"
    if sorted(c["canonical"] for c in cpu2_rows) != sorted(want_canon):
        return "cpu2 的 case 表没按真实登记生成：%s" % cpu2_rows

    # 声明不限核：primary 也声称有 thread，而真实登记里没有。
    root2 = _app(os.path.join(tmp, "b"), {"mbedtls": True})
    _pack_files(root2, "mbedtls", MULTI_PACK.format(
        pid="mbedtls",
        cores="  - primary\n  - secondary",
        sources="  - test.c",
        suites="  - name: hash\n  - name: thread",
        extra=""), {"src/test.c": COND_SUITE_SRC})
    errs2 = _assemble_errors(root2, regs)
    if not errs2:
        return "primary 断言了未注册的 thread，必须 FATAL"
    if not any("没有注册" in e for e in errs2):
        return "错误文本没说明“声明了但没注册”：%s" % errs2

    # 镜像里多注册了一个没声明的套件。
    regs3 = {
        "cpu1": registration.Registration(
            {"hash": hash_tests, "legacy": ["old_one"]}, "preproc", "z"),
        "cpu2": regs["cpu2"],
    }
    errs3 = _assemble_errors(root, regs3)
    if not errs3:
        return "镜像里多注册了 legacy，必须 FATAL"
    if not any("没声明" in e for e in errs3):
        return "错误文本没说明“注册了但没声明”：%s" % errs3
    return None


def _fake_nm(tmp, lines):
    path = os.path.join(tmp, "fakenm")
    with open(path, "w", encoding="utf-8") as fh:
        fh.write("#!/bin/sh\ncat <<'EOF'\n%s\nEOF\n" % "\n".join(lines))
    os.chmod(path, 0o755)
    return path


def _verify_run(tmp, symbols, verbose):
    """把 emit 出来的表 + 真实登记送给 --verify 的同一个函数，取 (rc, 输出)。"""
    from . import cli                                  # 延迟导入：cli 会 import 本模块
    root = _app(tmp, {"trng": True, "mbedtls": True}, packs=[
        dict(pid="trng", sid="trng", suite="trng1"),
    ])
    _pack_files(root, "mbedtls", MULTI_PACK.format(
        pid="mbedtls",
        cores="  - primary",
        sources="  - test.c",
        suites="  - name: hash",
        extra=""), {"src/test.c": COND_SUITE_SRC})
    plan, diag = _plan(root)
    if plan is None:
        return None, None, "校验失败：%s" % diag.errors
    out = os.path.join(tmp, "gen")
    generate.emit(plan, out)
    # 构建期 --tables 落的“本核真实登记”：trng1 只有一条（表里归一化为 '*'），
    # hash 三条 —— 正是要验证“名字不同但 token 相同不算不一致”的场景。
    reg = registration.Registration(
        {"trng1": ["test_case_1"], "hash": list(HASH_TESTS)}, "preproc", "x")
    rpath = os.path.join(generate.core_dir(out, "selftest", "cpu1"),
                         "registration.json")
    with open(rpath, "w", encoding="utf-8") as fh:
        json.dump(reg.to_doc(app="selftest", cpu="cpu1"), fh)
    elf = os.path.join(tmp, "zephyr.elf")
    with open(elf, "wb") as fh:
        fh.write(b"\x7fELF")
    nm = _fake_nm(tmp, symbols)
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
        rc = cli._run_verify("selftest", "cpu1", out, elf, nm, verbose)
    return rc, buf.getvalue(), None


def case_verify_elf_mismatch(tmp, verbose):
    """生成表 vs 最终 ELF：逐名比对，少一条 / 多一条都必须 FATAL。

    正向（含单用例套件 token 归一化）→ 0；删掉一条真实符号 → 报“缺少用例”；
    多给一条 ELF 符号 → 报“多出用例”。三个断言都走 `--verify` 的真实代码
    路径（只是把 nm 换成打印假符号表的脚本）。
    """
    good = [
        "00000000 T z_ztest_test_node_trng1",
        "00000000 T z_ztest_test_node_hash",
        "00000000 R z_ztest_unit_test__trng1__test_case_1",
        "00000000 R z_ztest_unit_test__hash__sha256",
        "00000000 R z_ztest_unit_test__hash__sha384",
        "00000000 R z_ztest_unit_test__hash__sha512",
    ]
    rc, blob, err = _verify_run(tmp, good, verbose)
    if err:
        return err
    if rc != 0:
        return "逐名一致时必须通过（rc=%d）：\n%s" % (rc, blob)
    if "逐名一致" not in blob:
        return "没打印逐名一致的结论：%s" % blob

    missing = [line for line in good
               if "__hash__sha256" not in line]
    rc, blob, err = _verify_run(_mkdir(os.path.join(tmp, "m1")), missing,
                                verbose)
    if err:
        return err
    if rc == 0 or "缺少用例" not in blob:
        return "ELF 缺一条用例必须报“缺少用例”（rc=%d）：\n%s" % (rc, blob)

    extra = good + ["00000000 R z_ztest_unit_test__hash__sha512_alt_null_params"]
    rc, blob, err = _verify_run(_mkdir(os.path.join(tmp, "m2")), extra, verbose)
    if err:
        return err
    if rc == 0 or "多出用例" not in blob:
        return "ELF 多一条用例必须报“多出用例”（rc=%d）：\n%s" % (rc, blob)
    return None


def _mkdir(path):
    os.makedirs(path, exist_ok=True)
    return path


# ------------------------------------------------- 逐 case 聚合的主机单测

# 这份 C 代码在临时目录里落盘，与 apps/itest/framework/common/itest_res_agg.c
# 一起用主机 gcc 编译并运行。固件里 cpu1 跑的是同一份 agg 代码，所以这
# 十四条断言就是板上行为的直接证据（不依赖 Zephyr，也不需要板子）。
RES_AGG_HARNESS = r'''
/* 逐 case 结果重组/判定的主机自测。只依赖 common/，不碰 Zephyr。 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "itest_res_agg.h"

#define N_CASES 34

static int fails;

#define CHECK(cond, ...)                                                      \
	do {                                                                  \
		if (!(cond)) {                                                \
			printf("  FAIL %s:%d: ", __func__, __LINE__);         \
			printf(__VA_ARGS__);                                  \
			printf("\n");                                          \
			fails++;                                              \
		}                                                             \
	} while (0)

struct rec {
	uint32_t id;
	uint8_t status;
	uint8_t flags;
	uint16_t reason;
};

static struct rec recs[N_CASES];
static struct itest_res_expect expect_tbl[N_CASES];
static const uint32_t run_a = 0x1234ABCDu;

static void prepare(uint8_t status)
{
	for (int i = 0; i < N_CASES; i++) {
		recs[i].id = 0x1000u + (uint32_t)i;
		recs[i].status = status;
		recs[i].flags = 0;
		recs[i].reason = ITEST_RES_R_NONE;
	}
}

static void put_rec(uint8_t *p, const struct rec *r)
{
	itest_res_put_u32(&p[0], r->id);
	p[4] = r->status;
	p[5] = r->flags;
	itest_res_put_u16(&p[6], r->reason);
}

static uint16_t table_crc(void)
{
	uint16_t crc = 0xFFFFu;
	uint8_t buf[ITEST_RES_RECORD_SIZE];

	for (int i = 0; i < N_CASES; i++) {
		put_rec(buf, &recs[i]);
		crc = itest_res_crc16(crc, buf, sizeof(buf));
	}
	return crc;
}

static uint32_t counts_word(void)
{
	uint32_t w = 0;

	for (int i = 0; i < N_CASES; i++) {
		switch (recs[i].status) {
		case ITEST_RES_PASS: w += 1u; break;
		case ITEST_RES_FAIL: w += 1u << 8; break;
		case ITEST_RES_SKIP: w += 1u << 16; break;
		default: w += 1u << 24; break;
		}
	}
	return w;
}

static void mk_begin(struct itest_res_frame *f, uint32_t run, uint16_t n,
		     uint16_t crc, uint32_t counts)
{
	memset(f, 0, sizeof(*f));
	f->magic = ITEST_RES_MAGIC;
	f->type = ITEST_RES_RESULT_BEGIN;
	f->run_id = run;
	f->payload_len = ITEST_RES_PAYLOAD_MAX;
	itest_res_put_u16(&f->payload[0], n);
	itest_res_put_u16(&f->payload[2], crc);
	itest_res_put_u32(&f->payload[4], counts);
	itest_res_frame_seal(f);
}

static void mk_data(struct itest_res_frame *f, uint32_t run, uint16_t seq,
		    int first, int n)
{
	memset(f, 0, sizeof(*f));
	f->magic = ITEST_RES_MAGIC;
	f->type = ITEST_RES_RESULT_DATA;
	f->seq = seq;
	f->run_id = run;
	f->payload_len = (uint16_t)(n * ITEST_RES_RECORD_SIZE);
	for (int i = 0; i < n; i++) {
		put_rec(&f->payload[i * ITEST_RES_RECORD_SIZE], &recs[first + i]);
	}
	itest_res_frame_seal(f);
}

static void mk_end(struct itest_res_frame *f, uint32_t run, uint16_t seq,
		   uint16_t n, uint16_t crc, uint32_t counts)
{
	memset(f, 0, sizeof(*f));
	f->magic = ITEST_RES_MAGIC;
	f->type = ITEST_RES_RESULT_END;
	f->seq = seq;
	f->run_id = run;
	f->payload_len = ITEST_RES_PAYLOAD_MAX;
	itest_res_put_u16(&f->payload[0], n);
	itest_res_put_u16(&f->payload[2], crc);
	itest_res_put_u32(&f->payload[4], counts);
	itest_res_frame_seal(f);
}

static void setup(struct itest_res_agg *a, uint32_t run)
{
	struct itest_res_agg_cfg cfg;

	cfg.expect = expect_tbl;
	cfg.expect_count = N_CASES;
	cfg.run_id = run;
	itest_res_agg_init(a, &cfg);
	itest_res_agg_note_identity(a, true, ITEST_RES_PROTO_VERSION);
}

/* 把整张表喂给 agg。
 *   run        帧里的 run_id
 *   skip_frame 丢掉第几个 DATA 帧（-1 = 不丢）
 *   bad_frame  第几个 DATA 帧在封帧之后被改坏（-1 = 不坏）
 *   bad_end    END 里的全表 CRC 写成错的
 */
static int feed(struct itest_res_agg *a, uint32_t run, int skip_frame,
		int bad_frame, int bad_end)
{
	struct itest_res_frame f;
	uint16_t seq = 0;
	int frame = 0;
	int rc;

	mk_begin(&f, run, N_CASES, table_crc(), counts_word());
	rc = itest_res_agg_begin(a, &f);
	if (rc != 0) {
		return rc;
	}
	for (int i = 0; i < N_CASES; i += ITEST_RES_CASES_PER_FRAME) {
		int n = (N_CASES - i > ITEST_RES_CASES_PER_FRAME)
				? ITEST_RES_CASES_PER_FRAME : (N_CASES - i);
		int idx = frame++;

		if (idx == skip_frame) {
			continue; /* 缺片：序号直接跳过去 */
		}
		mk_data(&f, run, ++seq, i, n);
		if (idx == bad_frame) {
			f.payload[0] ^= 0xFFu; /* 封帧后改内容：整帧 CRC 已对不上 */
		}
		rc = itest_res_agg_data(a, &f);
		if (rc != 0) {
			return rc;
		}
	}
	mk_end(&f, run, ++seq, N_CASES,
	       (uint16_t)(table_crc() ^ (bad_end ? 0x5A5Au : 0u)), counts_word());
	return itest_res_agg_end(a, &f);
}

/* 1. 正常 34 项 */
static void t_full_34(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;

	prepare(ITEST_RES_PASS);
	setup(&a, run_a);
	CHECK(feed(&a, run_a, -1, -1, 0) == 0, "整表应该被收下");
	itest_res_agg_report(&a, &r);
	CHECK(r.received == N_CASES, "received=%u", r.received);
	CHECK(r.transport_ok, "搬运应该完整");
	CHECK(r.counts[ITEST_RES_PASS] == N_CASES, "pass=%u",
	      r.counts[ITEST_RES_PASS]);
	CHECK(r.verdict == ITEST_RES_VERDICT_PASS, "verdict=%u", r.verdict);
}

/* 2. 零项：ACK 回了、搬运也“完整”，但一条用例也没跑 */
static void t_zero(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;
	struct itest_res_frame f;

	prepare(ITEST_RES_PASS);
	setup(&a, run_a);
	mk_begin(&f, run_a, 0, 0xFFFFu, 0);
	CHECK(itest_res_agg_begin(&a, &f) == 0, "BEGIN(0) 应该被收下");
	mk_end(&f, run_a, 1, 0, 0xFFFFu, 0);
	CHECK(itest_res_agg_end(&a, &f) == 0, "END(0) 应该被收下");
	itest_res_agg_report(&a, &r);
	CHECK(r.transport_ok, "空表也是搬完整的");
	CHECK(r.verdict == ITEST_RES_VERDICT_INCOMPLETE, "零执行不能报 PASS");
	CHECK(r.reason == ITEST_RES_R_ZERO_CASE, "reason=%u", r.reason);
}

/* 3. 全 SKIP：没有一条功能结论 */
static void t_all_skip(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;

	prepare(ITEST_RES_SKIP);
	setup(&a, run_a);
	CHECK(feed(&a, run_a, -1, -1, 0) == 0, "整表应该被收下");
	itest_res_agg_report(&a, &r);
	CHECK(r.transport_ok, "搬运应该完整");
	CHECK(r.counts[ITEST_RES_SKIP] == N_CASES, "skip=%u",
	      r.counts[ITEST_RES_SKIP]);
	CHECK(r.verdict == ITEST_RES_VERDICT_INCOMPLETE, "全 SKIP 不能报 PASS");
	CHECK(r.reason == ITEST_RES_R_SKIPPED, "reason=%u", r.reason);
}

/* 4. 缺片 */
static void t_missing_slice(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;

	prepare(ITEST_RES_PASS);
	setup(&a, run_a);
	CHECK(feed(&a, run_a, 2, -1, 0) == 0, "缺一片不会让 agg 当场报错");
	itest_res_agg_report(&a, &r);
	CHECK(!r.transport_ok, "缺片必须让 transport 失败");
	CHECK(r.missing == 2, "missing=%u", r.missing);
	CHECK(r.verdict == ITEST_RES_VERDICT_INCOMPLETE, "缺片不能报 PASS");
}

/* 5. 重复片（同一条 case_id 出现两次） */
static void t_duplicate(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;

	prepare(ITEST_RES_PASS);
	recs[3].id = recs[2].id;
	setup(&a, run_a);
	CHECK(feed(&a, run_a, -1, -1, 0) == -EEXIST, "重条应该被拒收");
	itest_res_agg_report(&a, &r);
	CHECK(r.duplicate == 1, "duplicate=%u", r.duplicate);
	CHECK(r.verdict == ITEST_RES_VERDICT_INCOMPLETE, "重复不能报 PASS");
}

/* 6. CRC 错（整帧被改坏） */
static void t_bad_crc(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;

	prepare(ITEST_RES_PASS);
	setup(&a, run_a);
	CHECK(feed(&a, run_a, -1, 3, 0) == -EPROTO, "坏帧应该被拒收");
	itest_res_agg_report(&a, &r);
	CHECK(r.reason == ITEST_RES_R_PROTO, "reason=%u", r.reason);
	CHECK(r.verdict == ITEST_RES_VERDICT_INCOMPLETE, "坏帧不能报 PASS");
}

/* 6b. 全表 CRC 对不上（每帧都合法） */
static void t_end_crc(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;

	prepare(ITEST_RES_PASS);
	setup(&a, run_a);
	CHECK(feed(&a, run_a, -1, -1, 1) == 0, "帧本身都合法");
	itest_res_agg_report(&a, &r);
	CHECK(!r.transport_ok, "全表 CRC 错必须让 transport 失败");
	CHECK(r.verdict == ITEST_RES_VERDICT_INCOMPLETE, "CRC 错不能报 PASS");
}

/* 7. 未知 case_id（不在权威表里） */
static void t_unknown_id(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;

	prepare(ITEST_RES_PASS);
	recs[0].id = 0xDEADBEEFu;
	setup(&a, run_a);
	CHECK(feed(&a, run_a, -1, -1, 0) == -ENOENT, "未知 id 应该被拒收");
	itest_res_agg_report(&a, &r);
	CHECK(r.unknown == 1, "unknown=%u", r.unknown);
	CHECK(r.verdict == ITEST_RES_VERDICT_INCOMPLETE, "未知 id 不能报 PASS");
}

/* 8. 错误 run_id（上一批/别批的帧） */
static void t_wrong_run(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;

	prepare(ITEST_RES_PASS);
	setup(&a, run_a);
	CHECK(feed(&a, run_a ^ 0xFFu, -1, -1, 0) == -EPROTO,
	      "别批的 BEGIN 应该被拒收");
	itest_res_agg_report(&a, &r);
	CHECK(a.begin_seen == 0, "begin_seen=%u", a.begin_seen);
	CHECK(r.verdict == ITEST_RES_VERDICT_INCOMPLETE, "错批不能报 PASS");
}

/* 9. 迟到 ACK：只有 (type, run_id, seq) 全对上才能当回执 */
static void t_late_ack(void)
{
	struct itest_res_frame ack;

	memset(&ack, 0, sizeof(ack));
	ack.magic = ITEST_RES_MAGIC;
	ack.type = ITEST_RES_ACK;
	ack.seq = 6;
	ack.run_id = run_a;
	itest_res_frame_seal(&ack);
	CHECK(!itest_res_frame_valid(&ack, ITEST_RES_ACK, run_a, 7),
	      "迟到 ACK（上一个 seq）必须被拒");
	CHECK(itest_res_frame_valid(&ack, ITEST_RES_ACK, run_a, 6),
	      "本帧 ACK 必须被收下");
	CHECK(!itest_res_frame_valid(&ack, ITEST_RES_ACK, run_a ^ 1u, 6),
	      "别批的 ACK 必须被拒");
	CHECK(!itest_res_frame_valid(&ack, ITEST_RES_ACK, run_a, 0u),
	      "没有通配 seq：未知序号必须被拒");
}

/* 10. 身份/装配摘要不匹配 */
static void t_identity(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;

	prepare(ITEST_RES_PASS);
	setup(&a, run_a);
	itest_res_agg_note_identity(&a, false, ITEST_RES_PROTO_VERSION);
	CHECK(feed(&a, run_a, -1, -1, 0) == 0, "内容本身是好的");
	itest_res_agg_report(&a, &r);
	CHECK(r.transport_ok, "搬运完整");
	CHECK(!r.identity_ok, "身份应记为不匹配");
	CHECK(r.verdict == ITEST_RES_VERDICT_INCOMPLETE, "身份不符不能报 PASS");
}

/* 11. 超时：BEGIN + 半截 DATA，END 永远不来 */
static void t_timeout(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;
	struct itest_res_frame f;
	uint16_t seq = 0;

	prepare(ITEST_RES_PASS);
	setup(&a, run_a);
	mk_begin(&f, run_a, N_CASES, table_crc(), counts_word());
	CHECK(itest_res_agg_begin(&a, &f) == 0, "BEGIN 应该被收下");
	for (int i = 0; i < 4; i += ITEST_RES_CASES_PER_FRAME) {
		mk_data(&f, run_a, ++seq, i, ITEST_RES_CASES_PER_FRAME);
		CHECK(itest_res_agg_data(&a, &f) == 0, "DATA 应该被收下");
	}
	itest_res_agg_report(&a, &r);
	CHECK(a.end_seen == 0, "END 不该出现（end_seen=%u）", a.end_seen);
	CHECK(!r.transport_ok, "没收完就不是完整");
	CHECK(r.verdict == ITEST_RES_VERDICT_INCOMPLETE, "超时不能报 PASS");
}

/* 12. 普通断言 FAIL 后继续（FAIL_FAST=n）：整表照收，结论是 FAIL */
static void t_fail_continue(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;

	prepare(ITEST_RES_PASS);
	recs[7].status = ITEST_RES_FAIL;
	recs[7].reason = ITEST_RES_R_ASSERT;
	setup(&a, run_a);
	CHECK(feed(&a, run_a, -1, -1, 0) == 0, "FAIL 之后的用例照样上报");
	itest_res_agg_report(&a, &r);
	CHECK(r.received == N_CASES, "received=%u（不能因为一条 FAIL 就断流）",
	      r.received);
	CHECK(r.transport_ok, "搬运完整");
	CHECK(r.counts[ITEST_RES_FAIL] == 1, "fail=%u",
	      r.counts[ITEST_RES_FAIL]);
	CHECK(r.counts[ITEST_RES_PASS] == N_CASES - 1, "pass=%u",
	      r.counts[ITEST_RES_PASS]);
	CHECK(r.verdict == ITEST_RES_VERDICT_FAIL, "verdict=%u", r.verdict);
}

/* 13. run_id=0 不是合法批号：配置与帧都必须被拒。 */
static void t_run_id_zero(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;
	struct itest_res_frame f;

	prepare(ITEST_RES_PASS);
	setup(&a, 0u);
	mk_begin(&f, 0u, N_CASES, table_crc(), counts_word());
	CHECK(itest_res_agg_begin(&a, &f) == -EPROTO, "run_id=0 的 BEGIN 必须被拒");
	itest_res_agg_report(&a, &r);
	CHECK(a.begin_seen == 0, "begin_seen=%u", a.begin_seen);
	CHECK(r.verdict == ITEST_RES_VERDICT_INCOMPLETE, "没有批号不能报 PASS");
}

/* 14. run_id=0xFFFF 只是普通值：既不当通配，也不当哨兵。 */
static void t_run_id_max(void)
{
	struct itest_res_agg a;
	struct itest_res_agg_report r;
	struct itest_res_frame f;
	const uint32_t run_max = 0xFFFFu;

	prepare(ITEST_RES_PASS);
	setup(&a, run_max);
	CHECK(feed(&a, run_max, -1, -1, 0) == 0, "0xFFFF 批应被收下");
	itest_res_agg_report(&a, &r);
	CHECK(r.received == N_CASES, "received=%u", r.received);
	CHECK(r.verdict == ITEST_RES_VERDICT_PASS, "verdict=%u", r.verdict);

	memset(&f, 0, sizeof(f));
	f.magic = ITEST_RES_MAGIC;
	f.type = ITEST_RES_ACK;
	f.seq = 3;
	f.run_id = run_max;
	itest_res_frame_seal(&f);
	CHECK(itest_res_frame_valid(&f, ITEST_RES_ACK, run_max, 3), "本批 ACK");
	CHECK(!itest_res_frame_valid(&f, ITEST_RES_ACK, 0xFFFEu, 3),
	      "0xFFFF 不能当通配");
}

int main(void)
{
	for (int i = 0; i < N_CASES; i++) {
		expect_tbl[i].case_id = 0x1000u + (uint32_t)i;
		expect_tbl[i].suite = "s";
		expect_tbl[i].flags = 0;
	}

	t_full_34();
	t_zero();
	t_all_skip();
	t_missing_slice();
	t_duplicate();
	t_bad_crc();
	t_end_crc();
	t_unknown_id();
	t_wrong_run();
	t_late_ack();
	t_identity();
	t_timeout();
	t_fail_continue();
	t_run_id_zero();
	t_run_id_max();

	if (fails != 0) {
		printf("res_agg host: %d assertion(s) failed\n", fails);
		return 1;
	}
	printf("res_agg host: 15 scenarios ok\n");
	return 0;
}
'''


def case_res_agg_host(tmp, verbose):
    """逐 case 聚合判定：在主机上编译并运行，固件跑的是同一份 .c。"""
    common = os.path.join(os.path.dirname(os.path.dirname(
        os.path.dirname(os.path.abspath(__file__)))), "common")
    agg_c = os.path.join(common, "itest_res_agg.c")
    if not os.path.isfile(agg_c):
        return "找不到 %s" % agg_c
    src = os.path.join(tmp, "res_agg_host.c")
    with open(src, "w", encoding="utf-8") as fh:
        fh.write(RES_AGG_HARNESS)
    exe = os.path.join(tmp, "res_agg_host")
    cmd = ["cc", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
           "-I", common, src, agg_c, "-o", exe]
    cp = subprocess.run(cmd, capture_output=True, text=True)
    if cp.returncode != 0:
        return "编译失败：\n%s" % cp.stderr
    rp = subprocess.run([exe], capture_output=True, text=True)
    if rp.returncode != 0:
        return "断言失败：\n%s%s" % (rp.stdout, rp.stderr)
    if verbose:
        print(textwrap.indent(rp.stdout.strip(), "     "))
    return None


def case_res_rsync_host(tmp, verbose):
    """结果回传状态机（FINISH / BEGIN+DATA*+END）：在主机上跑固件真代码。

    `tests/host/run.sh` 把 core/itest_rsync.c 编两次（主控半边编译期改名 +
    应答半边），两条状态机通过固件里那两根 K_MSGQ 对接，丢帧/迟到帧在连线
    层注入 —— 所以“ACK 重试耗尽后 FINISH 重试只回 ACK、不重发缓存”这类
    缺陷会被在这里拦住。
    """
    itest = os.path.dirname(os.path.dirname(os.path.dirname(
        os.path.abspath(__file__))))
    run_sh = os.path.join(itest, "tests", "host", "run.sh")
    if not os.path.isfile(run_sh):
        return "找不到 %s" % run_sh
    env = dict(os.environ)
    env["OUT_DIR"] = os.path.join(tmp, "rsync_host")
    cp = subprocess.run(["sh", run_sh], capture_output=True, text=True,
                        env=env)
    if cp.returncode != 0:
        return "主机回归失败（rc=%d）：\n%s%s" % (cp.returncode, cp.stdout,
                                                cp.stderr)
    if verbose:
        print(textwrap.indent(cp.stdout.strip(), "     "))
    return None


HDR_PACK = """schema: itest-suite/1
id: {pid}
selection_id: {sid}
name: {pid}
command: {pid}
description: 包头自动发现 / 跨核输入
core: {core}
sources:
  - test.c
{headers}includes:
  - .
conf: []
overlay: []
defines: []
features: []
capabilities: []
suites:
  - name: {suite}
execution:
  class: safe
  reset: none
{dispatch}dependencies: []
resources: []
budget:
  rom_kb: 4
  ram_kb: 4
  stack_bytes: 1024
  mbox_channels: 0
  shmem_bytes: 0
{peer}"""

HDR_SRC = """#include <ztest.h>
#include "proto.h"

ZTEST_SUITE({suite}, NULL, NULL, NULL, NULL, NULL);

ZTEST({suite}, test_case_1)
{{
	zassert_true(PROTO_MAGIC != 0);
}}
"""

PROTO_H = """#ifndef PROTO_H
#define PROTO_H

/* 共享协议常量：改它必须换掉两核的装配摘要。 */
#define PROTO_MAGIC {magic}

#endif /* PROTO_H */
"""

PEER_TAIL = """peer:
  role: {role}
  protocol: i3c_dual
  version: 1
"""


def case_header_autodiscovery(tmp, verbose):
    """包内协议头不写进 suite.yaml 也要进摘要：改一个常量就换装配摘要。

    真实项目里 i3c 两个包都有一份 ``i3c_dualcore_test_protocol.h``，而
    suite.yaml 从没声明过 ``headers:`` —— 旧实现于是把它当空气：改协议常量
    两核摘要都不变，两侧拿着不同协议仍然互认成“同一批”。
    """
    root = _app(tmp, {"trng": True})
    _pack_files(root, "trng", HDR_PACK.format(
        pid="trng", sid="trng", core="primary", suite="trng1", headers="",
        dispatch="", peer=""),
                {"src/test.c": HDR_SRC.format(suite="trng1"),
                 "src/proto.h": PROTO_H.format(magic="0xA5")})
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    proto = os.path.realpath(os.path.join(root, "packs", "trng", "src",
                                          "proto.h"))
    if proto not in plan["inputs"]:
        return "suite.yaml 没写 headers，src/proto.h 也没进输入清单"
    base = plan["plans"]["cpu1"]["assembly_digest"]
    if plan["plans"]["cpu2"]["assembly_digest"] != base:
        return "两核装配摘要不一致"

    with open(proto, "w", encoding="utf-8") as fh:
        fh.write(PROTO_H.format(magic="0xA6"))
    plan2, diag2 = _plan(root)
    if plan2 is None:
        return "改协议头后校验失败：%s" % diag2.errors
    moved = plan2["plans"]["cpu1"]["assembly_digest"]
    if moved == base:
        return "改了被 #include 的协议头，装配摘要没变（0x%08x）" % base
    if plan2["plans"]["cpu2"]["assembly_digest"] != moved:
        return "改协议头后两核摘要不一致"
    return None


def case_headers_incomplete(tmp, verbose):
    """写了一半的 headers 必须报错（enabled=false / blocked 也一样）。"""
    files = {"src/test.c": HDR_SRC.format(suite="trng1"),
             "src/proto.h": PROTO_H.format(magic="0xA5"),
             "src/other.h": "#ifndef OTHER_H\n#define OTHER_H\n#endif\n"}
    root = _app(tmp, {"trng": True})
    _pack_files(root, "trng", HDR_PACK.format(
        pid="trng", sid="trng", core="primary", suite="trng1",
        headers="headers:\n  - other.h\n", dispatch="", peer=""), files)
    problem = _expect_error(root, "headers 不完整")
    if problem:
        return problem

    # 关掉这一行 / 标 blocked 都要照样校验：这是 basic 层。
    root2 = _app(os.path.join(tmp, "b"), {"trng": False})
    _pack_files(root2, "trng", HDR_PACK.format(
        pid="trng", sid="trng", core="primary", suite="trng1",
        headers="headers:\n  - other.h\n", dispatch="", peer="") +
        "status: blocked\nblocked_reason: |\n  设备归属未定\n"
        "unblock_conditions:\n  - 平台书面确认归属后重评\n", files)
    return _expect_error(root2, "headers 不完整")


def case_cross_core_digest(tmp, verbose):
    """改 CPU2 的 .c（登记名不变）也要换掉**两核**的装配摘要。"""
    root = _app(tmp, {"i3c": True, "flash": False})
    _pack_files(root, "i3c_controller", HDR_PACK.format(
        pid="i3c_controller", sid="i3c", core="primary", suite="i3c", headers="",
        dispatch="", peer=PEER_TAIL.format(role="primary")),
                {"src/test.c": HDR_SRC.format(suite="i3c"),
                 "src/proto.h": PROTO_H.format(magic="0xA5")})
    _pack_files(root, "i3c_target", HDR_PACK.format(
        pid="i3c_target", sid="i3c", core="secondary", suite="write_8", headers="",
        dispatch="  dispatch: true\n",
        peer=PEER_TAIL.format(role="secondary")),
                {"src/test.c": HDR_SRC.format(suite="write_8"),
                 "src/proto.h": PROTO_H.format(magic="0xA5")})
    _pack_files(root, "flash", HDR_PACK.format(
        pid="flash", sid="flash", core="primary", suite="flash", headers="",
        dispatch="", peer=""),
                {"src/test.c": HDR_SRC.format(suite="flash"),
                 "src/proto.h": PROTO_H.format(magic="0xA5")})

    def digests():
        plan, diag = _plan(root)
        if plan is None:
            return None, "校验失败：%s" % diag.errors
        d1 = plan["plans"]["cpu1"]["assembly_digest"]
        d2 = plan["plans"]["cpu2"]["assembly_digest"]
        if d1 != d2:
            return None, "两核装配摘要不一致（0x%08x / 0x%08x）" % (d1, d2)
        return d1, None

    base, problem = digests()
    if problem:
        return problem

    # 1) 只改 CPU2 测试 .c 的内容（套件名/用例名一个都没动）。
    cpu2_c = os.path.join(root, "packs", "i3c_target", "src", "test.c")
    with open(cpu2_c, "a", encoding="utf-8") as fh:
        fh.write("\n/* 改一行实现，不动任何登记名 */\nstatic void helper(void) { }\n")
    moved, problem = digests()
    if problem:
        return problem
    if moved == base:
        return "改了 CPU2 的 .c，两核装配摘要都没变（0x%08x）" % base

    # 2) CPU1 那一侧共享协议常量变了：同样必须换掉两核摘要。
    with open(os.path.join(root, "packs", "i3c_controller", "src", "proto.h"),
              "w", encoding="utf-8") as fh:
        fh.write(PROTO_H.format(magic="0xA6"))
    moved2, problem = digests()
    if problem:
        return problem
    if moved2 == moved:
        return "改了 CPU1 包里的协议头，装配摘要没变（0x%08x）" % moved

    # 3) 没被选中的包（flash）改了源码 —— 它不参与装配，摘要必须不动。
    with open(os.path.join(root, "packs", "flash", "src", "test.c"), "a",
              encoding="utf-8") as fh:
        fh.write("\n/* 没被选中的包 */\n")
    same, problem = digests()
    if problem:
        return problem
    if same != moved2:
        return "没被选中的包改了源码，装配摘要却变了（0x%08x → 0x%08x）" % (
            moved2, same)
    return None


def case_res_proto_version_sync(tmp, verbose):
    """线格式版本只有一处权威：生成器常量必须等于头文件里的那个宏。

    v2 之前这里漂移过一次（头文件已是 2，生成器的 proto 段还写 1）。所以本
    用例不是“再抄一遍常量”，而是逐条验证守卫真的接着：
      * 自测独立解析 common/itest_res_proto.h；
      * 生成器自己的解析器读到同一个数；
      * 解析器真的在读文件（喂一份改过版本的临时头文件）；
      * 版本不一致时 build_app_plan 必须失败；
      * 装配摘要是**随版本变**的，落盘的 summary.json / 两核身份头同一个数。
    """
    header = os.path.join(_apps_root(), "framework", "common",
                          "itest_res_proto.h")
    try:
        with open(header, encoding="utf-8") as fh:
            text = fh.read()
    except OSError as exc:
        return "读不到头文件 %s：%s" % (header, exc)
    match = re.search(r"^\s*#define\s+ITEST_RES_PROTO_VERSION\s+(\d+)u?\s*$",
                      text, re.M)
    if not match:
        return "%s 里没有 #define ITEST_RES_PROTO_VERSION" % header
    want = int(match.group(1))

    if model.RES_PROTO_VERSION != want:
        return ("生成器 RES_PROTO_VERSION=%d 与头文件 %d 不一致"
                "（summary.json 与装配摘要会带着旧版本出厂）"
                % (model.RES_PROTO_VERSION, want))
    if model.header_res_proto_version() != want:
        return "生成器解析头文件得到 %r，期望 %d" % (
            model.header_res_proto_version(), want)

    # 解析器必须真读文件，不能是第二个硬编码常量。
    fake = os.path.join(tmp, "itest_res_proto.h")
    with open(fake, "w", encoding="utf-8") as fh:
        fh.write(text.replace("#define ITEST_RES_PROTO_VERSION %du" % want,
                              "#define ITEST_RES_PROTO_VERSION %du" % (want + 1),
                              1))
    if model.header_res_proto_version(fake) != want + 1:
        return "生成器的版本解析器没有真读头文件（喂 %d 却读不到）" % (want + 1)
    drift = model.Diagnostics()
    model.check_res_proto_version(drift, path=fake)
    if not any("不一致" in err for err in drift.errors):
        return "版本漂移时守卫没报错：%s" % drift.errors

    # 摘要的 proto 段真的随版本变（不是只写进 summary 就完事）。
    def digest_at(version):
        old = model.RES_PROTO_VERSION
        model.RES_PROTO_VERSION = version
        try:
            return model._fnv_segments(model._digest_segments(
                "selftest", {"app": "selftest", "tests": {}}, {}, "",
                None, []))
        finally:
            model.RES_PROTO_VERSION = old

    if digest_at(want) == digest_at(want + 1):
        return "装配摘要的 proto 段没有随线格式版本变（版本漂移会漏过 HELLO）"

    # 落盘产物：summary.json 与两核身份头必须是同一个数。
    root = _app(tmp, {"ab": True})
    _pack(root, "a_dev", "ab", "s_ab")
    out = os.path.join(tmp, "out")
    plan, problem = _emit_plan(root, out)
    if problem:
        return problem
    with open(os.path.join(out, "selftest", "summary.json"),
              encoding="utf-8") as fh:
        summary = json.load(fh)
    if summary.get("res_proto_version") != want:
        return "summary.json res_proto_version=%r，期望 %d" % (
            summary.get("res_proto_version"), want)
    digest = plan["plans"]["cpu1"]["assembly_digest"]
    if summary.get("assembly_digest") != digest:
        return "summary.json 的 assembly_digest 与计划不一致"
    for cpu in ("cpu1", "cpu2"):
        if plan["plans"][cpu]["assembly_digest"] != digest:
            return "%s 的装配摘要与 cpu1 不一致" % cpu
        path = os.path.join(out, "selftest", cpu, "itest_pair_identity.h")
        with open(path, encoding="utf-8") as fh:
            ident = fh.read()
        m = re.search(r"^#define ITEST_ASSEMBLY_DIGEST\s+(\d+)u?$", ident, re.M)
        if not m or int(m.group(1)) != digest:
            return "%s 身份头的 ITEST_ASSEMBLY_DIGEST 与计划不一致" % cpu

    # 守卫真的接在 build_app_plan 上（不只是 check_res_proto_version 本身）。
    old = model.RES_PROTO_VERSION
    model.RES_PROTO_VERSION = want + 1
    try:
        bad_plan, bad_diag = _plan(root)
    finally:
        model.RES_PROTO_VERSION = old
    if bad_plan is not None or not any("不一致" in err for err in bad_diag.errors):
        return "build_app_plan 没有拦住生成器与头文件的版本漂移：%s" % bad_diag.errors
    return None


def _put(root, rel, text="/* selftest */\n"):
    """在应用树下写一个文件（自动建目录）：自测只需要“文件真实存在且可读”。"""
    path = os.path.join(root, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(text)
    return path


def _symlink_tree(source, target, names):
    """把 ``source`` 下的 ``names`` 逐项软链成 ``target`` 下的同名条目。

    FS 不支持软链时返回 False（自测在那种环境下无从判断，不得报假 PASS）。
    """
    os.makedirs(target, exist_ok=True)
    for name in names:
        try:
            os.symlink(os.path.join(source, name), os.path.join(target, name))
        except (OSError, NotImplementedError):
            return False
    return True


def case_app_inputs_plain(tmp, verbose):
    """普通（无软链）应用树的输入发现不回归：后缀、跳过目录、去重与确定序。

    这条是基准：改动遍历方式不能改变“正常应用”的结论 —— 只按后缀收，packs/
    projects/ legacy 不进（前者按启用实例算，后两者是历史工程），同一真实文件
    只出现一次，顺序稳定（两次调用结果逐项相等）。
    """
    root = _app(tmp, {"trng": True})
    _pack(root, "trng", "trng", "trng1")
    _put(root, "cpu1/src/main.c")
    _put(root, "cpu1/boards/board.overlay", "/ { };\n")
    _put(root, "cpu1/prj.conf", "CONFIG_X=y\n")
    _put(root, "cpu2/src/itest/port/itest_port_cpu2.c")
    _put(root, "cpu2/src/note.yaml", "a: 1\n")          # 后缀不在清单里
    _put(root, "projects/old/x.c")                       # 历史工程：不扫
    _put(root, "legacy/y.c")                             # legacy：不扫

    got = model.app_inputs(root)
    want = sorted(os.path.realpath(os.path.join(root, rel)) for rel in (
        "cpu1/prj.conf", "cpu1/src/main.c", "cpu1/boards/board.overlay",
        "cpu2/src/itest/port/itest_port_cpu2.c"))
    if got != want:
        return "普通应用树的输入清单不对：%s" % [
            p.replace(root, "<app>") for p in got]
    if model.app_inputs(root) != got:
        return "两次扫描结果不相等（顺序/集合不稳定）"
    pack_src = os.path.join(root, "packs", "trng", "src", "test.c")
    if os.path.realpath(pack_src) in got:
        return "packs/ 不该由 app_inputs 收（包输入按启用实例算）"
    return None


def case_app_inputs_symlink(tmp, verbose):
    """稳定投影（cpu1/cpu2/packs 是指回源码树的软链）必须与真实根等价。

    这是任务 172 的缺陷现场：``os.walk`` 默认不跟目录软链，于是投影下
    ``app_inputs`` 返回**空集** —— ``cpu2/src/itest/port/itest_port_cpu2_app.c``
    这类真实参与编译的文件既不进清单、也不进装配摘要，构建期对账因为“作用域
    内一条依赖都没有”而看不出漏项（deps.status 照旧 ok 的空心 PASS）。

    这里同时钉住两件事：
      * 清单：投影根与真实根算出的输入**逐项相等**（路径、条数、顺序）；
      * 作用域：真实源码路径落在 ``app_scope_roots(投影根)`` 内，而旧口径
        ``realpath(投影根)`` 不覆盖它 —— 后者正是“静默跳过”的原因。
    """
    real = _app(tmp, {"trng": True})
    _pack(real, "trng", "trng", "trng1")
    _put(real, "cpu1/src/main.c")
    _put(real, "cpu2/src/itest/port/itest_port_cpu2_app.c")
    proj = os.path.join(tmp, "verifyNNN-src")
    if not _symlink_tree(real, proj, ("cpu1", "cpu2", "packs",
                                      "platform.yaml", "selection.json")):
        return None                          # FS 不支持软链：不适用

    got = model.app_inputs(proj)
    want = model.app_inputs(real)
    if want != got:
        return "投影根的输入清单与真实根不等：%s != %s" % (
            [p.replace(real, "<app>") for p in got],
            [p.replace(real, "<app>") for p in want])
    port = os.path.realpath(os.path.join(
        real, "cpu2", "src", "itest", "port", "itest_port_cpu2_app.c"))
    if port not in got:
        return "软链目录里的源码没被收录：%s" % port.replace(real, "<app>")
    if len(got) != len(set(got)):
        return "输入清单里有重复项"

    scope = model.app_scope_roots(proj)
    if not model.path_in_roots(port, scope):
        return "真实源码路径不在投影的作用域内（对账会静默跳过）"
    if model.path_in_roots(port, [os.path.realpath(proj)]):
        return "旧口径（realpath(投影根)）居然覆盖了真实源码路径，断言失效"
    if model.path_in_roots(os.path.join(model.ITEST_SHARED_ROOT, "core"),
                           scope):
        return "应用作用域不该包含框架目录（张冠李戴会让漏项更难发现）"

    plan_real, diag = _plan(real)
    if plan_real is None:
        return "真实根校验失败：%s" % diag.errors
    plan_proj, diag = _plan(proj)
    if plan_proj is None:
        return "投影根校验失败：%s" % diag.errors
    if plan_real["inputs"] != plan_proj["inputs"]:
        return "投影与真实根的装配输入清单不等（%d != %d 项）" % (
            len(plan_proj["inputs"]), len(plan_real["inputs"]))
    if port not in plan_proj["plans"]["cpu1"]["input_abs"]:
        return "软链进来的 CPU2 源码没进 cpu1 的输入清单（摘要有洞）"

    before = plan_proj["plans"]["cpu1"]["assembly_digest"]
    with open(port, "a", encoding="utf-8") as fh:
        fh.write("\n/* 改一行实现：它必须换掉装配摘要 */\n")
    plan_proj2, diag = _plan(proj)
    if plan_proj2 is None:
        return "改完源码后校验失败：%s" % diag.errors
    if plan_proj2["plans"]["cpu1"]["assembly_digest"] == before:
        return "改了软链目录里的源码，装配摘要没变（0x%08x）" % before
    return None


def case_app_inputs_symlink_cycle(tmp, verbose):
    """循环软链不会无限遍历，同一真实目录的第二条路径不重复计入。

    去重/防环的判据是解析后的真实目录身份（st_dev+st_ino），不是字面路径：
    所以“指回祖先”的软链当场被 visited 命中，而“另一个名字指向同一目录”的
    软链不会把同一批文件再算一遍。
    """
    root = _app(tmp, {"trng": True})
    _pack(root, "trng", "trng", "trng1")
    _put(root, "cpu1/src/main.c")
    _put(root, "cpu2/src/itest/port/itest_port_cpu2_app.c")
    base = model.app_inputs(root)

    links = ((root, os.path.join(root, "cpu1", "src", "back")),   # 环回祖先
             (root, os.path.join(root, "self")),                   # 指向整棵树
             (os.path.join(root, "cpu1"),
              os.path.join(root, "cpu1_alias")))                  # 同一真实目录
    for target, link in links:
        try:
            os.symlink(target, link)
        except (OSError, NotImplementedError):
            return None                      # FS 不支持软链：不适用

    got = model.app_inputs(root)
    if got != base:
        return "循环/重复软链改变了输入清单：%d != %d 项%s" % (
            len(got), len(base),
            "（有重复）" if len(got) != len(set(got)) else "")
    scope = model.app_scope_roots(root)
    if len(scope) != len(set(scope)):
        return "作用域根里有重复真实目录"
    return None


def _fake_cc(tmp, deps):
    """写一个“编译器”替身：被 ``-M`` 调用时打印固定依赖清单。

    对账只消费 make 依赖文本，用替身能精确构造“生成头 / 未登记头”的现场，
    又不要求宿主有 gcc。
    """
    path = os.path.join(tmp, "fakecc")
    body = ("#!/bin/sh\ncat <<'ITEST_DEPS_EOF'\n/tmp/itest_target.o: %s\n"
            "ITEST_DEPS_EOF\n" % " ".join(deps))
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(body)
    os.chmod(path, 0o755)
    return path


def _deps_db(tmp, root, units, deps, name="compile_commands.json"):
    """造一份 compile_commands.json（编译单元 ``units``，依赖恒为 ``deps``）。"""
    cc = _fake_cc(tmp, deps)
    entries = [{"directory": root, "file": unit,
                "command": "%s -c %s -o /dev/null" % (cc, unit)}
               for unit in units]
    path = os.path.join(tmp, name)
    with open(path, "w", encoding="utf-8") as fh:
        json.dump(entries, fh)
    return path


def case_generated_input_source_scope(tmp, verbose):
    """合法生成头落在**源码作用域**内：必须进清单与摘要，对账不得报漏项。

    “生成”不等于“可以不算输入”：只要它住在应用源码树里，改了它就必须换摘要、
    触发重装配。这里用编码器真实依赖（-M 清单）把这件事钉住。
    """
    from . import cli
    root = _app(tmp, {"trng": True})
    _pack(root, "trng", "trng", "trng1")
    main = _put(root, "cpu1/src/main.c")
    gen = _put(root, "cpu2/src/itest/gen/proto_gen.h", "#define ITEST_GEN 1\n")
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    cpu = plan["plans"]["cpu1"]
    if os.path.realpath(gen) not in cpu["input_abs"]:
        return "作用域内的生成头没进输入清单（改它不会重装配）"

    db = _deps_db(tmp, root, [main], [main, gen])
    rep, lines = cli._reconcile_inputs(root, cpu, [], db)
    if lines:
        return "合法生成头被判失败：%s" % lines[:3]
    if rep.get("unlisted"):
        return "合法生成头被报成未登记：%s" % rep["unlisted"]
    if rep.get("in_scope") != 2:
        return "工程内依赖数不对：%s" % rep.get("in_scope")
    if rep.get("units") != 1:
        return "作用域内编译单元数不对：%s" % rep.get("units")

    before = cpu["assembly_digest"]
    with open(gen, "a", encoding="utf-8") as fh:
        fh.write("#define ITEST_GEN2 2\n")
    plan2, diag = _plan(root)
    if plan2 is None:
        return "改生成头后校验失败：%s" % diag.errors
    if plan2["plans"]["cpu1"]["assembly_digest"] == before:
        return "改了作用域内的生成头，装配摘要没变"
    return None


def case_generated_input_build_tree(tmp, verbose):
    """应用内**构建树**里的派生头：登记为 generated（带内容戳），不进摘要。

    判定靠结构性证据（``CMakeCache.txt``），不靠目录名：同一个 ``build/`` 目录
    去掉标记后就变成普通源码目录，里面的头必须由清单覆盖，否则报漏项。
    """
    from . import cli
    root = _app(tmp, {"trng": True})
    _pack(root, "trng", "trng", "trng1")
    main = _put(root, "cpu1/src/main.c")
    tree = os.path.join(root, "cpu2", "build")
    gen = _put(root, "cpu2/build/gen_proto.h", "#define ITEST_PROTO 1\n")
    with open(os.path.join(tree, "CMakeCache.txt"), "w", encoding="utf-8"):
        pass

    if not model.is_build_tree(tree):
        return "构建树标记没被识别"
    if os.path.realpath(gen) in model.app_inputs(root):
        return "构建树里的派生物被当成源码输入（摘要会随构建目录漂）"
    if os.path.realpath(tree) not in model.app_build_trees(root):
        return "应用内构建树没被列出来"
    if os.path.realpath(tree) in model.app_scope_roots(root):
        return "构建树被并进了源码作用域"

    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    cpu = plan["plans"]["cpu1"]
    if os.path.realpath(gen) in cpu["input_abs"]:
        return "派生物进了输入清单（摘要会依赖构建目录）"

    db = _deps_db(tmp, root, [main], [main, gen])
    rep, lines = cli._reconcile_inputs(root, cpu, [], db)
    if lines:
        return "构建树派生依赖被误报成漏项：%s" % lines[:3]
    got = {os.path.realpath(g["path"]): g["sha256"]
           for g in (rep.get("generated") or [])}
    if os.path.realpath(gen) not in got:
        return "构建树派生头没被登记：%s" % sorted(got)
    if len(got[os.path.realpath(gen)]) != 64:
        return "登记项没有内容戳"
    if rep.get("in_scope") != 1:
        return ("源码作用域内的依赖数不对（应只有 main.c 本身，派生物不算）：%s"
                % rep.get("in_scope"))

    # 同一路径、同一文件名，只去掉构建树标记：它立刻变成“必须在清单里的源码
    # 依赖”。证明判定是结构性的，不是按 build/ 或文件名豁免。
    os.remove(os.path.join(tree, "CMakeCache.txt"))
    rep2, lines2 = cli._reconcile_inputs(root, cpu, [], db)
    if not lines2:
        return "去掉构建树标记后仍未报漏项（退化成按目录名豁免）"
    if not any(os.path.realpath(gen) in line for line in lines2):
        return "报错里没指出那个未登记的源码依赖：%s" % lines2[:3]
    if rep2.get("status") != "failed":
        return "失败时对账状态没标 failed：%s" % rep2.get("status")
    return None


def case_reconcile_unlisted_source(tmp, verbose):
    """作用域内但不在清单的源码依赖仍然硬失败（闸门没被降低）。"""
    from . import cli
    root = _app(tmp, {"trng": True})
    _pack(root, "trng", "trng", "trng1")
    main = _put(root, "cpu1/src/main.c")
    leak = _put(root, "cpu2/src/itest/port/proto_defs.def", "/* 手写 */\n")
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    cpu = plan["plans"]["cpu1"]
    if os.path.realpath(leak) in cpu["input_abs"]:
        return ".def 居然被收进清单，用例失去意义"

    db = _deps_db(tmp, root, [main], [main, leak])
    rep, lines = cli._reconcile_inputs(root, cpu, [], db)
    if not lines:
        return "未登记源码依赖没触发失败闸门"
    if not any("装配输入清单漏了" in line for line in lines):
        return "失败原因不对：%s" % lines[:3]
    if not any(os.path.realpath(leak) in line for line in lines):
        return "报错里没列出那个文件：%s" % lines[:3]
    if rep.get("status") != "failed":
        return "对账状态没标 failed：%s" % rep.get("status")
    return None


def case_reconcile_symlink(tmp, verbose):
    """稳定投影下对账与真实根等价：作用域非空、无遗漏、无重复、无派生物。

    编译器 ``-M`` 报的是**真实源码路径**，而投影里 cpu1/cpu2 是软链：作用域
    算错就会把真实源码当成“外部文件”，对账退化成空心 PASS。
    """
    from . import cli
    real = _app(tmp, {"trng": True})
    _pack(real, "trng", "trng", "trng1")
    main = _put(real, "cpu1/src/main.c")
    port = _put(real, "cpu2/src/itest/port/itest_port_cpu2_app.c")
    hdr = _put(real, "cpu2/src/itest/port/itest_port_cpu2_app.h")
    proj = os.path.join(tmp, "verifyNNN-src")
    if not _symlink_tree(real, proj, ("cpu1", "cpu2", "packs",
                                      "platform.yaml", "selection.json")):
        return None                          # FS 不支持软链：不适用

    plan_real, diag = _plan(real)
    if plan_real is None:
        return "真实根校验失败：%s" % diag.errors
    plan_proj, diag = _plan(proj)
    if plan_proj is None:
        return "投影根校验失败：%s" % diag.errors

    db_real = _deps_db(tmp, real, [main], [main, port, hdr], "cc-real.json")
    db_proj = _deps_db(tmp, proj, [main], [main, port, hdr], "cc-proj.json")
    rep_real, lines_real = cli._reconcile_inputs(
        real, plan_real["plans"]["cpu1"], [], db_real)
    rep_proj, lines_proj = cli._reconcile_inputs(
        proj, plan_proj["plans"]["cpu1"], [], db_proj)
    if lines_real or lines_proj:
        return "对账失败：real=%s proj=%s" % (lines_real[:2], lines_proj[:2])
    if rep_proj.get("in_scope") != 3:
        return "投影作用域内依赖数不对（作用域算错会静默放过）：%s" % (
            rep_proj.get("in_scope"))
    if rep_proj.get("units") != 1:
        return "投影下的编译单元没进对账：%s" % rep_proj.get("units")
    for key in ("sources", "units", "dependencies", "in_scope", "unlisted",
                "generated"):
        if rep_proj.get(key) != rep_real.get(key):
            return "投影与真实根的对账结论不等（%s）：%s != %s" % (
                key, rep_proj.get(key), rep_real.get(key))
    scope = model.app_scope_roots(proj)
    if len(scope) != len(set(scope)):
        return "投影作用域里有重复真实目录"
    return None


def case_compile_inputs_manifest(tmp, verbose):
    """compile_inputs.json：机读的规范输入清单（含分组与对账状态）。"""
    root = _app(tmp, {"i3c": True})
    _pack_files(root, "i3c_controller", HDR_PACK.format(
        pid="i3c_controller", sid="i3c", core="primary", suite="i3c", headers="",
        dispatch="", peer=PEER_TAIL.format(role="primary")),
                {"src/test.c": HDR_SRC.format(suite="i3c"),
                 "src/proto.h": PROTO_H.format(magic="0xA5")})
    _pack_files(root, "i3c_target", HDR_PACK.format(
        pid="i3c_target", sid="i3c", core="secondary", suite="write_8", headers="",
        dispatch="  dispatch: true\n",
        peer=PEER_TAIL.format(role="secondary")),
                {"src/test.c": HDR_SRC.format(suite="write_8"),
                 "src/proto.h": PROTO_H.format(magic="0xA5")})
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    cdir = os.path.join(tmp, "gen", "selftest", "cpu1")
    path = generate.write_compile_inputs(plan["plans"]["cpu1"], cdir,
                                         {"status": "ok", "sources": 2})
    with open(path, encoding="utf-8") as fh:
        doc = json.load(fh)
    if doc["schema"] != "itest-compile-inputs/1":
        return "schema 不对：%s" % doc.get("schema")
    if doc["count"] != len(plan["plans"]["cpu1"]["input_abs"]):
        return "条数不对：%s != %s" % (doc["count"],
                                       len(plan["plans"]["cpu1"]["input_abs"]))
    groups = {item["group"] for item in doc["files"]}
    if "pack:i3c_target" not in groups:
        return "分组里没有对核包：%s" % sorted(groups)
    if "framework" not in groups:
        return "分组里没有框架输入：%s" % sorted(groups)
    if (doc.get("deps") or {}).get("status") != "ok":
        return "对账状态没落盘：%s" % doc.get("deps")
    for item in doc["files"]:
        if len(item["sha256"]) != 64:
            return "摘要长度不对：%s" % item
    return None


# --------------------------------------------- 构建期 --tables 的顺序与事务语义
#
# 任务 174 的现场：任务 172 把依赖对账扩到**全部**应用/框架编译单元后，干净
# 构建在“先对账（-M）、后生成 itest_catalog.h”的顺序下失败 ——
# core/itest_logic.h 通过 ITEST_CATALOG_FILE include 那张尚不存在的表，于是
# itest_logic.c / itest_rsync.c / itest_run.c 的 -M 全报缺头。
#
# 这里用一个假编译器把这条链钉住：它在 -M 时要求 ITEST_CATALOG_FILE 真实
# 存在（否则像真编译器一样报缺头失败），并把当时读到的 catalog 内容戳记下来。
# 于是“对账看到的就是最终编译用的那张表”是可以逐字节核对的，而不是口头保证。

FRAMEWORK_TABLE_UNITS = ("core/itest_logic.c", "core/itest_rsync.c",
                         "core/itest_run.c")

# 与 gcc -E 的真实形态一致：一条逻辑声明就是**一行** —— 符号与初始化字段同在
# 这一行里。这不是排版偏好：parse_preprocessed 逐行读，字段（.test_suite_name/
# .name）才是权威，符号只做交叉核对；把它拆成两行会让注册读成空集。
# 用例名保留 ``test_case_1``（与 SRC 模板里的 ZTEST(trng1, test_case_1) 同源），
# 于是“符号名截断不了带下划线的用例名”这条真实行为也被走到：本例的符号正则
# 匹配不到，只有字段生效。
TABLES_PREPROC = (
    "static struct ztest_unit_test z_ztest_unit_test__trng1__test_case_1"
    ' __attribute__((section(".ztest"))) __attribute__((unused)) = '
    '{ .test_suite_name = "trng1", .name = "test_case_1", '
    '.test = ztest_unit_test_trng1_test_case_1_wrapper };\n'
    "static struct ztest_suite_node z_ztest_test_node_trng1"
    ' __attribute__((section(".ztest_suite"))) = { .name = "trng1" };\n')

TABLES_CC = '''#!%(python)s
"""自测用编译器替身：-E 吐注册结构体，-M 吐 make 依赖（与真 -M 同形）。"""
import hashlib
import json
import os
import sys

with open(%(cfg)r, encoding="utf-8") as fh:
    cfg = json.load(fh)
args = sys.argv[1:]
src = ""
for item in args:
    if item.endswith(".c"):
        src = item
base = os.path.basename(src)
mode = "-M" if "-M" in args else ("-E" if "-E" in args else "")
if mode == "-M":
    catalog = ""
    for item in args:
        if item.startswith("-DITEST_CATALOG_FILE="):
            catalog = item.split("=", 1)[1].strip('"')
    # 与真实编译器同构：core/itest_logic.h 会 include ITEST_CATALOG_FILE，
    # 头不存在时 -M 直接失败（任务 174 的现场）。
    if not catalog or not os.path.isfile(catalog):
        sys.stderr.write("fatal error: %%s: No such file or directory\\n"
                         %% catalog)
        sys.exit(1)
    with open(catalog, "rb") as fh:
        stamp = hashlib.sha256(fh.read()).hexdigest()
    with open(cfg["log"], "a", encoding="utf-8") as fh:
        fh.write("%%s %%s\\n" %% (base, stamp))
    sys.stdout.write("/tmp/%%s.o: %%s\\n"
                     %% (base, " ".join(cfg["deps"].get(base, []))))
    sys.exit(0)
if mode == "-E":
    sys.stdout.write(cfg["preproc"].get(base, ""))
    sys.exit(0)
sys.exit(0)
'''


def _tables_spec(tmp, external=False):
    """最小应用 + “构建树里的产物目录” + 一份假 compile_commands 的现场描述。

    ``external=False``（默认）：构建树放在 ``<app>/cpu1/build``（有
    CMakeCache.txt），与应用内构建树的布局一致。

    ``external=True``：构建树放在 ``<tmp>/verifyNNN-build/cpu1``，**完全在应用
    目录之外** —— 任务 175 的实测现场（``build/verifyNNN/cpu2/itest_gen``）。
    两种布局的产物面完全同构（``ITEST_GEN_OUT = <build>/itest_gen``），区别只在
    “``app_build_trees`` 看不看得见”：外置那份只能靠 CLI 传进来的 ``--out`` 认定。

    依赖集合刻意包括三个真正包含 ``itest_logic.h`` 的框架单元：它们是“catalog
    依赖单元”，否则这条用例根本碰不到缺陷现场。
    """
    root = _app(tmp, {"trng": True})
    _pack(root, "trng", "trng", "trng1")
    if external:
        tree = os.path.join(tmp, "verifyNNN-build", "cpu1")
    else:
        tree = os.path.join(root, "cpu1", "build")
    _mkdir(tree)
    with open(os.path.join(tree, "CMakeCache.txt"), "w", encoding="utf-8") as fh:
        fh.write("# 构建树标记：结构性证据，不靠目录名\n")
    out = os.path.join(tree, "itest_gen")
    catalog = os.path.join(out, "selftest", "itest_catalog.h")
    pack_src = os.path.realpath(os.path.join(root, "packs", "trng", "src",
                                             "test.c"))
    logic_h = os.path.realpath(os.path.join(model.ITEST_SHARED_ROOT, "core",
                                            "itest_logic.h"))
    units = [pack_src]
    units.extend(os.path.realpath(os.path.join(model.ITEST_SHARED_ROOT, rel))
                 for rel in FRAMEWORK_TABLE_UNITS)
    deps = {os.path.basename(pack_src): [pack_src]}
    for unit in units[1:]:
        # 框架单元间接包含 itest_logic.h → 它 include 权威 catalog。
        deps[os.path.basename(unit)] = [unit, logic_h, catalog]
    return {"root": root, "out": out, "catalog": catalog, "units": units,
            "deps": deps}


def _tables_db(tmp, spec, extra_deps=(), tag="cc", preproc=None):
    """写一份“假编译器 + compile_commands.json”；返回路径字典。

    编译命令与 cmake 注入的完全同形（``-DITEST_CATALOG_FILE="<catalog>"``）：
    这样“编译器读哪张表”由产物路径决定，不靠测试另说一套。
    ``preproc`` 用来换一份“另一个用例集”的预处理输出（增量场景要用）。
    """
    spec["deps"][os.path.basename(spec["units"][0])] = \
        [spec["units"][0]] + list(extra_deps)
    log = os.path.join(tmp, "%s-scan.log" % tag)
    cfg = os.path.join(tmp, "%s-cfg.json" % tag)
    with open(cfg, "w", encoding="utf-8") as fh:
        json.dump({"deps": spec["deps"],
                   "preproc": {"test.c": preproc or TABLES_PREPROC},
                   "log": log}, fh)
    cc = os.path.join(tmp, "%s-cc" % tag)
    with open(cc, "w", encoding="utf-8") as fh:
        fh.write(TABLES_CC % {"python": sys.executable, "cfg": cfg})
    os.chmod(cc, 0o755)
    entries = [{
        "directory": spec["root"],
        "file": unit,
        "command": '%s -DITEST_CATALOG_FILE="%s" -I"%s" -c "%s" -o /dev/null'
                   % (cc, spec["catalog"], spec["root"], unit),
    } for unit in spec["units"]]
    db = os.path.join(tmp, "%s-compile_commands.json" % tag)
    with open(db, "w", encoding="utf-8") as fh:
        json.dump(entries, fh)
    return {"db": db, "cc": cc, "log": log}


def _tables_run(spec, db, verbose, reg_out=None):
    """跑一次构建期 --tables（真实代码路径，只把编译器/ninja 换成临时文件）。"""
    from . import cli                                  # 延迟导入：cli 会 import 本模块
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
        rc = cli._run_tables(spec["root"], "selftest", "cpu1", spec["out"], db,
                             None, reg_out, verbose)
    return rc, buf.getvalue()


def _scan_log(path):
    """读回假编译器在 -M 时记的 ``(编译单元, 当时 catalog 的内容戳)``。"""
    out = []
    if not os.path.isfile(path):
        return out
    with open(path, encoding="utf-8") as fh:
        for line in fh:
            parts = line.split()
            if len(parts) == 2:
                out.append((parts[0], parts[1]))
    return out


def _tree_files(path):
    """产物目录的逐文件指纹（大小 + mtime_ns + 内容 sha）：看“有没有被动过”。"""
    out = {}
    for dirpath, dirnames, filenames in os.walk(path):
        dirnames.sort()
        for name in sorted(filenames):
            full = os.path.join(dirpath, name)
            info = os.stat(full)
            out[os.path.relpath(full, path)] = (info.st_size,
                                                info.st_mtime_ns,
                                                generate._sha256(full))
    return out


def _generated_index(deps):
    """``deps.generated`` → ``{规范路径: 条目}``；结构不合法返回 ``None``。

    登记项是 ``{scope, path, sha256}``：``scope=out`` 的 path 是相对 ``--out``
    的规范路径（带核前缀），``scope=app-build-tree`` 的 path 是真实路径。两条都
    必须带 64 位内容戳 —— 没有内容戳的“登记”不是证据。
    """
    out = {}
    for entry in (deps.get("generated") or []):
        if not isinstance(entry, dict):
            return None
        path = entry.get("path")
        stamp = entry.get("sha256")
        if not path or not isinstance(stamp, str) or len(stamp) != 64:
            return None
        if entry.get("scope") not in (model.GENERATED_SCOPE_OUT,
                                      model.GENERATED_SCOPE_BUILD_TREE):
            return None
        out[path] = entry
    return out


def case_tables_clean_out_catalog(tmp, verbose):
    """干净 out + catalog 依赖单元：生成必须排在对账之前，且是同一张表。

    三件事一起钉：
      1. 假编译器本身复现“缺头则 -M 失败”（否则本用例是空转）；
      2. 干净 out（产物目录不存在）下 --tables 必须成功；
      3. 每个 -M 看到的 catalog 内容戳 == 最终落盘那份，且它被登记成构建树
         派生输入（带内容戳）—— “已对账”就是“对账的是将要编译的那张表”。
    """
    spec = _tables_spec(tmp)
    adir = os.path.join(spec["out"], "selftest")
    if os.path.exists(adir):
        return "用例前提不成立：干净 out 里已经有产物"
    info = _tables_db(tmp, spec, tag="ok")

    # 0) 先证明这个替身真会因缺头失败：模拟旧顺序（对账早于生成）。
    probe = subprocess.run(
        [info["cc"], "-M",
         '-DITEST_CATALOG_FILE="%s"' % os.path.join(tmp, "no-such.h"),
         spec["units"][1]], capture_output=True, text=True)
    if probe.returncode == 0:
        return "假编译器没复现“缺头则 -M 失败”，本用例会空转"

    rc, blob = _tables_run(spec, info["db"], verbose)
    if rc != 0:
        return "干净 out 的 --tables 失败（rc=%d）：\n%s" % (rc, blob)
    if not os.path.isfile(spec["catalog"]):
        return "权威 catalog 没落盘：%s" % spec["catalog"]

    final = generate._sha256(spec["catalog"])
    scans = _scan_log(info["log"])
    if len(scans) != len(spec["units"]):
        return "对账没覆盖全部编译单元（%d != %d）：%s" % (
            len(scans), len(spec["units"]), scans)
    for unit, stamp in scans:
        if stamp != final:
            return ("对账时读到的 catalog 不是最终产物（%s）：%s != %s"
                    % (unit, stamp, final))

    with open(os.path.join(adir, "cpu1", "compile_inputs.json"),
              encoding="utf-8") as fh:
        doc = json.load(fh)
    deps = doc.get("deps") or {}
    idx = _generated_index(deps)
    if idx is None:
        return "generated 登记项结构不对：%s" % (deps.get("generated"),)
    # 产物目录就是本次 ``--out``：登记走**规范化路径**（<cpu>/<相对 out>），
    # 不再是绝对路径 —— 否则两核不同输出根下的同一张表会是“两条不同证据”。
    want = model.generated_scope_path(spec["catalog"], spec["out"], "cpu1")
    entry = idx.get(want)
    if not entry or entry.get("sha256") != final:
        return "catalog 没被登记成 --out 派生输入（规范路径 %s）：%s" % (
            want, sorted(idx))
    if entry.get("scope") != model.GENERATED_SCOPE_OUT:
        return "catalog 被登记到了别的作用域：%s" % entry.get("scope")
    for path in idx:
        if os.path.isabs(path):
            return "派生登记项用了绝对路径（证据会随构建目录漂）：%s" % path
    if deps.get("status") != "ok" or deps.get("units") != len(spec["units"]):
        return "对账台账不对：status=%s units=%s sources=%s" % (
            deps.get("status"), deps.get("units"), deps.get("sources"))
    if deps.get("unlisted"):
        return "干净构建被报漏项：%s" % deps["unlisted"]
    return None


def case_tables_success_atomic(tmp, verbose):
    """成功提交：catalog / table.json / registration / 台账 / manifest 互相一致。

    同时钉住两件容易退化的事：一对核共享登记与本核 registration 是同一份；
    二内容没变的重跑不得重写产物（mtime 不变，否则每次构建都白重编）。
    """
    spec = _tables_spec(tmp)
    info = _tables_db(tmp, spec, tag="ok")
    peer = os.path.join(tmp, "itest_peer", "cpu1.json")
    rc, blob = _tables_run(spec, info["db"], verbose, reg_out=peer)
    if rc != 0:
        return "--tables 失败（rc=%d）：\n%s" % (rc, blob)
    adir = os.path.join(spec["out"], "selftest")
    cdir = os.path.join(adir, "cpu1")
    for name in ("itest_catalog.h", "table.json", "summary.json"):
        if not os.path.isfile(os.path.join(adir, name)):
            return "缺应用级产物：%s" % name
    for name in ("registration.json", "compile_inputs.json", "manifest.json",
                 "plan.cmake", "itest_pair_identity.h"):
        if not os.path.isfile(os.path.join(cdir, name)):
            return "缺本核产物：%s" % name

    rows, total = generate.read_catalog_header(spec["catalog"])
    with open(os.path.join(adir, "table.json"), encoding="utf-8") as fh:
        table = json.load(fh)
    with open(os.path.join(cdir, "registration.json"), encoding="utf-8") as fh:
        reg = json.load(fh)
    with open(os.path.join(cdir, "manifest.json"), encoding="utf-8") as fh:
        man = json.load(fh)
    n_rows = sum(len(v) for v in rows.values())
    if not n_rows or total != n_rows or len(table.get("rows") or []) != n_rows:
        return "catalog %d 行 / CASE_COUNT=%s / table.json %d 行不一致" % (
            n_rows, total, len(table.get("rows") or []))
    if reg.get("test_total") != n_rows \
            or reg.get("suite_total") != len(rows.get("cpu1") or {}):
        return "registration 与 catalog 不一致：%s vs %d 行" % (
            {k: reg.get(k) for k in ("suite_total", "test_total")}, n_rows)
    if (man.get("cases") or {}).get("count") != n_rows:
        return "manifest 的用例计数不对：%s != %d" % (
            (man.get("cases") or {}).get("count"), n_rows)
    with open(peer, encoding="utf-8") as fh:
        peer_doc = json.load(fh)
    if peer_doc != reg:
        return "对核共享登记与本核 registration.json 不是同一份"

    before = _tree_files(adir)
    rc2, blob2 = _tables_run(spec, info["db"], verbose, reg_out=peer)
    if rc2 != 0:
        return "重跑 --tables 失败（rc=%d）：\n%s" % (rc2, blob2)
    after = _tree_files(adir)
    if before != after:
        changed = sorted(k for k in before if before[k] != after.get(k))
        return "内容没变却重写了产物（增量语义被破坏）：%s" % changed
    return None


def case_tables_fail_no_artifact(tmp, verbose):
    """对账失败：干净构建不得留下任何“本次”的产物与共享登记。

    一条陈留的 catalog 就足以让 ninja 认为这条规则已完成，下一次构建直接跳过
    它 —— 这就是“半成品被误用”。所以失败后必须什么都不留。
    """
    spec = _tables_spec(tmp)
    leak = _put(spec["root"], "cpu2/src/itest/port/proto_defs.def",
                "/* 手写清单外的源码依赖 */\n")
    if os.path.realpath(leak) in model.app_inputs(spec["root"]):
        return ".def 居然进了输入清单，用例失去意义"
    info = _tables_db(tmp, spec, extra_deps=[leak], tag="leak")
    peer = os.path.join(tmp, "itest_peer", "cpu1.json")
    rc, blob = _tables_run(spec, info["db"], verbose, reg_out=peer)
    if rc == 0:
        return "未登记的作用域输入没触发失败闸门：\n%s" % blob
    if "装配输入清单漏了" not in blob:
        return "失败原因不是漏项（闸门被别的错挡住了？）：\n%s" % blob
    if os.path.exists(spec["catalog"]):
        return "失败后仍留下 catalog（下次构建会按“已存在”跳过规则）：%s" % \
            spec["catalog"]
    adir = os.path.join(spec["out"], "selftest")
    if os.path.exists(adir):
        return "失败后仍留下产物：%s" % sorted(_tree_files(adir))
    if os.path.exists(peer):
        return "失败却发布了本核真实登记：%s" % peer
    return None


def case_tables_fail_restores_previous(tmp, verbose):
    """已有产物的增量构建失败：必须回到上一次那一套，不留半成品。

    回滚按**目录**整体换回（快照用 copy2 保 mtime），所以恢复后的每个文件在
    大小 / 内容戳 / mtime_ns 三个维度上都与失败前一致 —— 重建时该重编的仍然
    会重编，不该重编的也不会被“假新鲜”的产物骗过去。

    这里刻意把第二次构建改成**两用例**套件：单用例套件的 token 归一化为 `"*"`，
    改用例名不该也不含改变表；改成两条才会让本次 emit 真的想写出一张**内容
    不同**的 catalog。于是“失败后目录没变”不是空转（最后一步用一次不注入漏项
    的成功构建证明：同样的现场确实会落出不同的表）。
    """
    spec = _tables_spec(tmp)
    ok = _tables_db(tmp, spec, tag="ok")
    peer = os.path.join(tmp, "itest_peer", "cpu1.json")
    rc, blob = _tables_run(spec, ok["db"], verbose, reg_out=peer)
    if rc != 0:
        return "首次 --tables 失败（rc=%d）：\n%s" % (rc, blob)
    adir = os.path.join(spec["out"], "selftest")
    before = _tree_files(adir)
    old_catalog = before["itest_catalog.h"][2]

    # 换一套用例：源码与预处理输出同步改，声明与真实注册仍一致。
    _put(spec["root"], "packs/trng/src/test.c",
         "#include <ztest.h>\n\n"
         "ZTEST_SUITE(trng1, NULL, NULL, NULL, NULL, NULL);\n\n"
         "ZTEST(trng1, test_case_1) { zassert_true(1); }\n"
         "ZTEST(trng1, test_case_2) { zassert_true(1); }\n")
    first = TABLES_PREPROC.splitlines(True)[0]
    next_preproc = TABLES_PREPROC + first.replace("test_case_1", "test_case_2")

    leak = _put(spec["root"], "cpu2/src/itest/port/proto_defs.def",
                "/* 手写清单外的源码依赖 */\n")
    bad = _tables_db(tmp, spec, extra_deps=[leak], tag="leak",
                     preproc=next_preproc)
    rc2, blob2 = _tables_run(spec, bad["db"], verbose, reg_out=peer)
    if rc2 == 0:
        return "对账没失败（用例失效）：\n%s" % blob2
    if "装配输入清单漏了" not in blob2:
        return "失败原因不是漏项（闸门被别的错挡住了？）：\n%s" % blob2
    after = _tree_files(adir)
    if after != before:
        diff = sorted(set(before) ^ set(after)) or \
            sorted(k for k in before if before[k] != after.get(k))
        return "失败后产物不是上一次那一套（有半成品残留）：%s" % diff

    # 非空转证据：同一个现场只要不漏项，就会落出一张不同的表。
    good2 = _tables_db(tmp, spec, tag="ok2", preproc=next_preproc)
    rc3, blob3 = _tables_run(spec, good2["db"], verbose, reg_out=peer)
    if rc3 != 0:
        return "回滚后重跑成功的用例反而失败（rc=%d）：\n%s" % (rc3, blob3)
    now = _tree_files(adir)["itest_catalog.h"][2]
    if now == old_catalog:
        return "本用例空转：换用例后 catalog 并没变，回滚断言没有意义"
    return None


def case_generated_input_external_out(tmp, verbose):
    """外置 ``--out`` 里的权威生成头：登记（规范化 path + 内容戳），不进摘要。

    任务 175 的现场：``build/verifyNNN/cpu2/itest_gen/driver_test/itest_catalog.h``
    是编译器真实读到的权威表，但 ``model.app_build_trees`` 只看应用目录内部，于是
    它既不进摘要、也不进 ``deps.generated`` —— 登记整页为空，对账看起来“全部
    覆盖”（deps.status 照旧 ok 的空心 PASS）。

    这里走真实代码路径（``--tables``，只把编译器/ninja 换成临时文件），钉住：
      * catalog 与旁边生成的双核身份头都被登记，内容戳 == 落盘内容；
      * 登记的 path 是规范相对串 ``cpu1/<相对 out>``，不含 out 的绝对前缀；
      * 外部 SDK 头不在任何作用域里：不登记、也不算漏项；
      * 派生物不进输入清单（`files`）—— 摘要不随构建目录漂。
    """
    spec = _tables_spec(tmp, external=True)
    sdk = _put(tmp, "sdk/zephyr/include/zephyr/kernel.h", "/* SDK 头 */\n")
    identity = os.path.join(spec["out"], "selftest", "cpu1",
                            "itest_pair_identity.h")
    info = _tables_db(tmp, spec, extra_deps=[sdk, identity], tag="ext")
    peer = os.path.join(tmp, "itest_peer", "cpu1.json")
    rc, blob = _tables_run(spec, info["db"], verbose, reg_out=peer)
    if rc != 0:
        return "外置 out 的 --tables 失败（rc=%d）：\n%s" % (rc, blob)

    cdir = os.path.join(spec["out"], "selftest", "cpu1")
    with open(os.path.join(cdir, "compile_inputs.json"), encoding="utf-8") as fh:
        doc = json.load(fh)
    deps = doc.get("deps") or {}
    idx = _generated_index(deps)
    if idx is None:
        return "generated 登记项结构不对：%s" % (deps.get("generated"),)
    if deps.get("status") != "ok" or deps.get("unlisted"):
        return "外置 out 的对账没通过：status=%s unlisted=%s" % (
            deps.get("status"), deps.get("unlisted"))
    if os.path.realpath(sdk) in {os.path.realpath(p)
                                 for p in (deps.get("unlisted") or [])}:
        return "外部 SDK 头被当成工程内依赖"

    for path, label in ((spec["catalog"], "catalog"),
                        (identity, "双核身份头")):
        want = model.generated_scope_path(path, spec["out"], "cpu1")
        entry = idx.get(want)
        if not entry:
            return "外置 out 的%s没被登记（应有 %s）：%s" % (
                label, want, sorted(idx))
        if entry.get("scope") != model.GENERATED_SCOPE_OUT:
            return "%s 的作用域不对：%s" % (label, entry.get("scope"))
        if entry.get("sha256") != generate._sha256(path):
            return "%s 的内容戳不对：%s" % (label, entry.get("sha256"))
        if os.path.isabs(entry["path"]) or spec["out"] in entry["path"]:
            return "登记 path 没规范化（带着 out 绝对路径）：%s" % entry["path"]
    if len(idx) != 2:
        return "派生登记多出了不属于 out 的项：%s" % sorted(idx)
    listed = {os.path.realpath(f.get("path") or "") for f in doc.get("files") or []}
    for path in (spec["catalog"], identity):
        if os.path.realpath(path) in listed:
            return "派生物进了装配输入清单（摘要会随构建目录漂）：%s" % path
    return None


def case_generated_scope_out_equivalence(tmp, verbose):
    """两个不同外置 out：派生物登记语义必须逐字等价（只差 out 绝对路径）。

    两核的输出根本来就不同（``.../cpu1/itest_gen`` 与 ``.../cpu2/itest_gen``）。
    用绝对路径登记会让同一批固件的证据随构建目录漂，跨核/跨次都无法比较；
    规范路径只能由“相对 out 的位置 + 核身份”决定。
    """
    from . import cli
    root = _app(tmp, {"trng": True})
    _pack(root, "trng", "trng", "trng1")
    main = _put(root, "cpu1/src/main.c")
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    cpu = plan["plans"]["cpu1"]

    reps, cats, outs = [], [], []
    for tag in ("a", "b"):
        out = os.path.join(tmp, "out-%s" % tag, "cpu1", "itest_gen")
        cat = _put(out, "selftest/itest_catalog.h",
                   "#define ITEST_CATALOG_CASE_COUNT 1\n")
        outs.append(out)
        cats.append(cat)
        db = _deps_db(tmp, root, [main], [main, cat], "cc-%s.json" % tag)
        rep, lines = cli._reconcile_inputs(root, cpu, [], db, out_root=out)
        if lines:
            return "外置 out(%s) 对账失败：%s" % (tag, lines[:3])
        reps.append(rep)

    if os.path.realpath(cats[0]) == os.path.realpath(cats[1]):
        return "两个 out 落到同一个文件上，用例失效"
    if reps[0].get("generated") != reps[1].get("generated"):
        return "两个 out 的登记语义不等：%s != %s" % (
            reps[0].get("generated"), reps[1].get("generated"))
    want = "cpu1/selftest/itest_catalog.h"
    got = [entry["path"] for entry in reps[0].get("generated") or []]
    if got != [want]:
        return "规范路径不对：%s != %s" % (got, [want])
    for rep in reps:
        if rep.get("in_scope") != 1:
            return "源码作用域内的依赖数不对（派生物不该算进去）：%s" % \
                rep.get("in_scope")
    # 区分本核产物：同一文件、同一 out，两个核的规范路径必须不同。
    if model.generated_scope_path(cats[0], outs[0], "cpu1") == \
            model.generated_scope_path(cats[0], outs[0], "cpu2"):
        return "规范路径区分不了本核产物"
    return None


def case_generated_scope_source_scope_still_fatal(tmp, verbose):
    """外置 out 的登记不给源码作用域开口子：同名文件只按位置判定。

    把漏项文件复制一份同名件到 ``--out`` 里，不能把漏项抵掉；反过来，源码作用
    域里的同名头只要是清单输入，就走 in_scope 而不是被当成派生物。
    """
    from . import cli
    root = _app(tmp, {"trng": True})
    _pack(root, "trng", "trng", "trng1")
    main = _put(root, "cpu1/src/main.c")
    out = os.path.join(tmp, "out-ext", "cpu1", "itest_gen")
    gen_hdr = _put(out, "selftest/proto_gen.h", "#define ITEST_GEN 1\n")
    src_hdr = _put(root, "cpu2/src/itest/gen/proto_gen.h", "#define ITEST_SRC 1\n")
    plan, diag = _plan(root)
    if plan is None:
        return "校验失败：%s" % diag.errors
    cpu = plan["plans"]["cpu1"]
    if os.path.realpath(src_hdr) not in cpu["input_abs"]:
        return "同名源码头没进清单，用例失去意义"

    db = _deps_db(tmp, root, [main], [main, gen_hdr, src_hdr], "cc-same.json")
    rep, lines = cli._reconcile_inputs(root, cpu, [], db, out_root=out)
    if lines:
        return "同名派生物/源码头被误判：%s" % lines[:3]
    idx = _generated_index(rep)
    if idx is None:
        return "generated 结构不对：%s" % (rep.get("generated"),)
    want = model.generated_scope_path(gen_hdr, out, "cpu1")
    if sorted(idx) != [want]:
        return "out 里的同名头没被登记成派生物：%s != %s" % (sorted(idx), want)
    if rep.get("in_scope") != 2:
        return "源码作用域里的同名头没算进工程内依赖（应 main + 同名头）：%s" % \
            rep.get("in_scope")

    # 反过来：源码作用域里**没被覆盖**的同名件仍然硬失败，哪怕 out 里有同名件。
    gen_def = _put(out, "selftest/proto_defs.def", "/* 派生物 */\n")
    src_def = _put(root, "cpu2/src/itest/port/proto_defs.def", "/* 手写 */\n")
    if os.path.realpath(src_def) in model.app_inputs(root):
        return ".def 居然进了清单，用例失去意义"
    db2 = _deps_db(tmp, root, [main], [main, gen_def, src_def], "cc-fatal.json")
    rep2, lines2 = cli._reconcile_inputs(root, cpu, [], db2, out_root=out)
    if not lines2:
        return "源码作用域里的同名未登记依赖没触发闸门（out 里的同名件把它抵掉了）"
    if not any(os.path.realpath(src_def) in line for line in lines2):
        return "报错里没指出源码作用域里的那个文件：%s" % lines2[:3]
    if any(os.path.realpath(gen_def) in line for line in lines2):
        return "out 里的派生物被报成漏项：%s" % lines2[:3]
    if rep2.get("status") != "failed":
        return "失败时对账状态没标 failed：%s" % rep2.get("status")
    return None


def case_tables_fail_external_out_rollback(tmp, verbose):
    """外置 out + 对账失败：事务回滚照旧生效，外面不留半成品。

    任务 174 的回滚是“按目录快照换回”。产物根挑到应用树之外（只能靠 ``--out``
    认定）后，回滚的范围必须跟着走：干净构建失败后不能在外面留下一个 catalog
    —— 那会让 ninja 认为规则已完成，下一次直接跳过。
    """
    spec = _tables_spec(tmp, external=True)
    adir = os.path.join(spec["out"], "selftest")
    if os.path.exists(adir):
        return "用例前提不成立：干净 out 里已经有产物"
    leak = _put(spec["root"], "cpu2/src/itest/port/proto_defs.def",
                "/* 手写清单外的源码依赖 */\n")
    info = _tables_db(tmp, spec, extra_deps=[leak], tag="ext-leak")
    peer = os.path.join(tmp, "itest_peer", "cpu1.json")
    rc, blob = _tables_run(spec, info["db"], verbose, reg_out=peer)
    if rc == 0:
        return "外置 out 下未登记的作用域输入没触发失败闸门：\n%s" % blob
    if "装配输入清单漏了" not in blob:
        return "失败原因不是漏项（闸门被别的错挡住了？）：\n%s" % blob
    if os.path.exists(spec["catalog"]):
        return "失败后外置 out 里仍留下 catalog：%s" % spec["catalog"]
    if os.path.exists(adir):
        return "失败后外置产物目录仍有残留：%s" % sorted(_tree_files(adir))
    if os.path.exists(peer):
        return "失败却发布了本核真实登记：%s" % peer
    return None


def case_make_deps_parse(tmp, verbose):
    """编译器 -M 依赖解析 + 命令改写（增量对账的地基）。"""
    bs = chr(92)
    text = "obj: " + bs + "\n /w/a.c /w/sp" + bs + " ace.h " + bs + \
           "\n /w/b.h\n"
    got = registration.parse_make_deps(text)
    want = ["/w/a.c", "/w/sp ace.h", "/w/b.h"]
    if got != want:
        return "依赖解析不对：%r != %r" % (got, want)
    cmd = "/tool/cc -I/w -DT=1 -c -o x.o -MD -MF x.d --target=riscv src/a.c"
    args = registration._strip_to_deps(cmd)
    if not args or args[-1] != "-M":
        return "-M 没加上：%r" % args[-3:]
    for bad in ("-c", "x.o", "x.d", "-MD", "-MF"):
        if bad in args:
            return "没摘掉 %s：%r" % (bad, args)
    if "--target=riscv" not in args or "-DT=1" not in args:
        return "编译条件被改动了：%r" % args
    return None


def _cmake_list_values(text, name):
    """从 plan.cmake 里读回一个 list 变量（逐项解码）；不存在返回 None。"""
    if 'set(%s "")' % name in text:
        return []
    head = "set(%s\n" % name
    if head not in text:
        return None
    i = text.index(head) + len(head)
    j = text.index("\n)", i)
    out = []
    for line in text[i:j].splitlines():
        line = line.strip()
        if line.startswith('"') and line.endswith('"'):
            out.append(generate.cmake_unquote(line[1:-1]))
    return out


def case_timeout_ceiling(tmp, verbose):
    """timeout 必须有业务上限：单包 300000ms，父组合计 600000ms。"""
    root = _app(tmp, {"slow": True})
    _multi_pack(root, "slow", "slow", ["s1"],
                _ztest_src([("s1", ["c1"])]),
                timeout=model.PACK_TIMEOUT_MS_MAX + 1)
    problem = _expect_error(root, "超过业务上限")
    if problem:
        return problem
    # 单包合法但合起来越界：三个 300000ms 的包同属一个父组。
    root2 = _app(os.path.join(tmp, "sum"), {"grp": True})
    for pid in ("p_a", "p_b", "p_c"):
        _multi_pack(root2, pid, "grp", ["s_" + pid],
                    _ztest_src([("s_" + pid, ["c1"])]),
                    timeout=model.PACK_TIMEOUT_MS_MAX)
    problem = _expect_error(root2, "执行预算合计")
    if problem:
        return problem
    # 单包刚好卡在上限上必须合法（上限是闭区间）。
    root3 = _app(os.path.join(tmp, "edge"), {"edge": True})
    _multi_pack(root3, "edge", "edge", ["s_edge"],
                _ztest_src([("s_edge", ["c1"])]),
                timeout=model.PACK_TIMEOUT_MS_MAX)
    plan, diag = _plan(root3)
    if plan is None:
        return "单包刚好到上限不该报错：%s" % diag.errors
    if plan["logical"][0]["budget_ms"] != model.PACK_TIMEOUT_MS_MAX:
        return "父组预算没取包声明的 timeout：%s" % \
            plan["logical"][0]["budget_ms"]

    # 0 / 负数不是“没写”：0 会让 deadline 立刻到点，负数在无符号换算下变成
    # 天文数字。两种都必须按非法值拒绝，而不是当成缺省。
    for i, bad in enumerate((0, -1, -model.PACK_TIMEOUT_MS_MAX)):
        root_b = _app(os.path.join(tmp, "bad%d" % i), {"bad": True})
        _multi_pack(root_b, "bad", "bad", ["s_bad"],
                    _ztest_src([("s_bad", ["c1"])]), timeout=bad)
        problem = _expect_error(root_b, "必须为正")
        if problem:
            return "timeout_ms=%d 应报“必须为正”：%s" % (bad, problem)

    # 父组预算上限是闭区间：两包 300000 合计正好 600000 必须合法。
    root4 = _app(os.path.join(tmp, "sum_edge"), {"grp": True})
    for pid in ("p_a", "p_b"):
        _multi_pack(root4, pid, "grp", ["s_" + pid],
                    _ztest_src([("s_" + pid, ["c1"])]),
                    timeout=model.PACK_TIMEOUT_MS_MAX)
    plan4, diag4 = _plan(root4)
    if plan4 is None:
        return "父组预算正好到上限不该报错：%s" % diag4.errors
    if plan4["logical"][0]["budget_ms"] != model.PARENT_BUDGET_MS_MAX:
        return "父组预算应为 %d，实际 %s" % (
            model.PARENT_BUDGET_MS_MAX, plan4["logical"][0]["budget_ms"])
    return None


def case_cmake_literals(tmp, verbose):
    """CMake 标量/list 必须无损：转义表与真 cmake 双向 round-trip。"""
    bs = chr(92)
    samples = ["plain", 'quote"in', "semi;colon", "dollar$sign",
               "${NOT_A_VAR}", "back" + bs + "slash", "tab\there",
               "new\nline", "crlf\r\nline", "brackets[[x]]", "hash#tag",
               "percent%sign", "eq=sign", "中文/路径 带空格", "*glob?", "",
               "two;;semi", "end" + bs]
    problems = generate.roundtrip_problems(samples, tmp)
    if problems:
        return "CMake round-trip 失败：%s" % problems
    if generate._cmake_scalar("X", "") != 'set(X "")\n':
        return "空标量应写成 set(X \"\")"
    # 空串不能当 list 项：CMake 的 list() 会吞掉它，口径必须一致。
    try:
        generate._cmake_list("X", ["a", ""])
    except ValueError:
        pass
    else:
        return "空串清单项应直接报错（CMake 会静默吞掉它）"
    if generate._cmake_list("X", []) != 'set(X "")\n':
        return "空 list 应写成 set(X \"\")（CMake 里 LENGTH 0）"
    text = generate._cmake_list("X", ["a;b", 'c"d', "e$f", "g" + bs + "h"])
    for needle in ['"a' + bs + ';b"', '"c' + bs + '"d"',
                   '"e' + bs + '$f"', '"g' + bs + bs + 'h"']:
        if needle not in text:
            return "list 项没转义：%r 里没有 %r" % (text, needle)
    scalar = generate._cmake_scalar("X", "a\nb")
    if scalar != 'set(X "a' + bs + 'nb")\n':
        return "标量换行没转义：%r" % scalar
    # 端到端：一个带 ; $ \ 的 define 必须能写进 plan.cmake 再原样读回。
    define = '-DVENDOR=' + '"' + "a;b$c" + bs + 'd"'
    root = _app(tmp, {"esc": True})
    _multi_pack(root, "esc", "esc", ["s_esc"],
                _ztest_src([("s_esc", ["c1"])]),
                defines="['%s']" % define)
    out = os.path.join(tmp, "gen")
    plan, problem = _emit_plan(root, out)
    if problem:
        return problem
    if plan["plans"]["cpu1"]["defs"] != [define]:
        return "define 没原样进计划：%s" % plan["plans"]["cpu1"]["defs"]
    path = os.path.join(generate.core_dir(out, "selftest", "cpu1"),
                        "plan.cmake")
    with open(path, encoding="utf-8") as fh:
        cm = fh.read()
    got = _cmake_list_values(cm, "ITEST_GEN_DEFS")
    if got != [define]:
        return "plan.cmake 的 ITEST_GEN_DEFS 读回来不一致：%r" % (got,)

    # 真 CMake 层必须真的跑过，而不是被静默跳过：roundtrip_problems 在找到
    # cmake 时会留下 rt.out 证据文件。没有 cmake 的环境只跑 Python 层，
    # 所以这里按“有就要求证据”的口径断言。
    cmake = generate._find_cmake()
    if cmake is not None and not os.path.isfile(os.path.join(tmp, "rt.out")):
        return "环境里有 cmake（%s），但没有真 CMake 层的 round-trip 证据" % cmake
    # 未支持的转义必须报错：宁可自测失败，也不要读成另一个字符串。
    for bad in ("a" + bs + "q", "tail" + bs):
        try:
            generate.cmake_unquote(bad)
        except ValueError:
            continue
        return "非法转义应报错：%r" % bad
    # CRLF 只能写成 \r\n 两个转义，不能被折成裸换行。
    crlf = generate._cmake_scalar("Y", "a\r\nb")
    if crlf != 'set(Y "a' + bs + 'r' + bs + 'nb")\n':
        return "标量 CRLF 转义不对：%r" % crlf
    return None


CATALOG_PROBE = """/* 由 itest_pkg 自测生成：只校验 catalog 宏的列数与行数是否自洽。 */
#include "itest_catalog.h"

#define ROW_GROUP(a, b, c, d, e, f, g) + 1
#define ROW_PARENT(a, b, c, d, e, f, g, h) + 1
#define ROW_LOGICAL(a, b, c, d, e, f, g) + 1
#define ROW_CASE(a, b, c, d, e, f, g, h) + 1
#define ROW_OFF(a) + 1

enum {
\tgroups = 0 ITEST_CATALOG_GROUPS(ROW_GROUP),
\tparents = 0 ITEST_CATALOG_PARENTS(ROW_PARENT),
\tlogicals = 0 ITEST_CATALOG_LOGICAL_CASES(ROW_LOGICAL),
\tcases = 0 ITEST_CATALOG_CASES(ROW_CASE),
\toffs = 0 ITEST_CATALOG_OFF(ROW_OFF),
};

_Static_assert(groups == ITEST_CATALOG_GROUP_COUNT, "group 行数");
_Static_assert(parents == ITEST_CATALOG_PARENT_COUNT, "parent 行数");
_Static_assert(parents == groups, "父组与父组契约必须一一对应");
_Static_assert(logicals == ITEST_CATALOG_LOGICAL_COUNT, "logical 行数");
_Static_assert(cases == ITEST_CATALOG_CASE_COUNT, "case 行数");
_Static_assert(offs == ITEST_CATALOG_OFF_COUNT, "off 行数");
_Static_assert(ITEST_CAT_DISPATCH == 0x01u, "dispatch 位");
_Static_assert(ITEST_CAT_SYNTHETIC == 0x02u, "synthetic 位");
_Static_assert(ITEST_CAT_DRIVE == 0x04u, "drive 位");
_Static_assert(ITEST_CAT_FULLMATCH == 0x08u, "fullmatch 位");
_Static_assert((ITEST_CAT_CPU1 | ITEST_CAT_CPU2) == ITEST_CAT_BOTH, "cpu 位");

/* group 行的第一列必须是能当数组下标的整型常量，且下标连续（无空洞）。 */
static const char *const group_label[] = {
#define LABEL(a, b, c, d, e, f, g) [a] = b,
\tITEST_CATALOG_GROUPS(LABEL)
#undef LABEL
};

int main(void)
{
\treturn (int)(sizeof(group_label) / sizeof(group_label[0])) -
\t       (int)ITEST_CATALOG_GROUP_COUNT;
}
"""


def case_catalog_macro_arity(tmp, verbose):
    """catalog 的宏契约用 C 编译器验证：列数、行数、位定义、下标连续。"""
    root = _app(tmp, {"multi": True, "off_one": False})
    _multi_pack(root, "multi", "multi", ["s_alpha", "s_beta"],
                _ztest_src([("s_alpha", ["a1"]), ("s_beta", ["b1", "b2"])]))
    _multi_pack(root, "offp", "off_one", ["s_off"],
                _ztest_src([("s_off", ["c1"])]))
    out = os.path.join(tmp, "gen")
    plan, problem = _emit_plan(root, out)
    if problem:
        return problem
    src = os.path.join(tmp, "probe.c")
    with open(src, "w", encoding="utf-8") as fh:
        fh.write(CATALOG_PROBE)
    appdir = os.path.join(out, "selftest")
    cp = subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                         "-fsyntax-only", "-I", appdir, src],
                        capture_output=True, text=True)
    if cp.returncode != 0:
        return "catalog 宏契约编译失败：\n%s" % cp.stderr
    # OFF 表必须真的带上被关闭的名字（保留 manual/blocked 的“不可执行”语义）。
    text = _read_catalog(out)
    if _catalog_table(text, "OFF") != ['X("off_one")']:
        return "OFF 表不对：%s" % _catalog_table(text, "OFF")
    if len(_catalog_table(text, "LOGICAL_CASES")) != 3:
        return "逻辑 case 数不对：%s" % len(_catalog_table(text, "LOGICAL_CASES"))
    return None


# ------------------------------------------------ 共享物理资源集合（managed 层）


def _resources(root, sets):
    """在应用根写一份合成 resources.yaml（共享物理资源集合层）。"""
    lines = ["schema: itest-resources/1",
             "description: selftest 共享物理资源集合", "sets:"]
    for st in sets:
        lines += ["  - id: %s" % st["id"],
                  "    kind: %s" % st.get("kind", "i3c_i2c")]
        lines.append("    cores:")
        lines += ["      - %s" % c for c in (st.get("cores") or ["cpu1"])]
        lines.append("    nodes:")
        lines += ["      - %s" % n for n in st["nodes"]]
        pins = st.get("pins") or []
        if pins:
            lines.append("    pins:")
            lines += ["      - %s" % p for p in pins]
        claims = st.get("claims") or []
        if claims:
            lines.append("    claims:")
            lines += ["      - %s" % c for c in claims]
        else:
            lines.append("    claims: []")
        lines += ["    mode: %s" % st.get("mode", "managed")]
    with open(os.path.join(root, "resources.yaml"), "w", encoding="utf-8") as fh:
        fh.write("\n".join(lines) + "\n")


def case_resources_managed(tmp, verbose):
    """managed 与 exclusive 共存：同一份物理资源，两种所有权写法不冲突。"""
    root = _app(tmp, {"i3cc": True, "pinmux": True}, packs=[
        dict(pid="i3cc", sid="i3cc", suite="i3cc_s",
             resources="\n  - id: i3c5\n    mode: exclusive"),
        dict(pid="pinmux", sid="pinmux", suite="pinmux_s",
             resources="\n  - id: i2c5\n    mode: managed"),
    ])
    _resources(root, [dict(id="i3c5_i2c5", nodes=["i3c5", "i2c5"],
                           pins=["PJ10", "PJ11"], claims=["i3c5", "i2c5"])])
    out = os.path.join(tmp, "gen")
    plan, problem = _emit_plan(root, out)
    if problem:
        return problem
    rows = plan["resources"]["rows"]
    if [r["pack"] for r in rows] != ["i3cc", "pinmux"]:
        return "资源行内容/顺序不对：%s" % rows
    if {r["set"] for r in rows} != {"i3c5_i2c5"}:
        return "两个名字没有归并到同一个 canonical 集合：%s" % rows
    if [r["owner"] for r in rows] != ["pack", "runtime"]:
        return "owner 列不对（pack=自己承担互斥，runtime=交给运行期 owner）：%s" % rows
    if not all(r["resolved"] for r in rows):
        return "resolved 列应为真：%s" % rows
    if rows[0]["nodes"] != ["i3c5", "i2c5"] or rows[0]["pins"] != ["PJ10", "PJ11"]:
        return "资源行没带上集合的物理身份：%s" % rows[0]
    summary = plan["summary"]["resources"]
    got = (summary["present"], summary["declared"], summary["claims"],
           summary["managed"], summary["resolved"])
    if got != (True, ["i3c5_i2c5"], 2, 1, 2):
        return "summary.resources 不对：%s" % summary
    res_path = os.path.realpath(os.path.join(root, "resources.yaml"))
    if res_path not in [os.path.realpath(p) for p in plan["shared_inputs"]]:
        return "resources.yaml 没进共享输入（改归并关系不会触发重装配）"
    if plan["plans"]["cpu1"]["input_labels"].get(res_path) != "resources":
        return "resources.yaml 的输入分组不是 resources：%s" % (
            plan["plans"]["cpu1"]["input_labels"].get(res_path))
    text = _read_catalog(out)
    sets = _catalog_table(text, "RESOURCE_SETS")
    want = ('X("i3c5_i2c5", "i3c_i2c", "cpu1", "i3c5,i2c5", "PJ10,PJ11", '
            '"managed")')
    if sets != [want]:
        return "catalog 资源集合表不对：%s" % sets
    claims = _catalog_table(text, "RESOURCE_CLAIMS")
    want_claims = [
        'X("i3cc", "cpu1", "i3c5", "i3c5_i2c5", "exclusive", "pack")',
        'X("pinmux", "cpu1", "i2c5", "i3c5_i2c5", "managed", "runtime")']
    if claims != want_claims:
        return "catalog 资源声称表不对：%s" % claims
    with open(os.path.join(out, "selftest", "cpu1", "manifest.json"),
              encoding="utf-8") as fh:
        manifest = json.load(fh)
    res = manifest.get("resources") or {}
    if [s["id"] for s in res.get("sets") or []] != ["i3c5_i2c5"]:
        return "manifest.resources.sets 不对：%s" % res.get("sets")
    if [r["claim"] for r in res.get("claims") or []] != ["i3c5", "i2c5"]:
        return "manifest.resources.claims 不对：%s" % res.get("claims")
    if _catalog_table(text, "CASES") == []:
        return "资源表把 case 行挤掉了"
    return None


def case_resources_managed_unregistered(tmp, verbose):
    """managed 解析不到集合 = 绕过互斥判定的后门，必须硬失败。"""
    root = _app(tmp, {"pkg_a": True}, packs=[
        dict(pid="pkg_a", sid="pkg_a", suite="pkg_a_s",
             resources="\n  - id: uart1\n    mode: managed")])
    return _expect_error(root, "绕过互斥判定的后门")


def case_resources_reserved(tmp, verbose):
    """保留集合（TPM strap）：按集合名声称也不行；claims 也必须为空。"""
    root = _app(tmp, {"pkg_a": True}, packs=[
        dict(pid="pkg_a", sid="pkg_a", suite="pkg_a_s",
             resources="\n  - id: tpm_gpio\n    mode: exclusive")])
    _resources(root, [dict(id="tpm_gpio", kind="gpio", nodes=["tpm_gpios"],
                           pins=["PA01"], mode="reserved")])
    problem = _expect_error(root, "platform 保留，任何包都不得声称")
    if problem:
        return problem
    bad = _app(os.path.join(tmp, "bad"), {"pkg_a": True}, packs=[
        dict(pid="pkg_a", sid="pkg_a", suite="pkg_a_s")])
    _resources(bad, [dict(id="tpm_gpio", kind="gpio", nodes=["tpm_gpios"],
                          claims=["tpm_rst"], mode="reserved")])
    return _expect_error(bad, "claims 必须为空")


def case_resources_duplicate_node(tmp, verbose):
    """同一节点出现在两个集合里 = 第二份硬件描述，必须失败。"""
    root = _app(tmp, {"pkg_a": True},
                packs=[dict(pid="pkg_a", sid="pkg_a", suite="pkg_a_s")])
    _resources(root, [
        dict(id="i3c5_i2c5", nodes=["i3c5", "i2c5"], claims=["i3c5"]),
        dict(id="i2c5_alt", nodes=["i2c5"], claims=["i2c5_alt"])])
    return _expect_error(root, "一个物理节点只能被描述一次")


def case_resources_canonical_conflict(tmp, verbose):
    """互斥判定按 canonical 集合算：不同名字归并后才看得见冲突。"""
    root = _app(tmp, {"i3cc": True, "pinmux": True}, packs=[
        dict(pid="i3cc", sid="i3cc", suite="i3cc_s",
             resources="\n  - id: i3c5\n    mode: exclusive"),
        dict(pid="pinmux", sid="pinmux", suite="pinmux_s",
             resources="\n  - id: i2c5\n    mode: exclusive")])
    _resources(root, [dict(id="i3c5_i2c5", nodes=["i3c5", "i2c5"],
                           claims=["i3c5", "i2c5"])])
    return _expect_error(root, "互斥资源 'i3c5_i2c5'")


def case_resources_same_pack_merge(tmp, verbose):
    """一个包用两个名字声称同一份资源：只算一次声称，不是自我冲突。"""
    root = _app(tmp, {"pinmux": True}, packs=[
        dict(pid="pinmux", sid="pinmux", suite="pinmux_s",
             resources=("\n  - id: i3c5\n    mode: exclusive"
                        "\n  - id: i2c5\n    mode: exclusive"))])
    _resources(root, [dict(id="i3c5_i2c5", nodes=["i3c5", "i2c5"],
                           claims=["i3c5", "i2c5"])])
    plan, diag = _plan(root)
    if plan is None:
        return "同包多名字不该自我冲突：%s" % diag.errors
    rows = plan["resources"]["rows"]
    if [r["claim"] for r in rows] != ["i2c5", "i3c5"]:
        return "两条声称都该留在行表里（一次资源、两个名字）：%s" % rows
    if {r["set"] for r in rows} != {"i3c5_i2c5"}:
        return "两个名字没归并到 i3c5_i2c5：%s" % rows
    return None


def case_resources_digest(tmp, verbose):
    """摘要输入：集合字段与归并结果进摘要，resources.yaml 本身进共享输入。"""
    # 这里用 shared 而不是 managed：managed 必须先有集合能解析（那是另一个用例
    # 的断言点）；本用例只关心“资源层是不是真的进了摘要”。
    # 两个包都写 shared：没有集合时是两个互不相干的名字，加了集合后归并成同
    # 一份资源但依旧不互斥 —— 于是“摘要变了”只能来自资源层本身。
    root = _app(tmp, {"i3cc": True, "pinmux": True}, packs=[
        dict(pid="i3cc", sid="i3cc", suite="i3cc_s",
             resources="\n  - id: i3c5\n    mode: shared"),
        dict(pid="pinmux", sid="pinmux", suite="pinmux_s",
             resources="\n  - id: i2c5\n    mode: shared")])
    before, diag = _plan(root)
    if before is None:
        return "校验失败：%s" % diag.errors
    if before["summary"]["resources"]["present"]:
        return "没有 resources.yaml 时 summary 不该声称 present"
    if os.path.realpath(os.path.join(root, "resources.yaml")) in [
            os.path.realpath(p) for p in before["shared_inputs"]]:
        return "resources.yaml 不存在，却出现在共享输入里"
    _resources(root, [dict(id="i3c5_i2c5", nodes=["i3c5", "i2c5"],
                           pins=["PJ10", "PJ11"], claims=["i3c5", "i2c5"])])
    after, diag = _plan(root)
    if after is None:
        return "加了 resources.yaml 后校验失败：%s" % diag.errors
    if after["assembly_digest"] == before["assembly_digest"]:
        return "加了资源集合层，装配摘要没变（跨核闸门会认错批次）"
    _resources(root, [dict(id="i3c5_i2c5", nodes=["i3c5", "i2c5"],
                           pins=["PJ12", "PJ13"], claims=["i3c5", "i2c5"])])
    moved, diag = _plan(root)
    if moved is None:
        return "改引脚后校验失败：%s" % diag.errors
    if moved["assembly_digest"] == after["assembly_digest"]:
        return "改了集合的引脚，装配摘要没变"
    return None


def _dts_braces(text, pos):
    """从 text[pos] 处的 '{' 返回 (body_start, body_end)（大括号配对）。"""
    depth = 0
    body = pos
    i = pos
    while i < len(text):
        if text[i] == "{":
            depth += 1
            if depth == 1:
                body = i + 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return body, i
        i += 1
    raise ValueError("大括号不配对")


def _dts_prop(inner, name):
    m = re.search(r"\b%s\s*=\s*([^;]*);" % re.escape(name), inner, re.S)
    return m.group(1) if m else ""


def _dts_str(inner, name):
    vals = re.findall(r'"([^"]*)"', _dts_prop(inner, name))
    return vals[0] if vals else ""


def _dts_strs(inner, name):
    return re.findall(r'"([^"]*)"', _dts_prop(inner, name))


def _dts_nodes(inner):
    """nodes 属性里的成员节点名：<&i3c5> 与 <&{/tpm_mux_gpios}> 都归一成 label。"""
    out = []
    for token in re.findall(r"&[^,>;\s]+", _dts_prop(inner, "nodes")):
        node = token[1:].strip()
        if node.startswith("{"):
            node = node.strip("{}").rsplit("/", 1)[-1]
        out.append(node)
    return out


def _dts_resource_sets(text):
    """从 itest_resources.dtsi 抠出集合（只认本层用到的属性，不建 DTS 解析器）。"""
    marker = text.index('compatible = "itest,resource-sets"')
    body_start, body_end = _dts_braces(text, text.rfind("{", 0, marker))
    body = text[body_start:body_end]
    out = []
    pos = 0
    while True:
        brace = body.find("{", pos)
        if brace < 0:
            break
        inner_start, inner_end = _dts_braces(body, brace)
        inner = body[inner_start:inner_end]
        pos = inner_end + 1
        if "set-id" not in inner:
            continue
        out.append({"id": _dts_str(inner, "set-id"),
                    "kind": _dts_str(inner, "kind"),
                    "mode": _dts_str(inner, "mode"),
                    "cores": _dts_strs(inner, "set-cores"),
                    "pins": _dts_strs(inner, "pins"),
                    "claims": _dts_strs(inner, "claims"),
                    "nodes": _dts_nodes(inner)})
    return out


def case_resources_dts_consistency(tmp, verbose):
    """真实文件对账：resources.yaml ↔ 两核 itest_resources.dtsi。"""
    app = os.path.join(_apps_root(), "driver_test")
    diag = model.Diagnostics()
    catalog = model.load_resources(app, diag)
    if diag.errors:
        return "resources.yaml 校验失败：%s" % diag.errors
    if not catalog["present"]:
        return "driver_test 少了 resources.yaml（共享资源层没有落地）"
    by_id = {s["id"]: s for s in catalog["sets"]}
    seen = {}
    for cpu in ("cpu1", "cpu2"):
        path = os.path.join(app, cpu, "boards", "itest_resources.dtsi")
        if not os.path.isfile(path):
            return "缺少 %s" % path
        with open(path, encoding="utf-8") as fh:
            text = fh.read()
        if 'compatible = "itest,resource-sets"' not in text:
            return "%s 没有集合容器节点的 compatible" % path
        for bad in ("reg =", "status =", "#address-cells"):
            if bad in text:
                return ("%s 里出现 %r：资源集合只引用既有节点，不得定义设备"
                        % (path, bad))
        blocks = _dts_resource_sets(text)
        if not blocks:
            return "%s 里没有解析到任何集合" % path
        for blk in blocks:
            sid = blk["id"]
            if sid not in by_id:
                return "%s 声明了 resources.yaml 里没有的集合 %r" % (path, sid)
            if sid in seen:
                return "集合 %r 在两核 dtsi 里重复声明" % sid
            seen[sid] = cpu
            want = by_id[sid]
            if blk["cores"] != [cpu]:
                return "%s 的 %r set-cores 应等于它所在的核：%s" % (
                    path, sid, blk["cores"])
            for key in ("kind", "nodes", "pins", "mode"):
                if blk[key] != want[key]:
                    return "集合 %r 的 %s 在 dtsi 与 resources.yaml 不一致：%s != %s" % (
                        sid, key, blk[key], want[key])
            if want["claims"] and blk["claims"] != want["claims"]:
                return "集合 %r 的 claims 两边不一致：%s != %s" % (
                    sid, blk["claims"], want["claims"])
    missing = sorted(set(by_id) - set(seen))
    if missing:
        return "resources.yaml 里有集合没落进任何 dtsi：%s" % missing
    for sid, st in by_id.items():
        if seen[sid] not in st["cores"]:
            return "集合 %r 的 cores 与声明它的 dtsi 不符：%s" % (sid, st["cores"])
    return None


def case_resources_binding_parity(tmp, verbose):
    """两核的 itest,resource-sets.yaml 必须结构一致，且只描述引用不描述设备。"""
    app = os.path.join(_apps_root(), "driver_test")

    def stripped(path):
        out = []
        with open(path, encoding="utf-8") as fh:
            for line in fh:
                if not line.strip() or line.strip().startswith("#"):
                    continue
                out.append(line.rstrip())
        return out

    paths = {cpu: os.path.join(app, cpu, "dts", "bindings",
                              "itest,resource-sets.yaml")
             for cpu in ("cpu1", "cpu2")}
    for cpu, path in paths.items():
        if not os.path.isfile(path):
            return "缺少 %s 的 binding：%s" % (cpu, path)
    if stripped(paths["cpu1"]) != stripped(paths["cpu2"]):
        return "两份 binding 结构不一致（只改一侧，另一核就编不过）"
    text = "\n".join(stripped(paths["cpu1"]))
    if 'compatible: "itest,resource-sets"' not in text:
        return "binding 的 compatible 不对"
    if "phandles" not in text:
        return "binding 里 nodes 不是 phandles：集合只能引用既有节点"
    for bad in ("reg:", "interrupts:", "status:"):
        if bad in text:
            return "binding 里出现 %r：资源集合不是设备" % bad
    for cpu in ("cpu1", "cpu2"):
        prefixes = os.path.join(app, cpu, "dts", "bindings", "vendor-prefixes.txt")
        if not os.path.isfile(prefixes):
            return "缺少 %s" % prefixes
        with open(prefixes, encoding="utf-8") as fh:
            names = {line.split()[0] for line in fh if line.strip()}
        if "itest" not in names:
            return "%s 没登记 itest 这个 vendor prefix" % prefixes
    return None


CASES = [
    ("two_cores", case_two_cores),
    ("enabled_without_pack", case_enabled_without_pack),
    ("missing_selection_line", case_missing_selection_line),
    ("dual_missing_side", case_dual_missing_side),
    ("dependency_disabled", case_dependency_disabled),
    ("budget_overflow", case_budget_overflow),
    ("overlay_guard", case_overlay_guard),
    ("resource_conflict", case_resource_conflict),
    ("capability_unknown", case_capability_unknown),
    ("blocked_and_disabled", case_blocked_and_disabled),
    ("status_blocked_assembles", case_status_blocked_assembles),
    ("status_blocked_disabled", case_status_blocked_disabled),
    ("blocked_without_reason", case_blocked_without_reason),
    ("blocked_without_unblock", case_blocked_without_unblock),
    ("blocked_legacy_unblock", case_blocked_legacy_unblock),
    ("blocked_placeholder_unblock", case_blocked_placeholder_unblock),
    ("unblock_without_blocked", case_unblock_without_blocked),
    ("blocked_manifest_surface", case_blocked_manifest_surface),
    ("blocked_dependency_missing", case_status_blocked_dependency_missing),
    ("blocked_resource_conflict", case_status_blocked_resource_conflict),
    ("blocked_budget_overflow", case_status_blocked_budget_overflow),
    ("blocked_platform_boundary", case_status_blocked_platform_boundary),
    ("execution_blocked_preserved", case_execution_blocked_preserved),
    ("resource_order_independent", case_resource_order_independent),
    ("resources_managed", case_resources_managed),
    ("resources_managed_unregistered", case_resources_managed_unregistered),
    ("resources_reserved", case_resources_reserved),
    ("resources_duplicate_node", case_resources_duplicate_node),
    ("resources_canonical_conflict", case_resources_canonical_conflict),
    ("resources_same_pack_merge", case_resources_same_pack_merge),
    ("resources_digest", case_resources_digest),
    ("resources_dts_consistency", case_resources_dts_consistency),
    ("resources_binding_parity", case_resources_binding_parity),
    ("unmigrated_row", case_unmigrated_row),
    ("pack_boundary", case_pack_boundary),
    ("two_packs_one_id", case_two_packs_one_id),
    ("disabled_pack_not_loaded", case_disabled_pack_not_loaded),
    ("blocked_pack_bad_sources", case_blocked_pack_bad_sources),
    ("blocked_pack_bad_adaptations", case_blocked_pack_bad_adaptations),
    ("blocked_pack_missing_file", case_blocked_pack_missing_file),
    ("blocked_pack_semantics_ok", case_blocked_pack_semantics_ok),
    ("empty_cpu2", case_empty_cpu2),
    ("emit_stable", case_emit_stable),
    ("case_table_identity", case_case_table_identity),
    ("parent_catalog", case_parent_catalog),
    ("parent_mapping", case_parent_mapping),
    ("real_ztest_counts", case_real_ztest_counts),
    ("identifier_tail_newline", case_identifier_tail_newline),
    ("multi_suite_parent", case_multi_suite_parent),
    ("i3c_protocol_key", case_i3c_protocol_key),
    ("timeout_ceiling", case_timeout_ceiling),
    ("cmake_literals", case_cmake_literals),
    ("catalog_macro_arity", case_catalog_macro_arity),
    ("res_agg_host", case_res_agg_host),
    ("res_rsync_host", case_res_rsync_host),
    ("selection_hash_changes", case_selection_hash_changes),
    ("app_mismatch", case_app_mismatch),
    ("core_list_two_instances", case_core_list_two_instances),
    ("blocked_cores", case_blocked_cores),
    ("blocked_cores_all", case_blocked_cores_all),
    ("blocked_cores_no_reason", case_blocked_cores_no_reason),
    ("suite_cores_scope", case_suite_cores_scope),
    ("suite_cores_undeclared", case_suite_cores_undeclared),
    ("scoped_src_and_conf", case_scoped_src_and_conf),
    ("core_without_sources", case_core_without_sources),
    ("macro_generated_cases", case_macro_generated_cases),
    ("registration_conditions", case_registration_conditions),
    ("verify_elf_mismatch", case_verify_elf_mismatch),
    ("header_autodiscovery", case_header_autodiscovery),
    ("headers_incomplete", case_headers_incomplete),
    ("cross_core_digest", case_cross_core_digest),
    ("res_proto_version_sync", case_res_proto_version_sync),
    ("app_inputs_plain", case_app_inputs_plain),
    ("app_inputs_symlink", case_app_inputs_symlink),
    ("app_inputs_symlink_cycle", case_app_inputs_symlink_cycle),
    ("generated_input_source_scope", case_generated_input_source_scope),
    ("generated_input_build_tree", case_generated_input_build_tree),
    ("reconcile_unlisted_source", case_reconcile_unlisted_source),
    ("reconcile_symlink", case_reconcile_symlink),
    ("compile_inputs_manifest", case_compile_inputs_manifest),
    ("tables_clean_out_catalog", case_tables_clean_out_catalog),
    ("tables_success_atomic", case_tables_success_atomic),
    ("tables_fail_no_artifact", case_tables_fail_no_artifact),
    ("tables_fail_restores_previous", case_tables_fail_restores_previous),
    ("generated_input_external_out", case_generated_input_external_out),
    ("generated_scope_out_equivalent", case_generated_scope_out_equivalence),
    ("generated_scope_source_fatal", case_generated_scope_source_scope_still_fatal),
    ("tables_fail_external_rollback", case_tables_fail_external_out_rollback),
    ("make_deps_parse", case_make_deps_parse),
    ("packs_selection_tokens", case_packs_selection_tokens),
]


def run(verbose=False):
    failures = []
    passed = 0
    for name, fn in CASES:
        tmp = tempfile.mkdtemp(prefix="itest_selftest_")
        try:
            problem = fn(tmp, verbose)
        except Exception as exc:                    # noqa: BLE001 - 自测要抓全部
            problem = "%s: %s" % (type(exc).__name__, exc)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)
        if problem:
            failures.append((name, problem))
            if verbose:
                print("FAIL %-28s %s" % (name, problem))
        else:
            passed += 1
            if verbose:
                print("ok   %-28s" % name)
    total = len(CASES)
    print("itest_pkg selftest: %d/%d passed" % (passed, total))
    for name, problem in failures:
        print("  FAIL %s: %s" % (name, problem))
    return 0 if not failures else 1
