# SPDX-License-Identifier: Apache-2.0
"""itest_pkg.model —— 测试包的 schema、校验与双核装配计划。

三层输入（全部属于**应用**，通用层不含任何地址、设备归属或平台布局）
------------------------------------------------------------------------
``<app>/selection.json``   唯一的选择面：tests 下每个逻辑测试一行 enabled 布尔值
``<app>/packs/<id>/suite.yaml``  一个自包含测试包（唯一声明源）
``<app>/platform.yaml``    平台常量：核角色与容量上限、DTS 守卫规则、破坏性能力

产物是一个纯 dict（"plan"），交给 generate.py 落成 CMake 变量 + C 头文件。
本模块不写任何文件。

选择语义
--------
* ``tests`` 的键是 **selection_id**（逻辑测试），值只有 true/false。
* 同一个 selection_id 可以由多个包组成（controller / target / helper）：用户
  只需要一行，装配器把同名的包一起纳入，并自动闭合双核绑定。
* ``false`` 的项**不参与装配**：不编源码、不接 conf/overlay、不算依赖闭包 /
  能力 / 预算。但它的包声明**必须仍能通过基础 schema**（YAML 解析、字段与
  类型、包内路径与扩展名、文件存在、包边界、selection_id 映射）—— 只查启用的
  包等于告诉下一个人“先关掉再塞进去”。
* 校验分两层（见 ``load_pack``）：basic 对每一个登记包成立；semantic（ZTEST
  交叉校验、套件/用例枚举）只对真正进入本次装配的包做。于是未被请求的包（
  enabled=false）的语义缺口不会把日常 check-all 误判成 schema 失败。
* selection.json 可以预先登记尚未适配的测试（enabled=false），这就是完整目录的
  登记方式；``status: blocked`` 与 ``false`` 可以共存（编入也不进批量 vs 根本不编）。

迁移状态（``status``）的语义
--------------------------
``status: blocked`` 只是**迁移状态与诊断元数据**，它回答“这个包的适配做完了没”，
不回答“这一版镜像里装不装它”。装不装由 selection.json 决定：true 就必须编入，
生成器不得因为 status 而自动排除或在装配前硬失败（否则 selection.json 与实际
镜像各说一套，勾上一行 blocked 就只能得到一句“请先改回 false”）。
因此 blocked 必须自证两件事，缺一件就是声明错误：

* ``blocked_reason`` —— 为什么还没适配完（非空）；
* 可执行的解除条件 —— 做到什么就能把 status 改成 ready。结构化字段是
  ``unblock_conditions:``（列表，每行一条）；旧包把这段写在 ``blocked_reason`` 里
  以「解除条件：」开头，仍按 legacy 读法接受（并提示迁移），不因排版差异判失败。

真正的装配硬失败项没有变，与 status 无关：路径/字段/schema 错误、依赖缺失或成环、
资源冲突、预算越界、平台边界（overlay 守卫 / 破坏性能力）。
``execution.class: blocked`` 是另一件事：源码编入，但 runner 不允许启动它。
"""

import hashlib
import json
import os
import re

from . import registration as registration_mod
from . import yamlite
from .dtsguard import check_overlay, load_guard_config

# 框架自身的位置（.../apps/itest/framework）：core/common/port 两核都会编进去，
# 它们是"这一批固件"的编译输入，必须进装配摘要、也必须触发两核重装配。
# 由本文件的位置推出，不写死任何应用/仓库路径。
_THIS_DIR = os.path.dirname(os.path.abspath(__file__))
ITEST_SHARED_ROOT = os.path.dirname(os.path.dirname(_THIS_DIR))
# 框架目录里参与编译的子目录（源码 + 公共协议头都在这里面）。
FRAMEWORK_INPUT_DIRS = ("core", "common", "port")
# 生成器与装配器本身也是输入：换一版生成器 = 换一套装配规则。
FRAMEWORK_EXTRA_INPUTS = (
    (os.path.join("tools", "itest_pkg"), (".py",)),
    (os.path.join("cmake"), (".cmake",)),
)

PACK_SCHEMA = "itest-suite/1"
PLATFORM_SCHEMA = "itest-platform/2"
SELECTION_SCHEMA = "itest-selection/1"

SUITE_CLASSES = ("safe", "peer", "manual", "destructive", "blocked")
RESET_LEVELS = ("none", "hart", "chip")
# 包对资源的声称方式：
#   exclusive —— 同核只此一家（互斥判定按 canonical 集合算）；
#   shared    —— 复用，不参与互斥；
#   managed   —— “我使用这份共享物理资源，但所有权不归我”（运行期 owner 决定
#                切换与仲裁）。因此它**不参与**互斥判定，但必须能在
#                resources.yaml 的 canonical 集合里解析到位，否则就是一条
#                绕过互斥的后门。
RESOURCE_MODES = ("exclusive", "shared", "managed")
CORE_ROLES = ("primary", "secondary")
PEER_ROLES = ("primary", "secondary")
# 按核限定 scope 的 conf/overlay 子目录名：``conf/primary/x.conf`` 只属于主核。
CORE_SCOPE_DIRS = CORE_ROLES

# 标识一律用 \Z 收尾，不用 $。Python 的 $ 会在字符串**末尾换行之前**也匹配，
# 于是 "trng\n" 能通过校验；这个名字随后会被拼进文件名/命令行/Selector，
# 而运行期 shell 收到的只是 "trng" —— 生成期与运行期就不是同一个身份了。
ID_RE = re.compile(r"^[a-z][a-z0-9_]{1,31}\Z")
SUITE_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]{0,47}\Z")

PACK_TOP_KEYS = {
    "schema", "id", "selection_id", "name", "command", "description", "core",
    "blocked_cores",
    "sources", "headers", "includes", "conf", "overlay", "defines", "features",
    "capabilities", "suites", "execution", "peer", "dependencies", "resources",
    "budget", "adaptations", "status", "blocked_reason", "unblock_conditions",
    "logical",
    # 下游装配决策用的可选元数据（2026-11-30，prot 反馈 §7.2）：
    #   interface_rev:   {接口名: revision/口径字符串}，声明本包依赖的平台接口版本
    #   exclusive_engine: [引擎名]，同一引擎的驱动层与 ALT 层不能同时装（不同核同层不算）
    "interface_rev", "exclusive_engine",
}
PACK_REQUIRED = {
    "schema", "id", "selection_id", "name", "command", "core", "sources", "conf",
    "overlay", "defines", "suites", "execution", "dependencies", "resources",
    "budget",
}
EXEC_KEYS = {
    "class", "alone", "dispatch", "reset", "reset_after", "setup", "teardown",
    "timeout_ms",
}
EXEC_REQUIRED = {"class", "reset"}
SUITE_KEYS = {"name", "display", "class", "dispatch", "description", "cores"}

# ------------------------------------------------------- 执行预算的业务上限
#
# 这是**业务**约束，不是平台容量：它回答“一条用户可见的测试最长允许跑多久”。
# 没有上限时，一条写错的 timeout_ms 会把运行期 deadline 放到无穷大，卡死
# 的用例永远等不到超时，整轮判定就变成“无结论”。生成期直接拒绝越界声明，
# 而不是在固件里悄悄放宽。
#
# 单包上限覆盖现有声明里的最大值（240000，perf），父组上限覆盖两包配对
# （i3c 120000 + 120000、perf 240000 + 240000）。
PACK_TIMEOUT_MS_MAX = 300000    # 一个包的 execution.timeout_ms 上限（5 分钟）
PARENT_BUDGET_MS_MAX = 600000   # 一个父组（选择项）的执行预算合计上限（10 分钟）
# ---------------------------------------------------------------- 逻辑测试
#
# 一条 ``logical`` = 用户可见的一个“逻辑测试”。它由若干**端点**共同裁决：
# 端点 = (核, 套件, 用例集合)。运行期只读生成表，不按套件名/前缀/数组位置
# 猜配对。5 类声明覆盖现有全部形态：
#   single      普通单端（本核一个套件，或一个套件的一部分用例）
#   pair        双端配对（controller/target 各一端，按 protocol_key 对齐）
#   service     服务型对端（对端只需在线，不产出 ztest 结果）
#   multi_role  同核多角色（同一核上两个套件共同构成一个逻辑测试）
#   boot_state  跨 boot 状态机（裁决跨复位，端点 kind=boot）
LOGICAL_KEYS = {"id", "label", "category", "protocol", "protocol_key",
                "endpoints", "description"}
LOGICAL_CATEGORIES = ("single", "pair", "service", "multi_role", "boot_state")
ENDPOINT_KEYS = {"role", "pack", "suite", "tests", "required", "kind"}
ENDPOINT_KINDS = ("case", "service", "boot")
PEER_KEYS = {"role", "protocol", "version"}
BUDGET_KEYS = {"rom_kb", "ram_kb", "stack_bytes", "mbox_channels", "shmem_bytes"}

PLATFORM_REQUIRED = {"schema", "cores", "protected_nodes", "protected_labels",
                     "protected_ranges", "forbidden_props", "budget",
                     "destructive_capabilities"}
PLATFORM_KEYS = PLATFORM_REQUIRED | {"allowed_status_props", "description",
                                     "not_provided", "app"}
CORE_KEYS = {"id", "role", "limit", "reserve"}
MEM_KEYS = {"rom_kb", "ram_kb"}
PLATFORM_BUDGET_KEYS = {"max_mbox_channels", "max_shmem_bytes"}
NOT_PROVIDED_KEYS = {"capability", "reason"}

SELECTION_TOP_KEYS = {"schema", "app", "description", "tests"}

# ------------------------------------------------------------ 物理资源集合
#
# ``<app>/resources.yaml``（**可选**）：测试侧的物理资源集合描述 —— “哪些既有
# SoC 节点/引脚在物理上是同一份资源”。它不描述设备（没有地址/status/驱动），
# DTS 侧（<app>/<cpu>/boards/itest_resources.dtsi）用 phandle 引用既有节点，
# 两边由 host 回归逐集合对账。
#
# 为什么需要它：包的 ``resources[].id`` 一直只是一个字符串，互斥判定按
# (核, 字符串) 算，于是同一个物理资源的不同名字彼此看不见（``i3c5`` 与
# ``i2c5`` 是同一对复用引脚）。
# 本文件把它们归并成 canonical 集合，生成期冲突判定与运行期资源表都按集合算。
RESOURCE_SCHEMA = "itest-resources/1"
RESOURCE_TOP_KEYS = {"schema", "description", "sets"}
RESOURCE_SET_KEYS = {"id", "kind", "cores", "nodes", "pins", "claims", "mode",
                     "description"}
RESOURCE_SET_REQUIRED = {"id", "kind", "cores", "nodes", "mode"}
# managed  —— 可被包声称（运行期 owner 不在此层实现）；
# reserved —— 平台保留（TPM strap 一类），任何包都不得声称。
RESOURCE_SET_MODES = ("managed", "reserved")
# 种类是封闭枚举（写错种类要当场报错，而不是静默接受）：新增一类资源时
# 这里、resources.yaml 与 itest,resource-sets.yaml 的 kind 说明三处一起改。
RESOURCE_KINDS = ("i3c_i2c", "gpio")
RESOURCE_CPUS = ("cpu1", "cpu2")
# 集合成员只能是既有节点的 **label**：不带 &、不带 @单元地址。带地址或路径就是
# 在描述一个新设备，而不是引用板上已有的那个。
RESOURCE_NODE_RE = re.compile(r"^[a-z][a-z0-9_]{1,31}\Z")
RESOURCE_PIN_RE = re.compile(r"^P[A-Z][0-9]{2}\Z")

PACK_ENTRIES = {"src", "conf", "overlay", "suite.yaml"}
PACK_FORBIDDEN = {"CMakeLists.txt", "prj.conf", "Kconfig", "cmake"}
# 平铺形态里包目录自己带一个 CMakeLists.txt（源码清单与源码同级），所以只禁
# prj.conf / Kconfig / cmake 片段 —— 包仍然不能带自己的构建入口。
PACK_FORBIDDEN_FLAT = PACK_FORBIDDEN - {"CMakeLists.txt"}

# 平铺形态的包目录名前缀：<app>/cpuN/src/test_<id>/。
PACK_DIR_PREFIX = "test_"

# 包的**迁移状态**，与 execution.class 无关：
#   ready   —— 适配做完了（源码/声明/依赖/容量都齐）；是否默认打开由 selection.json 决定。
#   blocked —— 适配还没做完（设备归属、API 版本、缺依赖、安全边界、互斥配置、容量）。
#              必须写 blocked_reason + 可执行的解除条件；但它**不阻止装配**：
#              selection.json 说 true，就照样编进镜像，把原因与解除条件写进
#              告警 / summary / manifest。
# 为什么不用 execution.class: blocked：那个值是"编进镜像但不允许 runner 启动"的
# 执行属性，与"迁移到哪一步"无关。两件事混在一个字段里，就再也说不清到底
# 能不能编、能不能跑。
PACK_STATUS = ("ready", "blocked")

# blocked 的第二个要件：**可执行的解除条件**。结构化字段是 unblock_conditions:
# （列表，每行一条“做到什么就能改成 ready”的步骤/判据）。旧包把这段写在
# blocked_reason 的「解除条件：」段落里，_unblock_from_reason 保留该读法并提示迁移。
UNBLOCK_KEY = "unblock_conditions"
_UNBLOCK_SECTION_RE = re.compile(
    r"(?:解除条件|解除阻塞条件|unblock(?:ing)?\s+conditions?)"
    r"[^:：\n]{0,40}[:：]",
    re.I)
# 只说不做：这些“条件”等于没写，解除时没人能照着执行。
_UNBLOCK_PLACEHOLDERS = frozenset((
    "todo", "tbd", "tba", "n/a", "na", "none", "null", "-", "--", "?", "？",
    "无", "待定", "待补充", "以后再说", "unknown",
))

CPU_SUFFIXES = ("cpu1", "cpu2")


class Diagnostics(object):
    """收集所有问题，最后一次性抛出，避免"改一个报一个"。"""

    def __init__(self):
        self.errors = []
        self.warnings = []

    def err(self, where, message):
        self.errors.append("%s: %s" % (where, message))

    def warn(self, where, message):
        self.warnings.append("%s: %s" % (where, message))

    def ok(self):
        return not self.errors

    def raise_if_bad(self):
        if self.errors:
            raise ValidationError(self.errors, self.warnings)


class ValidationError(Exception):
    def __init__(self, errors, warnings):
        self.errors = list(errors)
        self.warnings = list(warnings)
        body = "\n".join("  ERROR %s" % e for e in self.errors)
        if self.warnings:
            body += "\n" + "\n".join("  WARN  %s" % w for w in self.warnings)
        super().__init__("测试包/选择校验失败：\n" + body)


# ------------------------------------------------------------------ helpers

def _as_list(value, where, diag, key):
    if value is None:
        return []
    if isinstance(value, list):
        return value
    diag.err(where, "%s 必须是列表（用 - 或 [a, b]），收到 %r" % (key, value))
    return []


def _as_str(value, where, diag, key):
    if value is None:
        return ""
    if isinstance(value, str):
        return value
    diag.err(where, "%s 必须是字符串，收到 %r" % (key, value))
    return ""


def _as_int(value, where, diag, key, default=None):
    if value is None:
        return default
    if isinstance(value, bool) or not isinstance(value, int):
        diag.err(where, "%s 必须是整数，收到 %r" % (key, value))
        return default
    return value


def _unknown_keys(obj, allowed, where, diag, what):
    if not isinstance(obj, dict):
        diag.err(where, "%s 必须是映射（key: value），收到 %r" % (what, obj))
        return
    extra = sorted(set(obj) - allowed)
    if extra:
        diag.err(where, "%s 里有未知键 %s（允许：%s）"
                 % (what, extra, sorted(allowed)))


def _missing_keys(obj, required, where, diag, what):
    if not isinstance(obj, dict):
        return
    # 空列表 / 空字符串都是合法的"没有"，只有缺键或 null 才算漏写。
    missing = sorted(k for k in required if obj.get(k) is None or obj.get(k) == "")
    if missing:
        diag.err(where, "%s 缺少必填键 %s" % (what, missing))


def _rel_within(base, rel, where, diag, what, must_exist=True):
    """把包内相对路径解析成绝对路径，并保证没有越界。"""
    if os.path.isabs(rel) or ".." in rel.split("/"):
        diag.err(where, "%s 必须是包内相对路径，且不能含 '..'：%r" % (what, rel))
        return None
    path = os.path.normpath(os.path.join(base, rel))
    root = os.path.normpath(base)
    if path != root and not path.startswith(root + os.sep):
        diag.err(where, "%s 越出包目录：%r" % (what, rel))
        return None
    if must_exist and not os.path.isfile(path) and not os.path.isdir(path):
        diag.err(where, "%s 指向的文件不存在：%r" % (what, rel))
        return None
    return path


def _dedup(items):
    seen, out = set(), []
    for item in items:
        if item not in seen:
            seen.add(item)
            out.append(item)
    return out


# --------------------------------------------------------- 迁移状态（blocked）

def _unblock_entries(value, where, diag, key=UNBLOCK_KEY):
    """``unblock_conditions`` → 非空字符串列表（单个字符串也接受）。"""
    if value is None:
        return []
    raw = value if isinstance(value, list) else [value]
    out = []
    for item in raw:
        text = (_as_str(item, where, diag, "%s[]" % key) or "").strip()
        if not text:
            diag.err(where, "%s 的元素不能为空（每行一条可执行的解除步骤/判据）"
                     % key)
            continue
        if text.lower() in _UNBLOCK_PLACEHOLDERS:
            diag.err(where, "%s 的元素 %r 只是占位符：解除条件必须写清“做到什么”"
                            "就能把 status 改成 ready" % (key, text))
            continue
        out.append(text)
    return out


def _unblock_from_reason(reason):
    """legacy 读法：blocked_reason 里以「解除条件：」开头的那一段。

    早于 unblock_conditions 字段的包把解除条件写在原因正文里。排版不同不等于
    没写（现有写入形式有「解除条件：」「解除条件（按顺序）：」两种），所以这里
    按关键词定位、取到结尾作为一条 legacy 条件；但只在结构化字段缺席时兜底，
    并提示迁移。
    """
    text = " ".join((reason or "").split())
    match = _UNBLOCK_SECTION_RE.search(text)
    if match is None:
        return []
    body = text[match.end():].strip()
    return [body] if body else []


def _migration_status(raw, where, diag, warn_legacy=False):
    """解析 status / blocked_reason / unblock_conditions 的一致组合。

    返回 ``(status, reason, unblock_conditions, unblock_source)``。source 是
    ``"declared"``（结构化字段）、``"reason"``（legacy 段落）或 None。
    这三件东西在 peek 与 load 两处都要成立，所以抽成同一个函数，避免两处规则漂移。
    """
    status = _as_str(raw.get("status"), where, diag, "status") or "ready"
    if status not in PACK_STATUS:
        diag.err(where, "status 只能是 %s，收到 %r" % (list(PACK_STATUS), status))
    reason = _as_str(raw.get("blocked_reason"), where, diag, "blocked_reason")
    declared = _unblock_entries(raw.get(UNBLOCK_KEY), where, diag)
    source = "declared" if declared else None
    if status == "blocked":
        # 这两条对 enabled=false 的行也成立：blocked_reason 与解除条件是给人看的
        # 交接信息，不是“打开以后才需要”的装饰。
        if not reason.strip():
            diag.err(where, "status: blocked 必须写 blocked_reason（即使这一行是 false）")
        if not declared:
            legacy = _unblock_from_reason(reason)
            if legacy:
                declared, source = legacy, "reason"
                if warn_legacy:
                    diag.warn(where, "status: blocked 的解除条件写在 blocked_reason 里"
                                     "（旧写法，仍然认）；建议迁到 %s:（每行一条），"
                                     "它会作为结构化字段进 summary/manifest"
                              % UNBLOCK_KEY)
            elif reason.strip():
                diag.err(where, "status: blocked 必须给出可执行的解除条件：写 %s:"
                                "（每行一条“做到什么就能把 status 改成 ready”的步骤/"
                                "判据），或在 blocked_reason 里以「解除条件：」开头写一段"
                         % UNBLOCK_KEY)
    else:
        if reason.strip():
            diag.err(where, "blocked_reason 只在 status: blocked 时允许出现")
        if declared:
            diag.err(where, "%s 只在 status: blocked 时允许出现" % UNBLOCK_KEY)
            declared, source = [], None
    return status, reason, declared, source


# ------------------------------------------------- 真实编译输入（摘要与依赖）
#
# 装配摘要必须覆盖"实际参与编译的文件"，而不是 suite.yaml 里手写的那份
# headers 清单 —— 那份清单一漏（甚至根本不写），改协议头就既不改摘要、也不
# 触发重编，两核镜像会静默配成"不同一批"。所以这里做三件事：
#   1) ``src/`` 下的 .h 全自动发现（不要求人再列一遍）；
#   2) 沿着 ``#include "…"`` 把工程内真实被包含的头递归解析出来；
#   3) 框架 core/common/port + 生成器/装配器本身作为共享输入固定纳入。
# 构建期还会用编译器的 -M 依赖再校一遍（cli.py --tables），任何"编译器看到
# 但清单里没有"的工程内文件都是硬错误。

_INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')
_LOCAL_INCLUDE_SUFFIXES = (".h", ".hpp", ".inc")


BUILD_TREE_MARKER = "CMakeCache.txt"


def is_build_tree(path):
    """``path`` 是不是一个**构建树**（CMake 已配置过的目录）。

    构建树由配置步骤显式写出 ``CMakeCache.txt``，这就是它区别于源码目录的结构
    性证据。按目录名（``build``）判断是错的：源码树里完全可能存在同名目录，
    而构建目录也完全可以叫 ``out`` / ``cmake-build``。
    """
    return os.path.isfile(os.path.join(path, BUILD_TREE_MARKER))


def _walk_scope(base, skip_dirs=(), skip_trees=True, skipped_trees=None,
                skip_prefixes=()):
    """遍历 ``base`` 下的目录与文件（**跟随作用域内的目录软链**），顺序稳定。

    为什么不用 ``os.walk``：它默认 ``followlinks=False``，而稳定投影
    （``build/verifyNNN-src/arot2-app-project/apps/itest/<app>``）把 ``cpu1`` /
    ``cpu2`` / ``packs`` 都做成指回源码树的软链 —— 于是“实际参与编译的源码”
    一个都扫不到：输入清单漏项、装配摘要不变、构建期对账也看不见（静默漏项）。

    软链的边界就是“解析后到得了的真实目录”本身（投影里的软链本来就指向应用
    自己的源码树，不是任意路径），安全靠下面三条保证：
      * 去重：同一个真实目录被两条路径指到只进一次（同一文件不会计两遍）；
      * 防循环：软链指回祖先时先命中 ``seen`` 直接跳过，不会无限遍历；
      * 稳定：目录名按字典序深度优先，输出与文件系统返回顺序无关。

    ``skip_trees``：跳过构建树（见 ``is_build_tree``）并把它记进
    ``skipped_trees``。构建树里的文件是**派生物**，不是源码输入：把它们算进
    源码作用域会让清单/摘要随“用哪个构建目录”漂（两核构建目录不同 → 摘要必
    然不同），而它们真正的来源（源码 + 生成器）本来就在摘要输入里。

    返回 ``[(目录路径, [文件名…]), …]``：目录路径保留调用方给的那条路径
    （软链下的字面路径），这样包内 ``headers:`` 的相对路径比较仍然成立。
    """
    out = []
    if not os.path.isdir(base):
        return out
    seen = set()
    stack = [base]
    while stack:
        current = stack.pop()
        try:
            info = os.stat(current)          # 跟随软链：拿到真实目录的身份
        except OSError:
            continue
        key = (info.st_dev, info.st_ino)
        if key in seen:
            continue                         # 重复指向 / 环回祖先：只进一次
        seen.add(key)
        if current != base and skip_trees and is_build_tree(current):
            if skipped_trees is not None:
                skipped_trees.append(os.path.realpath(current))
            continue                         # 构建树：派生物，不算源码输入
        try:
            names = sorted(os.listdir(current))
        except OSError:
            continue
        files = []
        subdirs = []
        for name in names:
            path = os.path.join(current, name)
            if os.path.isdir(path):          # 软链目录在这里同样为真
                if (name not in skip_dirs and
                        not (skip_prefixes and name.startswith(skip_prefixes))):
                    subdirs.append(path)
            else:
                files.append(name)
        out.append((current, files))
        stack.extend(reversed(subdirs))      # 反向压栈 → 出栈顺序即字典序
    return out


def _walk_files(base, suffixes=None):
    """递归列出 ``base`` 下的文件（跳过 __pycache__），顺序稳定。

    跟随作用域内目录软链、按真实文件去重（见 ``_walk_scope``）；返回值仍是
    “沿给定 base 拼出的路径”，调用方自己决定要不要 realpath。
    """
    out = []
    seen = set()
    for dirpath, filenames in _walk_scope(base, ("__pycache__",)):
        for name in filenames:
            if suffixes and not name.endswith(tuple(suffixes)):
                continue
            path = os.path.join(dirpath, name)
            real = os.path.realpath(path)
            if real in seen:
                continue
            seen.add(real)
            out.append(path)
    return out


def discover_pack_headers(srcdir):
    """``src/`` 下全部 .h（递归）—— 包头不再需要人工清单。"""
    return _walk_files(srcdir, (".h",))


def framework_inputs():
    """两核都会编进去的框架文件 + 生成器自身（共享输入）。"""
    out = []
    for name in FRAMEWORK_INPUT_DIRS:
        out.extend(_walk_files(os.path.join(ITEST_SHARED_ROOT, name),
                               (".c", ".h")))
    for rel, suffixes in FRAMEWORK_EXTRA_INPUTS:
        out.extend(_walk_files(os.path.join(ITEST_SHARED_ROOT, rel), suffixes))
    return [os.path.realpath(p) for p in out if os.path.isfile(p)]


# 应用自身的编译输入：两核共用的公共设施（common/）、各核 src/、板级 conf/overlay、
# CMake 片段。这些也是“这一批固件”的一部分 —— 改了它们却不改摘要，就仍然能
# 拿旧的对核登记当权威表。
APP_INPUT_SUFFIXES = (".c", ".h", ".hpp", ".inc", ".conf", ".overlay",
                      ".dts", ".dtsi", ".ld", ".cmake", ".S", ".s", ".lds")
# 不扫的目录：
#   packs/     —— 包输入要按“启用实例”算，关掉的包不能改一行就换摘要
#   test_*/    —— 平铺形态的包目录（cpuN/src/test_<id>）同理，见 app_inputs
#   projects/  —— 历史工程（已移到 apps/itest/legacy/driver_test），不是本应用的编译输入
#
# 这里**只按语义**排除，不按名字排除构建目录：叫 ``build`` 的目录完全可能是源码
# 目录（按名字跳过会静默漏项），真正的构建树由 ``is_build_tree`` 结构化判定。
APP_INPUT_SKIP_DIRS = ("packs", "projects", "legacy", ".git", "__pycache__")


def app_inputs(root):
    """应用自身（打包之外）的编译输入：源码 / 头 / conf / overlay / cmake。

    不写白名单：白名单就是下一个漏项。只按后缀收文件，跳过 packs/ 与 projects/
    （前者按启用实例算，后者是历史工程）。

    遍历走 ``_walk_scope``：稳定投影里 ``cpu1`` / ``cpu2`` / ``packs`` 是指回
    源码树的软链，``os.walk`` 不跟就会把两核的全部源码都漏掉（含
    ``cpu2/src/itest/port/itest_port_cpu2_app.c`` 这类实际参与编译的文件）。
    一律按真实路径去重后排序返回：同一文件不能因为被两条路径指到而计两遍，
    清单条数也不能取决于是从投影根还是真实根扫描。
    """
    out = set()
    # 平铺形态的包目录（cpuN/src/test_<id>）与 packs/ 同一条口径：包的编译输入
    # 只按“本次装配的实例”从 pack["input_abs"] 纳入，关掉的包改一行不改摘要。
    for dirpath, filenames in _walk_scope(root, APP_INPUT_SKIP_DIRS,
                                          skip_trees=True,
                                          skip_prefixes=(PACK_DIR_PREFIX,)):
        for name in filenames:
            if not name.endswith(APP_INPUT_SUFFIXES):
                continue
            path = os.path.join(dirpath, name)
            if os.path.isfile(path):
                out.add(os.path.realpath(path))
    return sorted(out)


def app_build_trees(root):
    """应用目录**内部**构建树的真实路径（按 ``is_build_tree`` 判定，排序去重）。

    构建期对账要用它把“派生依赖”与“源码依赖”分开：构建树里的头是用生成规则
    产出的，改源码/改生成器就会重算，把它并入摘要反而会让摘要取决于构建目录。
    """
    skipped = []
    _walk_scope(root, APP_INPUT_SKIP_DIRS, skip_trees=True,
                skipped_trees=skipped)
    return sorted({os.path.realpath(p) for p in skipped})


def app_scope_roots(root):
    """应用作用域覆盖到的**真实目录**集合（同样跟随作用域内目录软链）。

    构建期对账（``cli._reconcile_inputs``）与 ``#include`` 归属判断都只认这个
    集合里的路径：编译器 ``-M`` 报出来的是**真实源码路径**，若拿
    ``realpath(root)`` 当作用域，投影里的 cpu1/cpu2/packs 全部落在作用域外 ——
    这些文件既不进清单也不报漏项，正是静默漏项的来源。

    应用内的构建树（``is_build_tree``）不算源码作用域：里面的文件是派生物，
    由 ``app_build_trees`` 单独列出，构建期对账只登记它们、不收进摘要。
    """
    roots = set()
    for dirpath, _filenames in _walk_scope(root, skip_trees=True):
        roots.add(os.path.realpath(dirpath))
    return sorted(roots)


def path_in_roots(path, roots):
    """``path`` 是否落在 ``roots``（真实目录）里的某一个之下。两边都先 realpath。"""
    real = os.path.realpath(path)
    for base in roots:
        if real == base or real.startswith(base + os.sep):
            return True
    return False


# ------------------------------------------------- 显式输出根的生成依赖作用域
#
# 构建期 ``--tables`` 的产物根（``--out``）可以落在应用目录**之外**的独立构建
# 目录里（实测：``build/verifyNNN/cpu2/itest_gen/driver_test/itest_catalog.h``）。
# ``app_build_trees`` 只发现应用目录**内部**的构建树，于是这些生成头既不在源码
# 作用域、也不在构建树里 —— 对账会把它们当“作用域外的 SDK 文件”静默忽略，
# ``deps.generated`` 永远是空的（任务 175 的现场）。
#
# 这个根只能由命令行传进来：它记的是“本次构建的输出根”，不是目录名约定，所以
# 不按 ``itest_catalog.h`` 或某个固定子目录名去猜。

GENERATED_SCOPE_OUT = "out"
GENERATED_SCOPE_BUILD_TREE = "app-build-tree"


def generated_scope_roots(out_root):
    """本次显式输出根（``--out``）—— 结构化生成依赖作用域（真实路径）。

    产物目录是生成器独占的（产物里已写明“勿手改”），因此它下面的文件按定义都
    是这一批固件的派生物：**登记**（带内容戳）、**不进摘要**。
    """
    if not out_root:
        return []
    return [os.path.realpath(out_root)]


def generated_scope_path(path, scope_root, cpu):
    """生成依赖的**规范路径**：``<cpu>/<相对输出根的正斜杠相对路径>``。

    三条要求，缺一条就不是“可对账的证据”：
      * 确定：只取 realpath 后的相对位置，与字面路径 / 当前工作目录无关；
      * 区分本核：前缀是本核 id，cpu1 / cpu2 各自的同名产物不会合成同一条；
      * 可比：两个不同的 out **绝对**路径下同布局的产物给出逐字相同的规范
        路径 —— 用绝对路径登记会让证据随构建目录漂（两核的输出根本来就不同）。

    因此这里既不写 out 根的绝对前缀，也不对任何具体文件名（如
    ``itest_catalog.h``）或子目录名特判：规则只认“在不在这个根下”。
    不在 ``scope_root`` 之下时返回 ``None``：那是别的作用域的事，不在这里改口径。
    """
    root = os.path.realpath(scope_root)
    real = os.path.realpath(path)
    try:
        rel = os.path.relpath(real, root)
    except ValueError:
        # LOCAL(810): realpath() on Windows keeps the drive, and relpath()
        # raises when the two paths sit on different drives (toolchain on C:,
        # build tree on D:).  A path on another drive is outside this scope.
        return None
    if rel == os.curdir:
        return None
    parts = rel.split(os.sep)
    if parts[0] == os.pardir:
        return None
    return "/".join([cpu] + parts)


def _include_search_dirs(pack):
    """``#include "x.h"`` 的查找顺序（与 Zephyr 侧的 -I 顺序一致）。"""
    dirs = [pack["srcdir"]]
    dirs.extend(pack.get("inc_abs") or [])
    for name in FRAMEWORK_INPUT_DIRS:
        dirs.append(os.path.join(ITEST_SHARED_ROOT, name))
    return [os.path.normpath(p) for p in dirs]


def resolve_local_includes(paths, search_dirs, tracked_roots, max_depth=24):
    """把源码/头里的 ``#include`` 解析成**工程内**真实文件（递归）。

    只收落在 ``tracked_roots`` 里的文件（应用目录 + 框架目录）：Zephyr / 工具链
    头文件不是本项目的装配输入，把它们算进摘要只会让摘要随 SDK 变化而漂。
    解析不到的 include 一律忽略（那是系统头，交给编译器）。
    """
    roots = [os.path.realpath(r) for r in tracked_roots]

    def tracked(path):
        for root in roots:
            if path == root or path.startswith(root + os.sep):
                return True
        return False

    found = set()
    queue = [(p, 0) for p in paths]
    seen = set()
    while queue:
        path, depth = queue.pop()
        real = os.path.realpath(path)
        if real in seen or depth > max_depth:
            continue
        seen.add(real)
        try:
            with open(real, "r", encoding="utf-8", errors="replace") as fh:
                lines = fh.readlines()
        except OSError:
            continue
        here = os.path.dirname(real)
        for line in lines:
            m = _INCLUDE_RE.match(line)
            if m is None:
                continue
            name = m.group(1).strip()
            if not name or name.startswith("/"):
                continue
            for base in [here] + search_dirs:
                cand = os.path.normpath(os.path.join(base, name))
                if not os.path.isfile(cand):
                    continue
                cand_real = os.path.realpath(cand)
                if not tracked(cand_real):
                    continue
                if cand_real not in found:
                    found.add(cand_real)
                    if cand_real.endswith(_LOCAL_INCLUDE_SUFFIXES):
                        queue.append((cand_real, depth + 1))
                break
    return found


def _roles_from(value, where, diag, key):
    """``core:`` 既接受单个角色，也接受角色列表（同一源码树按核实例化）。

    为什么允许列表：mbedtls 的硬件 ALT 与 OTBN ALT 是同一个 TU 里的两条并列
    ``#if``，一份 ELF 只能一个后端；但**源码是同一套**。按核实例化让一份
    ``src/`` 服务两个核，只有 conf/overlay 按核分支（``conf/primary/…``）。
    不复制两份源码目录，也不靠命名字符串拼接来猜归属。
    """
    if value is None:
        return []
    raw = value if isinstance(value, list) else [value]
    roles = []
    for item in raw:
        role = _as_str(item, where, diag, key)
        if not role:
            continue
        if role not in CORE_ROLES:
            diag.err(where, "%s 的元素只能是 %s，收到 %r"
                     % (key, list(CORE_ROLES), role))
            continue
        if role in roles:
            diag.err(where, "%s 里 %r 重复" % (key, role))
            continue
        roles.append(role)
    if not roles:
        diag.err(where, "%s 不能为空（至少要指定一个核）" % key)
    return roles


def _scoped_split(paths, base, prefix=""):
    """把路径拆成（共享, {角色: [路径]}）。

    两条路径形态都认：
      * conf/overlay —— ``conf/primary/x.conf``：prefix 先剥掉 ``conf/``，
        再看下一段是不是角色名。
      * sources     —— ``src/primary/x.c``：prefix 为空，首段就是角色名。
    不带角色目录的文件对所有实例生效。这样同一份源码/同一套头文件换后端
    只需换目录，不用在 suite.yaml 里写两份并列清单（写两份就会不同步）。
    """
    shared, by_core = [], {}
    for path in paths:
        rel = os.path.relpath(path, base).replace(os.sep, "/")
        if prefix:
            if not rel.startswith(prefix):
                shared.append(path)
                continue
            rel = rel[len(prefix):]
        head, _sep, tail = rel.partition("/")
        if tail and head in CORE_SCOPE_DIRS:
            by_core.setdefault(head, []).append(path)
        else:
            shared.append(path)
    return shared, by_core


def _instantiate(template, core, key):
    """把一个（可能多核的）包模板落成一个核上的实例。

    实例就是原来的 pack dict，只是把 ``core`` 钉死、把 conf/overlay 换成
    本核那一组，并带上 ``instance``（唯一键）与 ``pack_id``（目录名）。
    下游所有校验/计划都只认实例，因此不需要在每个地方再判断"这是第几个核"。
    """
    inst = dict(template)
    inst["core"] = core
    inst["cores"] = [core]
    inst["instance"] = key
    inst["pack_id"] = template["id"]
    inst["conf_abs"] = template["conf_shared"] + template["conf_by_core"].get(core, [])
    inst["overlay_abs"] = template["overlay_shared"] + \
        template["overlay_by_core"].get(core, [])
    # 源码同样可以按核限定（``src/secondary/peer.c``）：厂家 itest_slots.h 就是
    # `ITEST_SRC(perf, cpu1, …)` / `ITEST_SRC(perf, cpu2, …)` 这样逐核列的。
    # 不写角色目录的源码对所有实例生效（mbedtls 就是一套源码两核各编一次）。
    inst["src_abs"] = template["src_shared"] + template["src_by_core"].get(core, [])
    # 套件也可以按核限定（``cores: [secondary]``）：同一个源文件在两个核上
    # 被不同的 Kconfig 路由截断，编进去的 ZTEST_SUITE 就不一样。声明层把
    # "只在哪个核上存在"写清楚，避免运行期去 run 一个本核根本没编进去的套件。
    inst["suites"] = [s for s in template["suites"]
                      if not s["cores"] or core in s["cores"]]
    if len(template["cores"]) > 1:
        inst["where"] = "%s[%s]" % (template["where"], core)
    return inst


# ------------------------------------------------------- ZTEST_SUITE 交叉校验

def _macro_table(src_paths, headers):
    """收集 ``#define NAME 0|1`` —— 只认 0/1，其它值不参与条件求值。"""
    table = {}
    pattern = re.compile(r"^\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)\s+([01])\s*(?:/[/*].*)?$")
    for path in list(src_paths) + list(headers):
        try:
            with open(path, "r", encoding="utf-8", errors="replace") as fh:
                for line in fh:
                    m = pattern.match(line)
                    if m:
                        table[m.group(1)] = int(m.group(2))
        except OSError:
            continue
    return table


def _eval_cond(expr, macros):
    expr = expr.strip()
    m = re.match(r"^defined\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)$", expr)
    if m:
        # LOCAL(810): 宏表只收包内源码/头文件里的 ``#define X 0|1``；CONFIG_*
        # 与第三方头（mbedtls 的 MBEDTLS_SELF_TEST 等）都不在表里。原先一律
        # 当"未定义"会把每个 Kconfig 门控的 ZTEST 静默判成没编入，与本函数
        # "判不出来就归入 unknown" 的约定相反。未知一律返回 None，交给调用方
        # 走 unknown 分支（构建期 --tables 用真实 preproc 结果才是权威）。
        return None if m.group(1) not in macros else True
    m = re.match(r"^!\s*([A-Za-z_][A-Za-z0-9_]*)$", expr)
    if m:
        return None if m.group(1) not in macros else not macros[m.group(1)]
    if expr in ("0", "1"):
        return expr == "1"
    if re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", expr):
        return None if expr not in macros else bool(macros[expr])
    return None


# ------------------------------------------------- 用例级枚举（稳定 case_id）
#
# 逐 case 结果同步要求两侧对"同一个用例"算出同一个数，而链接顺序、注册顺序
# 都不能作为身份（重排一次就全变）。所以身份只用规范串：
#
#   <app>/<core>/<suite>/<test>
#
# 其中 <test> 在"该套件只注册一个用例"时规范化为 "*"：I3C target 那 34 项
# 用 `#define TGT_ZTEST(item) ZTEST(item, item)` 生成，源码里没有稳定的用例
# 名可枚举；用"套件只有一个用例"这条判据，两侧一定得出同一个 token。

ZTEST_CALL_RE = re.compile(
    r"(?<![\w.])ZTEST\s*\(\s*([A-Za-z_]\w*)\s*,\s*([A-Za-z_]\w*)\s*\)")
# 转发宏的形参个数不设上限：i3c_controller 的 WRITE_STOP_READ_TEST(id, name, len)
# 有 3 个形参、READ_UNDERRUN_TEST(id, name, short_len, read_len) 有 4 个 —— 旧版
# 正则只认 1~2 个，于是这 7 条宏生成的用例被静默漏掉（27/34）。
WRAP_DEFINE_RE = re.compile(
    r"^\s*#\s*define\s+([A-Za-z_]\w*)\s*"
    r"\(\s*([A-Za-z_]\w*(?:\s*,\s*[A-Za-z_]\w*)*)\s*\)\s*(.*)$")
COND_RE = re.compile(r"^\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)$")


def _logical_lines(path):
    """把反斜杠续行接起来 —— 宏定义与调用经常跨行。"""
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            raw = fh.read().splitlines()
    except OSError:
        return []
    out, buf = [], ""
    for line in raw:
        stripped = line.rstrip()
        if stripped.endswith("\\"):
            buf += stripped[:-1] + " "
            continue
        out.append(buf + line)
        buf = ""
    if buf:
        out.append(buf)
    return out


def _ztest_wrappers(src_paths, headers):
    """一层转发宏：``#define NAME(a, b) ZTEST(a, b)`` -> {NAME: (params, body)}。

    只认"宏体就是一次 ZTEST 调用"的最简形态：再绕一层就无法静态求值了，
    这种情况走 unknown 分支（调用方按 warn 处理，运行期仍用 "*" 兜底）。
    """
    table = {}
    for path in list(src_paths) + list(headers):
        for line in _logical_lines(path):
            m = WRAP_DEFINE_RE.match(line)
            if m is None:
                continue
            params = [p.strip() for p in m.group(2).split(",")]
            call = ZTEST_CALL_RE.search(m.group(3))
            if call is None:
                continue
            table[m.group(1)] = (params, (call.group(1), call.group(2)))
    return table


def collect_ztest_cases(src_paths, headers):
    """返回 ``{suite: [test, ...]}``（只收确定编入的用例）。

    条件求值与 collect_ztest_suites 同一套轻量规则：只信同包源码/头文件里
    的 ``#define X 0|1``，判不出来就当作没编入（套件那边会报 unknown）。
    """
    wrappers = _ztest_wrappers(src_paths, headers)
    cases = {}

    def add(suite, test):
        got = cases.setdefault(suite, [])
        if test not in got:
            got.append(test)

    for path in src_paths:
        macros = _macro_table([path], headers)
        stack = []
        for line in _logical_lines(path):
            cm = COND_RE.match(line)
            if cm:
                kind, rest = cm.group(1), cm.group(2).strip()
                if kind in ("if", "ifdef", "ifndef"):
                    if kind == "ifdef":
                        cond = rest.split()[0] in macros if rest else None
                    elif kind == "ifndef":
                        cond = (rest.split()[0] not in macros) if rest else None
                    else:
                        cond = _eval_cond(rest, macros)
                    stack.append(cond)
                elif kind == "elif":
                    if stack:
                        stack[-1] = _eval_cond(rest, macros) \
                            if stack[-1] is False else stack[-1]
                elif kind == "else":
                    if stack:
                        top = stack[-1]
                        stack[-1] = None if top is None else (not top)
                elif kind == "endif":
                    if stack:
                        stack.pop()
                continue
            if line.lstrip().startswith("#"):
                continue  # 其它预处理行（宏定义本身不算用例）
            if not all(c is True for c in stack):
                continue
            for call in ZTEST_CALL_RE.finditer(line):
                add(call.group(1), call.group(2))
            for name, (params, body) in wrappers.items():
                pat = re.compile(r"(?<![\w])%s\s*\(([^()]*)\)" % re.escape(name))
                for m in pat.finditer(line):
                    args = [a.strip() for a in m.group(1).split(",")]
                    if len(args) != len(params):
                        continue
                    env = dict(zip(params, args))
                    suite = env.get(body[0], body[0])
                    test = env.get(body[1], body[1])
                    if not (re.match(r"^[A-Za-z_]\w*$", suite) and
                            re.match(r"^[A-Za-z_]\w*$", test)):
                        continue
                    add(suite, test)
    for suite in cases:
        cases[suite] = sorted(cases[suite])
    return cases


def case_token(tests):
    """套件级用例列表 -> 该套件在结果表里用的 test token 列表。

    判据与运行期 itest_casecap 完全一致：只有一个用例时写 "*"，多个用例时
    逐个用真实用例名，一个都没有就是没有任何行（绝不合成）。
    """
    return registration_mod.case_token(tests)


def collect_ztest_suites(src_paths, headers):
    """返回 (确定编入的套件名集合, 条件无法判定时见过的套件名集合)。

    只做 ``#if``/``#ifdef``/``#else``/``#endif`` 的**轻度**求值：宏值来自同包
    源码/头文件里的 ``#define X 0|1``。判不出来就归入 "unknown"，宁可漏也不
    误报——但 ``#if 0`` 这种一眼假的一定要排掉。
    """
    active, unknown = set(), set()
    suite_re = re.compile(r"^\s*ZTEST_SUITE\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)")
    cond_re = re.compile(r"^\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)$")
    for path in src_paths:
        macros = _macro_table([path], headers)
        stack = []          # 每层: True/False/None
        try:
            with open(path, "r", encoding="utf-8", errors="replace") as fh:
                for line in fh:
                    cm = cond_re.match(line)
                    if cm:
                        kind, rest = cm.group(1), cm.group(2).strip()
                        if kind in ("if", "ifdef", "ifndef"):
                            if kind == "ifdef":
                                cond = rest.split()[0] in macros if rest else None
                            elif kind == "ifndef":
                                cond = (rest.split()[0] not in macros) if rest else None
                            else:
                                cond = _eval_cond(rest, macros)
                            stack.append(cond)
                        elif kind == "elif":
                            if stack:
                                stack[-1] = _eval_cond(rest, macros) if stack[-1] is False else stack[-1]
                        elif kind == "else":
                            if stack:
                                top = stack[-1]
                                stack[-1] = None if top is None else (not top)
                        elif kind == "endif":
                            if stack:
                                stack.pop()
                        continue
                    sm = suite_re.match(line)
                    if not sm:
                        continue
                    if all(c is True for c in stack):
                        active.add(sm.group(1))
                    elif any(c is None for c in stack) and not any(c is False for c in stack):
                        unknown.add(sm.group(1))
        except OSError:
            continue
    return active, unknown - active


# --------------------------------------------------------------- platform

def load_platform(root, diag):
    path = os.path.join(root, "platform.yaml")
    where = "platform.yaml"
    try:
        raw = yamlite.load_file(path)
    except (yamlite.YamlError, OSError) as exc:
        diag.err(where, "无法读取：%s" % exc)
        return None
    if not isinstance(raw, dict):
        diag.err(where, "顶层必须是映射")
        return None
    _unknown_keys(raw, PLATFORM_KEYS, where, diag, where)
    _missing_keys(raw, PLATFORM_REQUIRED, where, diag, where)
    if raw.get("schema") != PLATFORM_SCHEMA:
        diag.err(where, "schema 必须是 %r" % PLATFORM_SCHEMA)

    cores = {}
    for item in _as_list(raw.get("cores"), where, diag, "cores"):
        _unknown_keys(item, CORE_KEYS, where, diag, "cores[]")
        item = item if isinstance(item, dict) else {}
        cid = _as_str(item.get("id"), where, diag, "cores[].id")
        role = _as_str(item.get("role"), where, diag, "cores[].role")
        if role not in CORE_ROLES:
            diag.err(where, "cores[%s].role 只能是 %s" % (cid, list(CORE_ROLES)))
        block = {}
        for label in ("limit", "reserve"):
            sub = item.get(label) or {}
            _unknown_keys(sub, MEM_KEYS, where, diag, "cores[].%s" % label)
            sub = sub if isinstance(sub, dict) else {}
            block[label] = {k: _as_int(sub.get(k), where, diag,
                                        "cores[].%s.%s" % (label, k), 0) or 0
                            for k in MEM_KEYS}
        cores[cid] = {"id": cid, "role": role, "limit": block["limit"],
                      "reserve": block["reserve"]}
    for cid, role in (("cpu1", "primary"), ("cpu2", "secondary")):
        if cid not in cores:
            diag.err(where, "cores 必须包含 %s" % cid)
        elif cores[cid]["role"] != role:
            diag.err(where, "%s 的角色必须是 %s" % (cid, role))

    budget = raw.get("budget") or {}
    _unknown_keys(budget, PLATFORM_BUDGET_KEYS, where, diag, "budget")
    budget = budget if isinstance(budget, dict) else {}

    not_provided = []
    for item in _as_list(raw.get("not_provided"), where, diag, "not_provided"):
        _unknown_keys(item, NOT_PROVIDED_KEYS, where, diag, "not_provided[]")
        item = item if isinstance(item, dict) else {}
        not_provided.append({
            "capability": _as_str(item.get("capability"), where, diag,
                                  "not_provided[].capability"),
            "reason": _as_str(item.get("reason"), where, diag,
                              "not_provided[].reason"),
        })

    return {
        "app": _as_str(raw.get("app"), where, diag, "app"),
        "cores": cores,
        "budget": {
            "max_mbox_channels": _as_int(budget.get("max_mbox_channels"), where, diag,
                                         "budget.max_mbox_channels", 0) or 0,
            "max_shmem_bytes": _as_int(budget.get("max_shmem_bytes"), where, diag,
                                       "budget.max_shmem_bytes", 0) or 0,
        },
        "destructive_capabilities": [str(x) for x in _as_list(
            raw.get("destructive_capabilities"), where, diag,
            "destructive_capabilities")],
        "not_provided": not_provided,
        "guard": load_guard_config(raw, where, diag),
        "description": _as_str(raw.get("description"), where, diag, "description"),
    }


# ---------------------------------------------------------------- resources

def load_resources(root, diag):
    """读 ``<app>/resources.yaml``（可选）：物理资源集合 + 名字到集合的闭包。

    返回 ``{"path", "present", "sets", "by_claim", "by_node"}``。文件不存在时
    返回空目录（``present=False``）—— 它**不是**必填文件：没有这一层的应用
    （合成自测应用、crypto_test 等）行为完全不变，包的 ``resources[].id``
    退化成单元素 canonical 名。

    校验重点是“不能在这里定义设备、也不能一个节点被描述两次”：
      * id 合 ID_RE 且不重复；
      * kind / mode 取值封闭（RESOURCE_KINDS / RESOURCE_SET_MODES）；
      * cores 是 cpu1/cpu2 的非空子集；
      * nodes 只能是**既有节点的 label**（无 ``&``、无 ``@``），且跨集合唯一
        —— 同一个节点被两个集合描述，就是复制了一份硬件描述；
      * claims 合 ID_RE、跨集合唯一；reserved 集合的 claims 必须为空
        （没有名字能解析进来，就没有包能拿走它）。
    """
    where = "resources.yaml"
    path = os.path.join(root, "resources.yaml")
    doc = {"path": None, "present": False, "description": "",
           "sets": [], "by_claim": {}, "by_node": {}}
    if not os.path.isfile(path):
        return doc
    try:
        raw = yamlite.load_file(path)
    except (yamlite.YamlError, OSError) as exc:
        diag.err(where, "无法读取：%s" % exc)
        return doc
    if not isinstance(raw, dict):
        diag.err(where, "顶层必须是映射")
        return doc
    _unknown_keys(raw, RESOURCE_TOP_KEYS, where, diag, where)
    if raw.get("schema") != RESOURCE_SCHEMA:
        diag.err(where, "schema 必须是 %r，收到 %r"
                 % (RESOURCE_SCHEMA, raw.get("schema")))
    doc["path"] = path
    doc["present"] = True
    doc["description"] = _as_str(raw.get("description"), where, diag, "description")

    sets = []
    by_id, by_node, by_claim = {}, {}, {}
    for item in _as_list(raw.get("sets"), where, diag, "sets"):
        if not isinstance(item, dict):
            diag.err(where, "sets 的元素必须是映射 {id, kind, cores, nodes, mode}")
            continue
        _unknown_keys(item, RESOURCE_SET_KEYS, where, diag, "sets[]")
        _missing_keys(item, RESOURCE_SET_REQUIRED, where, diag, "sets[]")
        sid = _as_str(item.get("id"), where, diag, "sets[].id")
        if not ID_RE.match(sid or ""):
            diag.err(where, "sets[].id 必须匹配 %s（它是包 resources[].id 的解析目标）"
                     % ID_RE.pattern)
            continue
        if sid in by_id:
            diag.err(where, "集合 id %r 重复声明（一个集合只有一个 canonical 名）" % sid)
            continue
        kind = _as_str(item.get("kind"), where, diag, "sets[].kind")
        if kind not in RESOURCE_KINDS:
            diag.err(where, "sets[%s].kind 只能是 %s，收到 %r"
                     % (sid, list(RESOURCE_KINDS), kind))
        mode = _as_str(item.get("mode"), where, diag, "sets[].mode") or "managed"
        if mode not in RESOURCE_SET_MODES:
            diag.err(where, "sets[%s].mode 只能是 %s，收到 %r"
                     % (sid, list(RESOURCE_SET_MODES), mode))

        cores = []
        for value in _as_list(item.get("cores"), where, diag, "sets[].cores"):
            core = _as_str(value, where, diag, "sets[].cores[]")
            if core not in RESOURCE_CPUS:
                diag.err(where, "sets[%s].cores 的元素只能是 %s，收到 %r"
                         % (sid, list(RESOURCE_CPUS), core))
                continue
            cores.append(core)
        if not cores:
            diag.err(where, "sets[%s].cores 不能为空（这组节点描述在哪一核的 devicetree 里）"
                     % sid)

        nodes = []
        for value in _as_list(item.get("nodes"), where, diag, "sets[].nodes"):
            node = _as_str(value, where, diag, "sets[].nodes[]")
            if not RESOURCE_NODE_RE.match(node or ""):
                diag.err(where, "sets[%s].nodes 的 %r 必须是既有 DTS 节点 label"
                                 "（小写字母/数字/下划线，不带 & 与 @）：资源集合只能"
                                 "**引用**板上节点，不能在这里定义设备" % (sid, node))
                continue
            if node in by_node:
                diag.err(where, "DTS 节点 %r 同时属于集合 %r 与 %r：一个物理节点只能"
                                 "被描述一次（资源集合是引用，不是第二份设备声明）"
                         % (node, by_node[node], sid))
                continue
            by_node[node] = sid
            nodes.append(node)
        if not nodes:
            diag.err(where, "sets[%s].nodes 不能为空（空集合碰不到任何物理资源）" % sid)

        pins = []
        for value in _as_list(item.get("pins"), where, diag, "sets[].pins"):
            pin = _as_str(value, where, diag, "sets[].pins[]")
            if not RESOURCE_PIN_RE.match(pin or ""):
                diag.err(where, "sets[%s].pins 的 %r 必须是物理引脚名（形如 PJ10）"
                         % (sid, pin))
                continue
            pins.append(pin)

        claims = []
        for value in _as_list(item.get("claims"), where, diag, "sets[].claims"):
            claim = _as_str(value, where, diag, "sets[].claims[]")
            if not ID_RE.match(claim or ""):
                diag.err(where, "sets[%s].claims 的 %r 必须匹配 %s"
                         % (sid, claim, ID_RE.pattern))
                continue
            if claim in by_claim:
                diag.err(where, "资源名 %r 同时属于集合 %r 与 %r：一个名字只能解析到"
                                 "一个 canonical 集合" % (claim, by_claim[claim], sid))
                continue
            by_claim[claim] = sid
            claims.append(claim)
        if mode == "reserved" and claims:
            diag.err(where, "sets[%s]: mode: reserved 的集合由平台保留，任何包都不得"
                             "声称它，因此 claims 必须为空（实际 %s）" % (sid, claims))

        by_id[sid] = sid
        sets.append({
            "id": sid,
            "kind": kind,
            "cores": cores,
            "nodes": nodes,
            "pins": pins,
            "claims": claims,
            "mode": mode,
            "description": _as_str(item.get("description"), where, diag,
                                    "sets[].description"),
        })

    doc["sets"] = sets
    doc["by_claim"] = by_claim
    doc["by_node"] = by_node
    return doc


# -------------------------------------------------------------- selection

def canonical_selection(selection):
    """稳定序列化：两侧镜像用同一个哈希判断"是不是同一份 selection"。"""
    tests = selection["tests"]
    body = ",".join("%s=%d" % (k, 1 if tests[k] else 0) for k in sorted(tests))
    return "%s|%s" % (selection["app"], body)


def load_selection(root, app_id, diag):
    path = os.path.join(root, "selection.json")
    where = "selection.json"
    try:
        with open(path, "r", encoding="utf-8") as fh:
            raw = json.load(fh)
    except OSError as exc:
        diag.err(where, "无法读取：%s（driver_test 的唯一选择面就是这个文件）" % exc)
        return None
    except ValueError as exc:
        diag.err(where, "不是合法 JSON：%s" % exc)
        return None
    if not isinstance(raw, dict):
        diag.err(where, "顶层必须是 JSON 对象")
        return None
    _unknown_keys(raw, SELECTION_TOP_KEYS, where, diag, where)
    _missing_keys(raw, {"schema", "tests"}, where, diag, where)
    if raw.get("schema") != SELECTION_SCHEMA:
        diag.err(where, "schema 必须是 %r，收到 %r"
                 % (SELECTION_SCHEMA, raw.get("schema")))
    declared_app = _as_str(raw.get("app"), where, diag, "app")
    if declared_app and app_id and declared_app != app_id:
        diag.err(where, "app=%r 与本次构建的 %r 不一致" % (declared_app, app_id))

    tests_raw = raw.get("tests")
    if not isinstance(tests_raw, dict) or not tests_raw:
        diag.err(where, "tests 必须是非空对象 {<selection_id>: true|false}")
        return None
    tests = {}
    for key in tests_raw:
        if not ID_RE.match(str(key)):
            diag.err(where, "tests 的键 %r 必须是 selection_id（%s）"
                     % (key, ID_RE.pattern))
            continue
        value = tests_raw[key]
        if not isinstance(value, bool):
            diag.err(where, "tests.%s 只能是 true/false（收到 %r）" % (key, value))
            continue
        tests[str(key)] = value
    if not tests:
        return None
    return {
        "app": app_id,
        "description": _as_str(raw.get("description"), where, diag, "description"),
        "tests": tests,
        "enabled": [k for k in tests if tests[k]],
        "disabled": [k for k in tests if not tests[k]],
    }


def selection_from_packs(app_id, by_selection, pack_ids, diag):
    """用 CMake 传入的包列表构造与 selection.json 等价的选择对象。

    ``pack_ids`` 是**两核包 id 的并集**（<app>/packs.cmake）：一个包属于哪一核
    由它自己的 ``core`` 字段决定，这里只决定“哪些 selection_id 是 true”。
    同一个 selection_id 下的包一起启用——它们是一个逻辑测试
    （controller/target/helper），不允许只装一半。

    每个 token 先按**包 id** 解释；不是包 id、但等于某个 selection_id 的，
    按“整组选中”展开成该组下全部包。后者是 packs.cmake「双核测试栏」的语义：
    那一栏写 selection_id（一行开关），两核各自的包由 suite.yaml 自动认领。
    因为同一组不可能只装一半，两种解释最终落到同一个 selection 结果。

    返回结构与 load_selection 完全一致，后面的预算/依赖/catalog/登记都不需要
    知道选择来自 JSON 还是 CMake。
    """
    where = "packs.cmake"
    all_packs = {pid for pids in by_selection.values() for pid in pids}
    requested = set()
    for pid in pack_ids:
        if pid in all_packs:
            requested.add(pid)
        elif pid in by_selection:
            requested.update(by_selection[pid])
        else:
            diag.err(where, "包 %r 找不到对应目录（cpuN/src/test_<id>/ 或 packs/<id>/；"
                            "包目录必须含 suite.yaml）。单核栏写包 id，"
                            "双核栏写 selection_id；两者都找不到就是拼错了。" % pid)
    if not pack_ids:
        diag.err(where, "包列表为空：至少启用一个测试包")

    tests = {sid: any(pid in requested for pid in by_selection[sid])
             for sid in sorted(by_selection)}
    if not any(tests.values()):
        diag.err(where, "包列表没有命中任何 selection_id")
    return {
        "app": app_id,
        "description": "由 <app>/packs.cmake 的包列表生成（不读 selection.json）",
        "tests": tests,
        "enabled": [k for k in tests if tests[k]],
        "disabled": [k for k in tests if not tests[k]],
    }


# ------------------------------------------------------------------ packs
#
# 包目录有两种形态，模型只认“包目录里有什么”，不认它叫什么：
#
#   平铺（新，应用层目录形态）：
#       <app>/cpuN/src/test_<id>/suite.yaml
#       <app>/cpuN/src/test_<id>/*.c *.h
#       <app>/cpuN/src/test_<id>/conf/*.conf
#       <app>/cpuN/src/test_<id>/overlay/*.overlay
#     源码与 suite.yaml 同级，没有 src/ 这一层；包落在哪个核由它所在的 cpuN
#     目录决定（多核模板包放 cpu1 侧）。conf/overlay 仍是子目录 —— 它们需要按
#     核限定（conf/primary/…），压平只会把“两核不同口径”藏进文件名。
#
#   旧形态（生成器 selftest 与历史镜像仍在用）：
#       <app>/packs/<id>/{suite.yaml, src/, conf/, overlay/}
#
# 两种形态语义完全一致：suite.yaml 是唯一声明源，conf/overlay 必须由它声明。
# 兼容旧形态是为了让 selftest 不必跟着搬目录 —— 布局本身不该成为被测对象。


def _pack_where(root, pdir):
    """诊断里的包位置：相对应用根（cpu1/src/test_trng），不用绝对路径。"""
    return os.path.relpath(pdir, root).replace(os.sep, "/") or "."


def _is_legacy_pack_dir(pdir):
    """旧形态由“有 src/ 子目录”识别；平铺形态的源码直接放在包根下。"""
    return os.path.isdir(os.path.join(pdir, "src"))


def _pack_owner_core(root, pdir):
    """平铺形态下包目录属于哪个核（cpuN/src/test_x → cpuN）；旧形态返回 None。"""
    rel = os.path.relpath(pdir, root).replace(os.sep, "/").split("/")
    if len(rel) >= 3 and rel[0] in ("cpu1", "cpu2") and rel[1] == "src":
        return rel[0]
    return None


def scan_pack_dirs(root, diag=None):
    """包 id -> 包目录。两种形态并存；同一个 id 在两处登记是硬错误。"""
    found, dup = {}, []
    for cpu in ("cpu1", "cpu2"):
        sdir = os.path.join(root, cpu, "src")
        if not os.path.isdir(sdir):
            continue
        for name in sorted(os.listdir(sdir)):
            pdir = os.path.join(sdir, name)
            if not name.startswith(PACK_DIR_PREFIX) or not os.path.isdir(pdir):
                continue
            if not os.path.isfile(os.path.join(pdir, "suite.yaml")):
                continue        # 残缺目录由 _check_pack_layout 报，这里只认完整包
            pid = name[len(PACK_DIR_PREFIX):]
            if pid in found:
                dup.append((pid, found[pid], pdir))
            else:
                found[pid] = pdir
    pdir_root = os.path.join(root, "packs")
    if os.path.isdir(pdir_root):
        for name in sorted(os.listdir(pdir_root)):
            pdir = os.path.join(pdir_root, name)
            if not os.path.isdir(pdir) or not os.path.isfile(
                    os.path.join(pdir, "suite.yaml")):
                continue
            if name in found:
                dup.append((name, found[name], pdir))
            else:
                found[name] = pdir
    if diag is not None:
        for pid, first, second in dup:
            diag.err(_pack_where(root, second),
                     "包 %r 同时登记在 %s 与 %s：一个包只能有一个目录"
                     % (pid, _pack_where(root, first),
                        _pack_where(root, second)))
    return found


def _pack_dir(root, pack_id):
    return scan_pack_dirs(root).get(pack_id) or os.path.join(root, "packs", pack_id)


def scan_pack_ids(root, diag):
    dirs = scan_pack_dirs(root, diag)
    if not dirs:
        diag.err("packs", "没有任何包目录（期望 %s/cpu1/src/test_<id>/suite.yaml"
                          " 或 %s/packs/<id>/suite.yaml）" % (root, root))
    return sorted(dirs)


def _check_pack_layout(root, diag):
    """包边界：对**所有**包目录成立，与是否启用无关。

    为什么要把 disabled / blocked 的包也扫一遍：它们不参与装配计算，但“包里能不
    能带 prj.conf / Kconfig”是静态约定。只查启用的包，等于告诉下一个人
    “先关掉再塞进去”。同时这里也能抓住“只建了目录没写 suite.yaml”的半成品 ——
    那样的目录在 scan_pack_ids 里是隐形的，会让选择面报“没有已适配的包”，
    但真正的原因是有个残缺包。

    平铺形态（cpuN/src/test_<id>/）额外允许包根下直接放 .c/.h 与一个
    CMakeLists.txt（源码清单与源码同级）；prj.conf / Kconfig / cmake 片段仍然
    一律禁止 —— 构建入口归应用层，conf/overlay 必须由 suite.yaml 声明。
    """
    # 半成品目录：名字说它是包，但没有唯一声明源。
    for cpu in ("cpu1", "cpu2"):
        sdir = os.path.join(root, cpu, "src")
        if not os.path.isdir(sdir):
            continue
        for name in sorted(os.listdir(sdir)):
            pdir = os.path.join(sdir, name)
            if not name.startswith(PACK_DIR_PREFIX) or not os.path.isdir(pdir):
                continue
            if not os.path.isfile(os.path.join(pdir, "suite.yaml")):
                diag.err(_pack_where(root, pdir),
                         "缺少 suite.yaml：每个包目录都必须有唯一声明源"
                         "（只搬了源码不算迁移完成）")

    pdir_root = os.path.join(root, "packs")
    if os.path.isdir(pdir_root):
        for name in sorted(os.listdir(pdir_root)):
            pdir = os.path.join(pdir_root, name)
            if not os.path.isdir(pdir):
                diag.err("packs", "packs/ 下只允许包目录，发现文件 %r" % name)
            elif not os.path.isfile(os.path.join(pdir, "suite.yaml")):
                diag.err(_pack_where(root, pdir),
                         "缺少 suite.yaml：每个包目录都必须有唯一声明源"
                         "（只搬了 src/ 不算迁移完成）")

    for pid, pdir in sorted(scan_pack_dirs(root).items()):
        where = _pack_where(root, pdir)
        legacy = _is_legacy_pack_dir(pdir)
        if legacy:
            for entry in sorted(os.listdir(pdir)):
                if entry not in PACK_ENTRIES:
                    diag.err(where, "包内不允许出现 %r（只允许 src/ conf/ overlay/ "
                                    "suite.yaml）" % entry)
                elif entry != "suite.yaml" and not os.path.isdir(
                        os.path.join(pdir, entry)):
                    diag.err(where, "%r 必须是目录（src/ conf/ overlay/）" % entry)
        else:
            allowed_dirs = {"conf", "overlay"} | set(CORE_SCOPE_DIRS)
            for entry in sorted(os.listdir(pdir)):
                path = os.path.join(pdir, entry)
                if os.path.isdir(path):
                    if entry not in allowed_dirs:
                        diag.err(where, "包内不允许子目录 %r（只允许 conf/ overlay/ "
                                        "与按核目录 %s）"
                                 % (entry, list(CORE_SCOPE_DIRS)))
                elif entry in ("suite.yaml", "CMakeLists.txt"):
                    continue
                elif not entry.endswith((".c", ".h")):
                    diag.err(where, "包内不允许出现 %r（只允许 suite.yaml、"
                                    "CMakeLists.txt、.c/.h 源码与 conf/ overlay/）"
                             % entry)
        forbidden = PACK_FORBIDDEN if legacy else PACK_FORBIDDEN_FLAT
        for dirpath, dirnames, filenames in os.walk(pdir):
            for name in sorted(dirnames) + sorted(filenames):
                if name in forbidden:
                    rel = os.path.relpath(os.path.join(dirpath, name), pdir)
                    diag.err(where, "包内不允许 %s：构建入口归应用层，conf/overlay "
                                    "必须由 suite.yaml 声明" % rel)


def peek_pack(root, pack_id, diag):
    """只读 identity 字段：用来把选中的 selection_id 映射到包。

    未启用的包到此为止 —— 不进源码、conf、overlay、依赖、能力与容量计算。
    schema 细节留给真正被选中的包去校验。

    例外是迁移状态三件套（status / blocked_reason / unblock_conditions）：它们
    在装配之前就要能被如实报出来（进 summary 的迁移栏与构建告警），而不是等到
    “打开这一行”时才发现这个包根本说不清自己卡在哪里、要怎么解除。
    """
    pdir = _pack_dir(root, pack_id)
    where = _pack_where(root, pdir)
    path = os.path.join(pdir, "suite.yaml")
    try:
        raw = yamlite.load_file(path)
    except (yamlite.YamlError, OSError) as exc:
        diag.err(where, "suite.yaml 无法读取：%s" % exc)
        return None
    if not isinstance(raw, dict):
        diag.err(where, "suite.yaml 顶层必须是映射")
        return None
    # 迁移状态三件套：status / 原因 / 可执行的解除条件。这一条对 false 的行也要查
    # —— 只在启用时才查，等于让一个“不知道为什么 blocked、也不知道怎么解除”的包
    # 在仓库里静默躺着。legacy 迁移提示只在 load 层发一次，避免 peek+load 双份告警。
    status, reason, unblock, source = _migration_status(raw, where, diag)
    # core 可以是单个角色，也可以是角色列表（同一源码树按核实例化）。
    roles = _roles_from(raw.get("core"), where, diag, "core")
    # 平铺形态用“目录所在核”表达归属：包放在 cpu2/src 下、core 却写 primary
    # 是搬目录时最容易漏的一步 —— 目录与声明从此一个说东一个说西。
    owner = _pack_owner_core(root, pdir)
    if owner is not None and roles:
        role = {"cpu1": "primary", "cpu2": "secondary"}[owner]
        if role not in roles:
            diag.err(where, "包目录在 %s/src 下，但 core=%s 不含 %s："
                            "平铺布局用目录所在核表示归属，搬目录时 core 必须一起改"
                     % (owner, roles, role))
    return {
        "id": _as_str(raw.get("id"), where, diag, "id") or pack_id,
        "selection_id": _as_str(raw.get("selection_id"), where, diag,
                                "selection_id"),
        "core": ",".join(roles),
        "cores": roles,
        "status": status,
        "blocked_reason": reason,
        "unblock_conditions": unblock,
        "unblock_source": source,
    }


def load_pack(root, pack_id, diag, semantic=True):
    """加载一个包的声明，按 **basic / semantic 两层**校验（详见下方说明与
    ``check_pack_semantics``）。返回包模板（dict），声明立不住时返回 None。

    basic（``semantic=False`` 就到此为止；``enabled=false`` 的包走这条）
        只问“声明本身立不立得住”，与“能不能编进去”无关：
          * suite.yaml 能解析、顶层是映射、没有未知键、必填键齐全；
          * schema / status / blocked_reason / unblock_conditions 的取值与组合成立；
          * id 等于目录名、id/selection_id/command 合 ID_RE；
          * core / blocked_cores / suites[].cores 的角色名合法且自洽；
          * sources 只收 .c、headers 只收 .h、includes 只收目录、conf 只收
            .conf、overlay 只收 .overlay，且都在包内、都真的存在；
          * ``src/`` 下每个 .c 都被 sources 列出（否则它静默不参与编译）；
          * execution / peer / resources / budget / adaptations 的类型与取值。
        这些对 **每一个登记包** 都成立，与 selection.json 里那一行是 true 还是
        false 无关 —— 只查启用的包等于告诉下一个人“先关掉再塞进去”。

    semantic（``semantic=True``，只有真正进入本次装配的包才会走到）
        把声明与源码里的真实 ZTEST 形状对上：每个声明套件都要有编入的
        ``ZTEST_SUITE``；每个套件都要能枚举出用例（逐 case 结果表要稳定
        case_id）；每个声明核实例化后至少要剩一个套件。

    为什么必须分层：未被请求的包（selection.json 里 false）本来就不进镜像，它们
    的“套件名还没对齐 / 用例由宏生成”属于同一件事的未完成面 —— 让日常 check-all
    因此失败，真正的解析/缺文件/非法路径错误反而被噪声埋掉。
    但分层与 status 无关：一个 blocked 包如果被请求（true），它同样走语义层 ——
    因为它的源码真的编进了镜像，权威表也真要为它生成 case_id。blocked 只影响
    报告口径（summary/manifest 的迁移栏、构建告警），不影响装配本身。
    """
    pdir = _pack_dir(root, pack_id)
    where = _pack_where(root, pdir)
    if not os.path.isdir(pdir):
        diag.err(where, "包目录不存在")
        return None

    # 包边界（只允许 src/ conf/ overlay/ suite.yaml、禁自带构建入口）由
    # _check_pack_layout 对所有包统一把关；这里不再重复检查，避免两条一样的错误。

    manifest = os.path.join(pdir, "suite.yaml")
    if not os.path.isfile(manifest):
        diag.err(where, "缺少 suite.yaml（唯一声明源）")
        return None
    try:
        raw = yamlite.load_file(manifest)
    except yamlite.YamlError as exc:
        diag.err(where, "suite.yaml 解析失败：%s" % exc)
        return None
    if not isinstance(raw, dict):
        diag.err(where, "suite.yaml 顶层必须是映射")
        return None

    _unknown_keys(raw, PACK_TOP_KEYS, where, diag, "suite.yaml")
    _missing_keys(raw, PACK_REQUIRED, where, diag, "suite.yaml")
    if raw.get("schema") != PACK_SCHEMA:
        diag.err(where, "schema 必须是 %r，收到 %r" % (PACK_SCHEMA, raw.get("schema")))

    # ---- 迁移状态（ready / blocked）：状态 + 原因 + 可执行的解除条件 ----
    # 注意这里**不**根据 status 做任何装配决策：blocked 只决定“这个包进 summary/
    # manifest 的哪一栏、构建时要不要喊一声”，装不装由 selection.json 决定。
    status, reason, unblock, unblock_source = _migration_status(
        raw, where, diag, warn_legacy=True)

    pack = {
        "id": _as_str(raw.get("id"), where, diag, "id"),
        "selection_id": _as_str(raw.get("selection_id"), where, diag, "selection_id"),
        "name": _as_str(raw.get("name"), where, diag, "name"),
        "command": _as_str(raw.get("command"), where, diag, "command"),
        "description": _as_str(raw.get("description"), where, diag, "description"),
        "defines": [str(x) for x in _as_list(raw.get("defines"), where, diag, "defines")],
        "features": [str(x) for x in _as_list(raw.get("features"), where, diag, "features")],
        "capabilities": [str(x) for x in _as_list(raw.get("capabilities"), where, diag,
                                                   "capabilities")],
        "dependencies": [str(x) for x in _as_list(raw.get("dependencies"), where, diag,
                                                  "dependencies")],
        "dir": pdir,
        # 旧形态的源码在 src/ 下；平铺形态源码与 suite.yaml 同级，srcdir 就是包根。
        "srcdir": (os.path.join(pdir, "src") if _is_legacy_pack_dir(pdir)
                   else pdir),
        "layout": "packs" if _is_legacy_pack_dir(pdir) else "flat",
        "where": where,
        "status": status,
        "blocked_reason": reason,
        "unblock_conditions": unblock,
        "unblock_source": unblock_source,
    }
    if pack["id"] != pack_id:
        diag.err(where, "id %r 与包目录名 %r 必须一致" % (pack["id"], pack_id))
    if not ID_RE.match(pack["id"] or ""):
        diag.err(where, "id 必须匹配 %s" % ID_RE.pattern)
    if not ID_RE.match(pack["selection_id"] or ""):
        diag.err(where, "selection_id 必须匹配 %s（它是 selection.json 的键）"
                 % ID_RE.pattern)

    # ---- 核归属：core 可以是列表（按核实例化），blocked_cores 是“声明了但
    #      本次不装”的核（必须带原因）。后者的存在不把整行变成 blocked ——
    #      同一套源码在两核上的可装性本来就可以不同。
    roles = _roles_from(raw.get("core"), where, diag, "core")
    blocked_cores = []
    for item in _as_list(raw.get("blocked_cores"), where, diag, "blocked_cores"):
        if not isinstance(item, dict):
            diag.err(where, "blocked_cores 的元素必须是映射 {core, reason}")
            continue
        _unknown_keys(item, {"core", "reason"}, where, diag, "blocked_cores[]")
        core = _as_str(item.get("core"), where, diag, "blocked_cores[].core")
        why = _as_str(item.get("reason"), where, diag, "blocked_cores[].reason")
        if core not in CORE_ROLES:
            diag.err(where, "blocked_cores[].core 只能是 %s，收到 %r"
                     % (list(CORE_ROLES), core))
            continue
        if core not in roles:
            diag.err(where, "blocked_cores 里的 %r 不在 core 清单 %s 里"
                     % (core, roles))
            continue
        if not why.strip():
            diag.err(where, "blocked_cores[%s].reason 不能为空（它就是给用户看的"
                            "“这个核为什么还不装”的答案）" % core)
            continue
        blocked_cores.append({"core": core, "reason": why.strip()})
    blocked_set = {b["core"] for b in blocked_cores}
    active = [r for r in roles if r not in blocked_set]
    if roles and not active:
        diag.err(where, "core 里的每个核都被 blocked_cores 挡住：这一行应该写 "
                        "status: blocked + blocked_reason，而不是“能装但一个核都不装”")
    pack["cores"] = active
    pack["declared_cores"] = roles
    pack["blocked_cores"] = blocked_cores
    # 单核包保持原有语义（core 就是那个角色）；多核模板的 core 留给实例钉死。
    pack["core"] = active[0] if len(active) == 1 else ""

    if not pack["command"]:
        diag.err(where, "command 不能为空")
    elif not ID_RE.match(pack["command"]):
        diag.err(where, "command 必须匹配 %s（它会被敲进 shell）" % ID_RE.pattern)
    for feat in pack["features"]:
        if not ID_RE.match(feat):
            diag.err(where, "features 的元素 %r 必须匹配 %s" % (feat, ID_RE.pattern))

    # ---- 源码 ----
    if not os.path.isdir(pack["srcdir"]):
        diag.err(where, "缺少 src/ 目录（旧形态）或包目录本身（平铺形态）")
        return None
    on_disk = sorted(
        os.path.join(dp, f)
        for dp, _dn, fn in os.walk(pack["srcdir"]) for f in fn if f.endswith(".c")
    )
    declared = []
    for rel in _as_list(raw.get("sources"), where, diag, "sources"):
        if not isinstance(rel, str):
            diag.err(where, "sources 的元素必须是字符串，收到 %r" % (rel,))
            continue
        if rel.strip() in (".", "./"):
            declared.extend(on_disk)
            continue
        path = _rel_within(pack["srcdir"], rel, where, diag, "sources")
        if path is None:
            continue
        if not path.endswith(".c"):
            diag.err(where, "sources 只接受 .c 文件：%r" % rel)
            continue
        declared.append(path)
    pack["src_abs"] = sorted(set(declared))
    unlisted = sorted(set(on_disk) - set(pack["src_abs"]))
    if unlisted:
        diag.err(where, "src/ 下有未声明的源文件 %s（包内每个 .c 都必须在 suite.yaml 的 "
                        "sources 里，否则它会静默不参与编译）"
                 % [os.path.relpath(p, pack["srcdir"]) for p in unlisted])
    if not pack["src_abs"]:
        diag.err(where, "sources 为空：包里没有可编译的 .c")

    # ---- 头文件：自动发现优先，显式声明必须完整 ----
    # 为什么改成自动发现：``headers`` 是一份**人维护的重复清单**，与 src/ 下的
    # 真实 .h 一旦不同步就静默失效 —— 典型后果是改协议头不改装配摘要、不触发
    # 重编，两核镜像拿着不同协议却互认成"同一批"。所以：
    #   * ``headers`` 可以整段省略（推荐）：src/ 下每个 .h 都被自动纳入；
    #   * 一旦写了就必须完整：漏一个就是错误（不是提示），因为半份清单比不写
    #     更危险 —— 它看起来"声明过"。
    # 这条属于 basic 层：enabled=false / status=blocked 的包同样校验，否则
    # “先关掉再塞进去”永远查不出来。
    pack["hdr_discovered"] = discover_pack_headers(pack["srcdir"])
    declared_hdrs = []
    for rel in _as_list(raw.get("headers"), where, diag, "headers"):
        if not isinstance(rel, str):
            diag.err(where, "headers 的元素必须是字符串，收到 %r" % (rel,))
            continue
        path = _rel_within(pack["srcdir"], rel, where, diag, "headers")
        if path is None:
            continue
        if not path.endswith(".h"):
            diag.err(where, "headers 只接受 .h 文件：%r" % rel)
            continue
        declared_hdrs.append(path)
    declared_hdrs = sorted(set(declared_hdrs))
    omitted = sorted(set(pack["hdr_discovered"]) - set(declared_hdrs))
    if declared_hdrs and omitted:
        diag.err(where, "headers 不完整：src/ 下这些 .h 没有被声明 %s。"
                        "headers 可以整段省略（自动发现，推荐）；一旦写了就必须覆盖"
                        "src/ 下每个 .h —— 半份清单会让真实头文件悄悄不进装配摘要。"
                 % [os.path.relpath(p, pack["srcdir"]) for p in omitted])
    pack["hdr_declared"] = declared_hdrs
    pack["hdr_abs"] = sorted(set(pack["hdr_discovered"]) | set(declared_hdrs))

    # ---- include ----
    pack["inc_abs"] = []
    for rel in _as_list(raw.get("includes"), where, diag, "includes"):
        path = _rel_within(pack["srcdir"], str(rel), where, diag, "includes")
        if path is None:
            continue
        if not os.path.isdir(path):
            diag.err(where, "includes 只接受目录（相对 src/）：%r" % (rel,))
            continue
        pack["inc_abs"].append(path)

    # ---- conf / overlay ----
    pack["conf_abs"], pack["overlay_abs"] = [], []
    for key, bucket, must_prefix, suffix in (
            ("conf", pack["conf_abs"], "conf/", ".conf"),
            ("overlay", pack["overlay_abs"], "overlay/", ".overlay")):
        for rel in _as_list(raw.get(key), where, diag, key):
            rel = str(rel)
            if not rel.startswith(must_prefix):
                diag.err(where, "%s 里的文件必须放在 %s 下：%r" % (key, must_prefix, rel))
                continue
            if not rel.endswith(suffix):
                diag.err(where, "%s 只接受 %s 文件：%r" % (key, suffix, rel))
                continue
            path = _rel_within(pdir, rel, where, diag, key)
            if path is not None:
                bucket.append(path)

    # 目录里有 conf/overlay 文件、suite.yaml 却没声明：跨环境同步时最容易被
    # 整文件覆盖吃掉的就是这两栏（prot 实测：`overlay: []` 覆盖后 &i3c6 无人
    # 使能，cpu2 编到 `__device_dts_ord_* undeclared`）。这里不升级为错误
    # （宿主可能确实靠平台层提供），但必须打出来，让接包方一眼看到。
    for key, sub, suffix in (("conf", "conf", ".conf"),
                             ("overlay", "overlay", ".overlay")):
        declared = {os.path.normpath(p) for p in pack[key + "_abs"]}
        missing = []
        root = os.path.join(pdir, sub)
        for dirpath, _dirnames, filenames in os.walk(root):
            for name in sorted(filenames):
                if not name.endswith(suffix):
                    continue
                full = os.path.normpath(os.path.join(dirpath, name))
                if full not in declared:
                    missing.append(os.path.relpath(full, pdir))
        if missing:
            diag.warn(where, "%s/ 下有 %d 个文件没有在 suite.yaml 的 `%s:` "
                             "里声明：%s。`%s:`/`conf:` 是包装配的唯一声明源，"
                             "跨环境同步时不要用空声明覆盖已有条目。"
                      % (sub, len(missing), key,
                         ", ".join(sorted(missing)), key))
    # 按核归属：conf/primary/… 只属于主核，conf/secondary/… 只属于次核，
    # 其余对所有实例生效。同一个 conf 文件被两个核同时选中说明包里把“两核不同
    # 口径”写成了“一核一份、两核共用”——那两份镜像的后端就一样了。
    pack["conf_shared"], pack["conf_by_core"] = _scoped_split(
        pack["conf_abs"], pdir, "conf/")
    pack["overlay_shared"], pack["overlay_by_core"] = _scoped_split(
        pack["overlay_abs"], pdir, "overlay/")
    # 源码按核归属：src/primary/*.c 只编进主核，src/secondary/*.c 只编进次核，
    # 其余（含 src/ 根下的）对所有核生效。
    pack["src_shared"], pack["src_by_core"] = _scoped_split(
        pack["src_abs"], pack["srcdir"])
    for role_item in pack.get("cores") or []:
        inst_src = pack["src_shared"] + pack["src_by_core"].get(role_item, [])
        if not inst_src:
            diag.err(where, "%s 核实例化后没有任何源文件（sources 全被别的核限定走了）"
                     % role_item)
        extra = [r for r in pack["src_by_core"]
                 if r not in (pack.get("declared_cores") or [])]
        if extra:
            diag.err(where, "src/ 下按核限定的目录 %s 不属于任何声明的核"
                     % extra)
            break
    scoped = sorted(set(sum(pack["conf_by_core"].values(), [])) |
                    set(sum(pack["overlay_by_core"].values(), [])) |
                    set(sum(pack["src_by_core"].values(), [])))
    for path in scoped:
        owners = [r for r in active
                  if path in pack["conf_by_core"].get(r, []) +
                  pack["overlay_by_core"].get(r, []) +
                  pack["src_by_core"].get(r, [])]
        if len(owners) > 1:
            diag.err(where, "%s 同时被 %s 选中：按核限定的文件只能属于一个核"
                     % (os.path.relpath(path, pdir), owners))

    # ---- execution ----
    ex = raw.get("execution")
    _unknown_keys(ex, EXEC_KEYS, where, diag, "execution")
    _missing_keys(ex, EXEC_REQUIRED, where, diag, "execution")
    ex = ex if isinstance(ex, dict) else {}
    exec_ = {
        "class": _as_str(ex.get("class"), where, diag, "execution.class"),
        "alone": bool(ex.get("alone", False)),
        "dispatch": bool(ex.get("dispatch", False)),
        "reset": _as_str(ex.get("reset"), where, diag, "execution.reset") or "none",
        "reset_after": _as_str(ex.get("reset_after"), where, diag,
                               "execution.reset_after") or "none",
        "setup": _as_str(ex.get("setup"), where, diag, "execution.setup") or "none",
        "teardown": _as_str(ex.get("teardown"), where, diag,
                            "execution.teardown") or "none",
        "timeout_ms": _as_int(ex.get("timeout_ms"), where, diag,
                              "execution.timeout_ms", 120000),
    }
    if exec_["class"] not in SUITE_CLASSES:
        diag.err(where, "execution.class 只能是 %s，收到 %r"
                 % (list(SUITE_CLASSES), exec_["class"]))
    for key in ("reset", "reset_after"):
        if exec_[key] not in RESET_LEVELS:
            diag.err(where, "execution.%s 只能是 %s，收到 %r"
                     % (key, list(RESET_LEVELS), exec_[key]))
    for key in ("setup", "teardown"):
        if exec_[key] not in ("none", "pack", "platform"):
            diag.err(where, "execution.%s 只能是 none|pack|platform，收到 %r"
                     % (key, exec_[key]))
    if exec_["timeout_ms"] is not None and exec_["timeout_ms"] <= 0:
        diag.err(where, "execution.timeout_ms 必须为正")
    elif (exec_["timeout_ms"] is not None and
          exec_["timeout_ms"] > PACK_TIMEOUT_MS_MAX):
        diag.err(where, "execution.timeout_ms=%d 超过业务上限 %d ms：运行期 deadline"
                         "会被放宽到无意义，卡死用例将永远等不到超时"
                 % (exec_["timeout_ms"], PACK_TIMEOUT_MS_MAX))
    pack["execution"] = exec_

    # ---- peer（双核绑定角色，可选） ----
    peer = raw.get("peer")
    pack["peer"] = None
    if peer is not None:
        _unknown_keys(peer, PEER_KEYS, where, diag, "peer")
        _missing_keys(peer, PEER_KEYS, where, diag, "peer")
        peer = peer if isinstance(peer, dict) else {}
        pp = {
            "role": _as_str(peer.get("role"), where, diag, "peer.role"),
            "protocol": _as_str(peer.get("protocol"), where, diag, "peer.protocol"),
            "version": _as_int(peer.get("version"), where, diag, "peer.version", 0),
        }
        if pp["role"] not in PEER_ROLES:
            diag.err(where, "peer.role 只能是 %s，收到 %r"
                     % (list(PEER_ROLES), pp["role"]))
        if not pp["protocol"]:
            diag.err(where, "peer.protocol 不能为空")
        if not isinstance(pp["version"], int) or pp["version"] <= 0:
            diag.err(where, "peer.version 必须为正整数")
        pack["peer"] = pp

    # ---- resources ----
    pack["resources"] = []
    for item in _as_list(raw.get("resources"), where, diag, "resources"):
        if not isinstance(item, dict):
            diag.err(where, "resources 的元素必须是映射 {id, mode}")
            continue
        _unknown_keys(item, {"id", "mode"}, where, diag, "resources[]")
        rid = _as_str(item.get("id"), where, diag, "resources[].id")
        mode = _as_str(item.get("mode"), where, diag, "resources[].mode") or "exclusive"
        if mode not in RESOURCE_MODES:
            diag.err(where, "resources[].mode 只能是 %s，收到 %r"
                     % (list(RESOURCE_MODES), mode))
        if not rid:
            diag.err(where, "resources[].id 不能为空")
            continue
        pack["resources"].append({"id": rid, "mode": mode})

    # ---- adaptations（可选）：逐包可追溯的移植差异说明 ----
    pack["adaptations"] = []
    for item in _as_list(raw.get("adaptations"), where, diag, "adaptations"):
        text = _as_str(item, where, diag, "adaptations[]")
        if not text.strip():
            diag.err(where, "adaptations 的元素不能是空字符串")
            continue
        pack["adaptations"].append(text)

    # ---- budget ----
    budget = raw.get("budget")
    _unknown_keys(budget, BUDGET_KEYS, where, diag, "budget")
    _missing_keys(budget, BUDGET_KEYS, where, diag, "budget")
    budget = budget if isinstance(budget, dict) else {}
    pack["budget"] = {}
    for key in sorted(BUDGET_KEYS):
        val = _as_int(budget.get(key), where, diag, "budget.%s" % key, 0)
        if val is not None and val < 0:
            diag.err(where, "budget.%s 不能为负" % key)
            val = 0
        pack["budget"][key] = val or 0

    # ---- suites ----
    pack["suites"] = []
    for item in _as_list(raw.get("suites"), where, diag, "suites"):
        if not isinstance(item, dict):
            diag.err(where, "suites 的元素必须是映射 {name, display}")
            continue
        _unknown_keys(item, SUITE_KEYS, where, diag, "suites[]")
        name = _as_str(item.get("name"), where, diag, "suites[].name")
        # display 只是 manifest.json 里的**展示提示**（同包多套件是否合成
        # 一行展示），不参与 catalog 分组：父组按 selection_id 聚合、组内
        # case 按真实 ZTEST 用例（或 protocol_key）聚合，所以改 display 不会
        # 增减任何执行入口。缺省 suite = 展示时合并，alone = 展示时分开。
        display = _as_str(item.get("display"), where, diag, "suites[].display") \
            or "suite"
        cls = _as_str(item.get("class"), where, diag, "suites[].class") \
            or exec_["class"]
        if not SUITE_RE.match(name or ""):
            diag.err(where, "套件名 %r 不合法" % name)
            continue
        if display not in ("suite", "alone"):
            diag.err(where, "suites[%s].display 只能是 suite|alone，收到 %r"
                     % (name, display))
        if cls not in SUITE_CLASSES:
            diag.err(where, "suites[%s].class 只能是 %s，收到 %r"
                     % (name, list(SUITE_CLASSES), cls))
        # cores 缺省 = 包声明的每个核都有这个套件；写了就是显式限定。
        scopes = None
        raw_cores = item.get("cores")
        if raw_cores is not None:
            scopes = []
            for role_item in (raw_cores if isinstance(raw_cores, list)
                              else [raw_cores]):
                role_item = _as_str(role_item, where, diag, "suites[].cores")
                if role_item not in CORE_ROLES:
                    diag.err(where, "suites[%s].cores 的元素只能是 %s，收到 %r"
                             % (name, list(CORE_ROLES), role_item))
                    continue
                scopes.append(role_item)
            if not scopes:
                diag.err(where, "suites[%s].cores 不能为空（省略表示所有核）" % name)
                scopes = None
        pack["suites"].append({
            "name": name,
            "display": display,
            "class": cls,
            "dispatch": bool(item.get("dispatch", exec_["dispatch"])),
            "description": _as_str(item.get("description"), where, diag,
                                   "suites[].description"),
            "cores": scopes,
        })
    declared_roles = pack.get("declared_cores") or []
    for suite in pack["suites"]:
        for role_item in suite["cores"] or []:
            if role_item not in declared_roles:
                diag.err(where, "suites[%s].cores 里的 %r 不在 core 清单 %s 里"
                         % (suite["name"], role_item, declared_roles))

    # ---- logical（可选）：显式逻辑测试清单 ----
    # 不写：组内 case 由**真实 ZTEST 用例**自动聚合（一条用例一条逻辑 case，
    # 键 = 套件/用例）。写了：这些声明就是该包的组内 case（键 = protocol_key，
    # I3C 走这条），声明吃掉的用例不再自动聚合；没被声明覆盖的用例照样
    # 自动成条。唯一判据是“有没有声明”，与 display / 套件名无关。
    pack["logical"] = []
    seen_logical = set()
    suite_names = {s["name"] for s in pack["suites"]}
    for item in _as_list(raw.get("logical"), where, diag, "logical"):
        if not isinstance(item, dict):
            diag.err(where, "logical 的元素必须是映射 {id, category, endpoints}")
            continue
        _unknown_keys(item, LOGICAL_KEYS, where, diag, "logical[]")
        lid = _as_str(item.get("id"), where, diag, "logical[].id")
        if not lid or not ID_RE.match(lid) or len(lid) > 32:
            diag.err(where, "logical[].id %r 不合法（%s，1..32 字符）"
                     % (lid, ID_RE.pattern))
            continue
        if lid in seen_logical:
            diag.err(where, "logical[].id 重复：%r（一个逻辑测试只能声明一次）"
                     % lid)
            continue
        seen_logical.add(lid)
        category = _as_str(item.get("category"), where, diag,
                           "logical[].category") or "single"
        if category not in LOGICAL_CATEGORIES:
            diag.err(where, "logical[%s].category 只能是 %s，收到 %r"
                     % (lid, list(LOGICAL_CATEGORIES), category))
        protocol = _as_str(item.get("protocol"), where, diag,
                           "logical[].protocol")
        protocol_key = _as_str(item.get("protocol_key"), where, diag,
                               "logical[].protocol_key")
        label = _as_str(item.get("label"), where, diag, "logical[].label") or lid
        endpoints = []
        for ep in _as_list(item.get("endpoints"), where, diag,
                           "logical[].endpoints"):
            if not isinstance(ep, dict):
                diag.err(where, "logical[%s].endpoints 的元素必须是映射" % lid)
                continue
            _unknown_keys(ep, ENDPOINT_KEYS, where, diag,
                          "logical[%s].endpoints[]" % lid)
            role = _as_str(ep.get("role"), where, diag,
                           "logical[%s].endpoints[].role" % lid)
            suite = _as_str(ep.get("suite"), where, diag,
                            "logical[%s].endpoints[].suite" % lid)
            host_pack = _as_str(ep.get("pack"), where, diag,
                                "logical[%s].endpoints[].pack" % lid)
            kind = _as_str(ep.get("kind"), where, diag,
                           "logical[%s].endpoints[].kind" % lid) or "case"
            tests = []
            for tok in _as_list(ep.get("tests"), where, diag,
                                "logical[%s].endpoints[].tests" % lid):
                tok = _as_str(tok, where, diag, "endpoints[].tests")
                if tok is None:
                    continue
                if tok != "*" and not SUITE_RE.match(tok):
                    diag.err(where, "logical[%s] 的用例名 %r 不合法" % (lid, tok))
                    continue
                tests.append(tok)
            if not tests:
                tests = ["*"]
            required = ep.get("required", True)
            if not isinstance(required, bool):
                diag.err(where, "logical[%s].endpoints[].required 只能是 true/false"
                         % lid)
                required = True
            if not role:
                diag.err(where, "logical[%s] 的端点缺 role" % lid)
                continue
            if not suite or not SUITE_RE.match(suite):
                diag.err(where, "logical[%s] 的端点 suite %r 不合法" % (lid, suite))
                continue
            if kind not in ENDPOINT_KINDS:
                diag.err(where, "logical[%s] 的端点 kind 只能是 %s，收到 %r"
                         % (lid, list(ENDPOINT_KINDS), kind))
            if host_pack is None and suite not in suite_names:
                diag.err(where, "logical[%s] 引用了本包未声明的套件 %r"
                         % (lid, suite))
            endpoints.append({"role": role, "pack": host_pack, "suite": suite,
                              "tests": tests, "required": required,
                              "kind": kind})
        if not endpoints:
            diag.err(where, "logical[%s] 至少需要一个端点" % lid)
            continue
        # 类别与端点形状必须自洽：声明层把“哪些形态是合法的”说清楚，别等
        # 运行期拼出一个半截的逻辑测试。
        if category == "single" and len(endpoints) != 1:
            diag.err(where, "logical[%s]：single 只能有 1 个端点（收到 %d）"
                     % (lid, len(endpoints)))
        if category in ("pair", "multi_role") and len(endpoints) < 2:
            diag.err(where, "logical[%s]：%s 至少需要 2 个端点" % (lid, category))
        if category in ("service", "boot_state"):
            if len(endpoints) != 1:
                diag.err(where, "logical[%s]：%s 只能有 1 个端点"
                         % (lid, category))
            want = "service" if category == "service" else "boot"
            if endpoints[0]["kind"] != want:
                diag.err(where, "logical[%s]：%s 的端点 kind 必须是 %r"
                         % (lid, category, want))
        if category == "pair" and not protocol:
            diag.err(where, "logical[%s]：pair 必须声明 protocol（可选 protocol_key）"
                     % lid)
        pack["logical"].append({
            "id": lid,
            "label": label,
            "category": category,
            "protocol": protocol,
            "protocol_key": protocol_key,
            "description": _as_str(item.get("description"), where, diag,
                                    "logical[].description"),
            "endpoints": endpoints,
        })

    # ---- 预算红线：MBOX / SHMEM 一律不得由测试包新增 ----
    # 声明层硬规则（与能不能编无关），所以放在 basic。
    if pack["budget"]["mbox_channels"]:
        diag.err(where, "budget.mbox_channels 必须为 0：测试包不得新增 MBOX 通道")
    if pack["budget"]["shmem_bytes"]:
        diag.err(where, "budget.shmem_bytes 必须为 0：测试包不得新增/重定义共享内存")

    # ---- 到此为止就是 basic 层。语义层只对真正进入本次装配的包做 ----
    pack["ztest_active"] = []
    pack["ztest_conditional"] = []
    pack["ztest_cases"] = {}
    pack["schema_layer"] = "basic"
    if semantic:
        check_pack_semantics(pack, diag)
        pack["schema_layer"] = "semantic"
    return pack


def check_pack_semantics(pack, diag):
    """语义层：声明与源码/编译形态是否对得上（见 ``load_pack`` 的两层说明）。

    只接受已经过了 basic 层的包模板；产出 ``ztest_active`` / ``ztest_conditional``
    / ``ztest_cases`` —— 逐 case 权威表的原材料。只有**未被请求**（false）的包
    不会走到这里；被请求的包无论 status 是 ready 还是 blocked 都要过 —— 它真的
    编进了镜像，权威表也真的要为它算 case_id。status 不进本函数的任何分支。
    """
    where = pack["where"]
    if not pack["suites"]:
        diag.err(where, "suites 不能为空（一个包至少要声明一个套件）")
    for role_item in pack.get("cores") or []:
        kept = [s for s in pack["suites"]
                if not s["cores"] or role_item in s["cores"]]
        if not kept:
            diag.err(where, "%s 核实例化后一个套件都不剩（cores 限定把它清空了）"
                     % role_item)

    # ---- suite/source 双向交叉校验 ----
    headers = [os.path.join(pack["srcdir"], f)
               for f in sorted(os.listdir(pack["srcdir"]))
               if f.endswith((".h", ".c"))]
    active, unknown = collect_ztest_suites(pack["src_abs"], headers)
    declared_names = [s["name"] for s in pack["suites"]]
    for name in declared_names:
        if name not in active and name not in unknown:
            diag.err(where, "声明了套件 %r，但 sources 里没有编入的 ZTEST_SUITE(%s)"
                     % (name, name))
    for name in sorted(active):
        if name not in declared_names:
            diag.err(where, "源码里有 ZTEST_SUITE(%s) 但 suite.yaml 没声明它" % name)
    for name in sorted(unknown):
        if name not in declared_names:
            diag.warn(where, "源码里有条件编译的 ZTEST_SUITE(%s)，suite.yaml 未声明"
                             "（条件无法静态求值）" % name)
    pack["ztest_active"] = sorted(active)
    pack["ztest_conditional"] = sorted(unknown)

    # ---- 用例级：每个套件注册了哪些用例（生成稳定 case_id 的原材料）----
    pack["ztest_cases"] = collect_ztest_cases(pack["src_abs"], headers)
    # LOCAL(810): 套件本身无条件编入、但里面的 ZTEST 全在 #if 里（Kconfig 门控），
    # 静态枚举会得到 0 个用例。这时不能报"没有用例"（源码里明明有），也不能
    # 假装知道用例名 —— 记一条告警，构建期 --tables 用真实 preproc 结果定夺。
    cond_cases = set()
    for _path in headers:
        try:
            _text = open(_path, "r", encoding="utf-8", errors="replace").read()
        except OSError:
            continue
        for _name in declared_names:
            if re.search(r"ZTEST\s*\(\s*%s\s*," % re.escape(_name), _text):
                cond_cases.add(_name)
    for name in declared_names:
        tests = pack["ztest_cases"].get(name) or []
        if not tests and name in cond_cases:
            diag.warn(where, "套件 %r 的用例全部是条件编译的（静态枚举为空），"
                             "case_id 只能按 '*' 合成" % name)
        elif not tests and name not in unknown:
            diag.err(where, "套件 %r 在源码里没有可枚举的 ZTEST(%s, <case>)；"
                            "逐 case 结果表无法为它生成稳定 case_id" % (name, name))
        elif len(tests) > 1 and name in unknown:
            diag.warn(where, "套件 %r 的用例是条件编译的，case_id 只能按 '*' 合成"
                             % name)
    pack["ztest_cases"] = {k: v for k, v in pack["ztest_cases"].items()
                           if k in declared_names}


# ------------------------------------------------------------- app resolve

def _one_line(text):
    """把多行的 blocked_reason / 解除条件压成一行，放进告警与错误信息里。"""
    return " ".join((text or "").split()) or "（未写原因）"


def resolve(root, app_id, diag, selected_packs=None):
    """一次解析整个应用：选择面 -> 启用包集合 -> 双核校验。

    ``selected_packs``（可选）是 CMake 传入的包 id 列表（<app>/packs.cmake）。
    给了就不再读 selection.json；两种来源最后都归一成同一个 selection 结构。
    """
    plat = load_platform(root, diag)
    # 物理资源集合（可选）：先于包加载，因为包 resources[] 的 canonical 闭包
    # 与“哪些名字属于同一个物理资源”都从这里查。
    catalog = load_resources(root, diag)
    if plat is None:
        diag.raise_if_bad()
        return None

    # 0) 包边界静态约定：含 disabled / blocked 在内的所有包目录
    _check_pack_layout(root, diag)

    # 1) selection_id -> 包（只 peek identity，未启用的包不加载）
    pack_ids = scan_pack_ids(root, diag)
    by_selection = {}
    blocked = {}
    known = set()
    for pid in pack_ids:
        info = peek_pack(root, pid, diag)
        if info is None:
            continue
        sid = info["selection_id"]
        if not sid:
            diag.err(_pack_where(root, _pack_dir(root, pid)),
                     "suite.yaml 缺少 selection_id（选择面的键）")
            continue
        known.add(sid)
        by_selection.setdefault(sid, []).append(pid)
        if info["status"] == "blocked":
            blocked.setdefault(sid, []).append({
                "pack": pid,
                "reason": info["blocked_reason"],
                "unblock_conditions": list(info.get("unblock_conditions") or []),
                "unblock_source": info.get("unblock_source"),
            })

    # 选择面：CMake 给了包列表就用它（packs.cmake），否则退回 selection.json。
    if selected_packs is None:
        selection = load_selection(root, app_id, diag)
    else:
        selection = selection_from_packs(app_id, by_selection, selected_packs, diag)
    if selection is None:
        diag.raise_if_bad()
        return None

    # 1b) 全目录映射：选择面的**每一行**都必须真的有包，true/false 都不例外。
    #     只登记一行 false、连源码都没搬进来的“空壳条目”，在厂家目录变动后会静默
    #     变成“以后再说”。所以这里把它当成声明错误当场拦下来。
    for sid in sorted(selection["tests"]):
        if sid in known:
            continue
        if selection["tests"][sid]:
            diag.err("selection.json",
                     "tests.%s = true，但没有任何已适配的包声明 selection_id: %s"
                     "（先把厂家源码与 suite.yaml 迁进 packs/<id>/ 再打开这一行；"
                     "只登记空行不算）" % (sid, sid))
        else:
            diag.err("selection.json",
                     "tests.%s = false，但也没有任何包目录声明 selection_id: %s"
                     "（全目录映射要求：关闭的厂家测试也必须迁入源码与 suite.yaml，"
                     "只是默认 false）" % (sid, sid))

    # 1c) 迁移状态是**元数据**，不是装配闸门。status: blocked 只说明“适配还没
    #     做完”，不说明“这一版镜像里不能有它”：把 selection.json 那一行改 true，
    #     就按 true 装（源码/conf/overlay/依赖/容量/冲突全都照常校验）。生成器替
    #     用户“静默改成 false”或直接拒绝构建，都会让 selection.json 与实际镜像
    #     各说一套 —— 那才是真正查不出来的状态。原因与解除条件在 3b) 里随装配
    #     结果一起报到告警 / summary / manifest。
    for sid in sorted(known - set(selection["tests"])):
        diag.err("selection.json",
                 "packs 里存在 selection_id %r，但 selection.json 的 tests 里没有这一行"
                 "（每个逻辑测试都必须显式 enabled/disabled）" % sid)
    if not diag.ok():
        diag.raise_if_bad()

    # 2) 基础 schema：**每一个登记的包**都要过（true / false / blocked 一律）。
    #    只有进入本次装配的包才继续走语义层（ZTEST 交叉校验 / 套件枚举）——
    #    按 disabled 就完全不查等于“关了再塞进去”，那就永远查不出来了。
    #    加载得到的是“包模板”；多核包在下一步按核落成实例，实例键 = 包 id + 核。
    enabled = set(selection["enabled"])
    templates = {}
    for sid in sorted(by_selection):
        for pid in by_selection[sid]:
            tpl = load_pack(root, pid, diag, semantic=(sid in enabled))
            if tpl is None:
                continue
            if tpl["selection_id"] != sid:
                diag.err(tpl["where"], "selection_id 与 peek 结果不一致（%r != %r）"
                         % (tpl["selection_id"], sid))
            templates[pid] = tpl
    diag.raise_if_bad()

    # 3) 按 selection.json 装配。**不看 status**：这一循环里没有任何 status
    #    分支，blocked 包也在这里被落成实例（“requested 就是装配”）。
    packs = {}
    for sid in selection["enabled"]:
        for pid in by_selection.get(sid, []):
            tpl = templates[pid]
            # 单核包保持原来的键（= 包目录名），多核包用 <包>/<角色>。
            multi = len(tpl["declared_cores"]) > 1
            for core in tpl["cores"]:
                key = "%s/%s" % (pid, core) if multi else pid
                packs[key] = _instantiate(tpl, core, key)
            for item in tpl["blocked_cores"]:
                diag.warn(tpl["where"],
                          "%s 核已声明但不参与本次装配：%s（把 blocked_cores 里这一项"
                          "去掉就变成闭合计划，容量/依赖/冲突由生成器重新校验）"
                          % (item["core"], item["reason"]))

    # 3b) 迁移状态与装配结果分开报：被请求且仍是 blocked 的包，已在 3) 里编入，
    #     这里只把“为什么还没适配完 / 做到什么可以解除”说清楚。它是**告警**，
    #     不是错误：拒绝构建就等于让 selection.json 与镜像各说一套。
    for sid in selection["enabled"]:
        for pid in by_selection.get(sid, []):
            tpl = templates.get(pid)
            if tpl is None or tpl.get("status") != "blocked":
                continue
            instances = sorted(k for k, p in packs.items() if p["id"] == pid)
            diag.warn(tpl["where"],
                      "selection.json 把 %s 置为 true，而它的迁移状态仍是 blocked："
                      "已按请求编入 %s（status 只做迁移状态与诊断元数据，不阻止装配）。"
                      "原因：%s；解除条件：%s"
                      % (sid, ", ".join(instances) or "<none>",
                         _one_line(tpl["blocked_reason"]),
                         " / ".join(tpl.get("unblock_conditions") or [])
                         or "（未写解除条件）"))

    # 3c) 请求即装配：selection 里 true 的每一行都必须真的落到至少一个实例上。
    #     这里刻意不提供任何“effective 裁剪”—— 少装一个包就是生成器丢了它，
    #     必须当场报错，而不是解释成“这一版先不装”。
    for sid in selection["enabled"]:
        if not any(p["selection_id"] == sid for p in packs.values()):
            diag.err("selection.json",
                     "tests.%s = true，但生成器没有把它装进任何核"
                     "（禁止静默裁剪：请求的包必须全部进入装配）" % sid)
    diag.raise_if_bad()

    # 4) 每个实例的**真实编译输入**：源码 + 头（自动发现）+ #include 解析出的
    #    工程内文件。摘要与 CMake 依赖都从这里取，因此"改一个被包含的协议头"
    #    会同时改摘要、触发重装配。
    # 作用域按**真实目录**算（app_scope_roots）：投影下 cpu1/cpu2 是软链，只给
    # root 会让这里的 include 解析把工程内头当成“外部头”而丢弃。
    tracked_roots = tuple([ITEST_SHARED_ROOT] + app_scope_roots(root))
    for pack in packs.values():
        includes = resolve_local_includes(
            pack["src_abs"] + pack["hdr_abs"],
            _include_search_dirs(pack), tracked_roots)
        pack["included_abs"] = sorted(includes)
        # 一律落成 realpath：同一文件不能因为拼接方式不同就在清单里出现两次
        # （否则输入条数与摘要取决于调用方怎么拼路径）。
        pack["input_abs"] = sorted({os.path.realpath(p) for p in
                                   set(pack["src_abs"]) |
                                   set(pack["hdr_abs"]) | includes})

    _check_unique(packs, diag)
    _check_dependencies(packs, diag)
    dual = _check_dual(packs, selection, diag)
    # 资源：canonical 闭包 + 同核互斥；返回逐条声称行（plan/manifest/运行时表/摘要共用）。
    resource_rows = _check_resources(packs, plat, catalog, diag)
    _check_danger(packs, plat, diag)
    budget_report = _check_budget(packs, plat, diag)
    _check_overlays(packs, plat, root, diag)
    diag.raise_if_bad()

    inventory = {
        "packs": {sid: list(ids) for sid, ids in sorted(by_selection.items())},
        # 兼容旧读法：所有迁移状态为 blocked 的包（含未被请求的）。新代码请看
        # summary["packs"]：那里把 requested / assembled / 迁移状态分开写。
        "blocked": [{"selection_id": sid, "pack": item["pack"],
                     "reason": item["reason"],
                     "unblock_conditions": item["unblock_conditions"]}
                    for sid in sorted(blocked) for item in blocked[sid]],
        # 校验层账目：basic = 全部登记包（含 false），semantic = 只对真正进了本次
        # 装配的包。跑 --check-all 时一眼能看出“关掉的那几个到哪一层”。
        "layers": {
            "basic": sorted(templates),
            "semantic": sorted(pid for pid, tpl in templates.items()
                                if tpl.get("schema_layer") == "semantic"),
        },
    }

    # 装配结果（按核）：实例键，不是包目录名 —— 同一个包的两核实例是两条编译单元集。
    role_to_cpu = {data["role"]: cid for cid, data in plat["cores"].items()}
    assembled = {cid: [] for cid in ("cpu1", "cpu2")}
    for key in sorted(packs):
        cid = role_to_cpu.get(packs[key]["core"])
        if cid:
            assembled[cid].append(key)
    # 迁移专栏：**每个登记包一行**，把“请求了没 / 装进去没 / 迁移到哪一步 /
    # 为什么 / 怎么解除”放在同一处。不存在“effective 包集”：assembled 就是
    # 由 requested 直接装出来的结果，不受 status 影响。
    requested = set(selection["enabled"])
    assembled_by_pack = {}
    for key in sorted(packs):
        assembled_by_pack.setdefault(packs[key]["id"], []).append(key)
    migration = [{
        "pack": pid,
        "selection_id": templates[pid]["selection_id"],
        "status": templates[pid]["status"],
        "requested": templates[pid]["selection_id"] in requested,
        "assembled": sorted(assembled_by_pack.get(pid, [])),
        "blocked_reason": templates[pid]["blocked_reason"],
        "unblock_conditions": list(templates[pid].get("unblock_conditions") or []),
        "unblock_source": templates[pid].get("unblock_source"),
    } for pid in sorted(templates)]

    return {
        "app": app_id,
        "platform": plat,
        "selection": selection,
        "selection_hash": _fnv1a32(canonical_selection(selection)),
        "packs": packs,
        "dual": dual,
        "budget_report": budget_report,
        "inventory": inventory,
        "requested": list(selection["enabled"]),
        "assembled": assembled,
        "migration": migration,
        # 物理资源：catalog 是“平台侧怎么描述”的声明，rows 是“本次装配里谁
        # 声称了哪份资源”的结果。两者都不含任何运行期仲裁状态。
        "resources": {"catalog": catalog, "rows": resource_rows},
    }


def _fnv1a32(text):
    h = 0x811C9DC5
    for byte in (text or "").encode("utf-8"):
        h ^= byte
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def _check_unique(packs, diag):
    """唯一性按 **包 id + 核** 判定。

    同一个包的两核实例（mbedtls 那种一份源码、两个后端）合法：它们的
    command 与套件名完全相同，但落在不同核上，`itest run <selection_id>`
    的路由本来就是按核选的（runner 只认父组 selection_id，不认 command、
    包名或套件名）。真正冲突的是“同一核里两个包抢同一个 command/套件名”。
    """
    by_cmd, suite_owner = {}, {}
    for pack in packs.values():
        cmd = pack["command"]
        key = (cmd, pack["core"])
        if key in by_cmd:
            diag.err(pack["where"], "command %r 在 %s 核上与 %s 冲突"
                     % (cmd, pack["core"], by_cmd[key]["where"]))
        else:
            by_cmd[key] = pack
        for suite in pack["suites"]:
            name = suite["name"]
            prev = suite_owner.get(name)
            if prev is None:
                suite_owner[name] = pack
            elif prev["core"] == pack["core"]:
                diag.err(pack["where"], "套件名 %r 与 %s 重名（同一核内必须唯一）"
                         % (name, prev["where"]))
            elif prev["id"] == pack["id"]:
                # 同一个包按核实例化：套件名本来就应该一样，不是重名。
                pass
            else:
                diag.warn(pack["where"],
                          "套件名 %r 在另一核（%s）也有；itest list 合并显示时会重名"
                          % (name, prev["core"]))


def _instances_of(packs, pack_id):
    """依赖按包 id 声明，落到实例上可能不止一个。"""
    return [key for key, pack in packs.items() if pack["id"] == pack_id]


def _check_dependencies(packs, diag):
    for pid, pack in packs.items():
        for dep in pack["dependencies"]:
            if not _instances_of(packs, dep):
                diag.err(pack["where"],
                         "依赖的包 %r 没有随本次 selection 启用（依赖闭包不完整："
                         "要么在 suite.yaml 里去掉它，要么在 selection.json 打开" % dep)
    state = {}

    def visit(pid, trail):
        mark = state.get(pid, 0)
        if mark == 1:
            diag.err("selection.json", "包依赖成环：%s" % " -> ".join(trail + [pid]))
            return
        if mark == 2:
            return
        state[pid] = 1
        pack = packs.get(pid)
        if pack is not None:
            for dep in pack["dependencies"]:
                for dep_key in _instances_of(packs, dep):
                    visit(dep_key, trail + [pid])
        state[pid] = 2

    for pid in packs:
        visit(pid, [])


def _check_dual(packs, selection, diag):
    """同一 selection_id 的 controller / target / helper 自动闭合双核绑定。"""
    groups = {}
    for key, pack in packs.items():
        if pack["peer"]:
            groups.setdefault(pack["selection_id"], []).append(pack)
    if len(groups) > 1:
        diag.err("selection.json",
                 "一次只能绑定一组双核测试，实际有 %s（其余包不得声明 peer）"
                 % sorted(groups))
        return None
    if not groups:
        return None

    sid, members = list(groups.items())[0]
    prim = [p for p in members if p["peer"]["role"] == "primary"]
    sec = [p for p in members if p["peer"]["role"] == "secondary"]
    if len(prim) != 1 or len(sec) != 1:
        have = {p["instance"]: p["peer"]["role"] for p in members}
        diag.err("selection.json",
                 "双核测试 %r 需要恰好一个 primary 包与一个 secondary 包（helper 不写 peer），"
                 "实际 %s。缺半边就是缺 helper：请先适配对核的包再打开这一行。" % (sid, have))
        return None
    for pack, want_role in ((prim[0], "primary"), (sec[0], "secondary")):
        if pack["core"] != want_role:
            diag.err(pack["where"], "peer.role=%r 的包必须属于 %s 核（core=%r）"
                     % (pack["peer"]["role"], want_role, pack["core"]))
    for field in ("protocol", "version"):
        if prim[0]["peer"][field] != sec[0]["peer"][field]:
            diag.err(prim[0]["where"], "peer.%s 两侧不一致：%r vs %r"
                     % (field, prim[0]["peer"][field], sec[0]["peer"][field]))
    if not any(s["dispatch"] for s in sec[0]["suites"]):
        diag.warn(sec[0]["where"],
                  "secondary 包没有任何 dispatch 套件；双核绑定的意义可疑")
    return {
        "selection_id": sid,
        "protocol": prim[0]["peer"]["protocol"],
        "version": prim[0]["peer"]["version"],
        # 配对靠实例键定位：同一个包的两核实例 id 相同，拿 id 比会两核都命中。
        "primary_pack": prim[0]["instance"],
        "secondary_pack": sec[0]["instance"],
        "helpers": sorted(p["instance"] for p in packs.values()
                          if p["selection_id"] == sid and not p["peer"]),
    }


def _check_resources(packs, plat, catalog, diag):
    """同核资源冲突 + canonical 物理资源闭包（**只看集合，不看遍历顺序**）。

    两件事放在一起判，因为它们引用同一份 ``(核, canonical 集合)`` 键：

    1) **闭包**：包的 ``resources[].id`` 先按 resources.yaml 的 claims 表解析成
       canonical 集合名（``i2c5`` → ``i3c5_i2c5``）。
       集合 id 本身也是可解析的名字（写 ``i3c5_i2c5`` 与写 ``i3c5``/``i2c5``
       等价，也是保留集合唯一可能被点到的入口）。
       没登记的 id 退化成它自己（单元素集合）—— 这是既有包（``flash1`` /
       ``trc0`` / ``spi1`` …）的现状，不为了过校验去补登记。
       ``managed`` 是例外：它 **必须** 解析到某个集合，否则写一条 managed
       就等于宣布“我不参与互斥”，那就是一条后门。
       ``reserved`` 集合（TPM strap 一类）任何模式都不得声称。

    2) **互斥**：按 ``(核角色, canonical)`` 收集声称者，再按集合语义判：

      * 只有 shared（任意多个）—— 无冲突：大家都只是读/复用。
      * 出现 exclusive（一个或多个）—— 只要声称者不止一个就失败，与谁先谁后无关。
      * ``managed`` **不参与**互斥：它表达的是“我使用这份共享物理资源、所有权
        不在我”，因此既不与 exclusive 冲突，也不占用名额。代价是“本次装配里
        没有任何 exclusive 声称者”时没人负责切换，所以发一条告警（运行期
        owner 属于后续任务，不在这里实现）。

    返回逐条声称的**资源行**（plan / manifest / 运行时表 / 摘要都用它）：
    一行 = 一个包对一份资源的一次声称；顺序按 (核 id, canonical, 包实例, claim)
    排序，于是同一集合无论 selection 行序如何，行集完全一致。
    """
    role_to_cpu = {data["role"]: cid for cid, data in plat["cores"].items()}
    by_claim = (catalog or {}).get("by_claim") or {}
    set_by_id = {s["id"]: s for s in (catalog or {}).get("sets") or []}

    def _set(set_id):
        return set_by_id.get(set_id) or {}

    def _resolve(rid):
        """名字 -> canonical 集合：claims 表优先，其次是集合 id 本身。

        集合 id 也是名字，于是 ``resources[].id`` 直接写 canonical 名与写成员名
        等价；也让 ``reserved`` 集合真能拦下“按集合名声称”的写法 —— 保留集合
        的 claims 必须为空，若只认 claims 表，保留判定就永远走不到。
        """
        sid = by_claim.get(rid)
        if sid is None and rid in set_by_id:
            sid = rid
        return sid

    claims = {}
    managed = {}
    rows = []
    for key in sorted(packs):
        pack = packs[key]
        cid = role_to_cpu.get(pack["core"]) or pack["core"]
        # 同一个包把同一资源写两遍：合并成一次声称，模式取强者（exclusive）。
        per_claim = {}
        pack_modes = {}
        for res in pack["resources"]:
            pc = per_claim.setdefault(res["id"], {"claim": res["id"],
                                                  "mode": res["mode"]})
            if res["mode"] == "exclusive" and pc["mode"] != "exclusive":
                pc["mode"] = "exclusive"
        for rid in sorted(per_claim):
            mode = per_claim[rid]["mode"]
            set_id = _resolve(rid)
            if set_id is not None and _set(set_id).get("mode") == "reserved":
                diag.err(pack["where"],
                         "资源 %r 属于保留集合 %r（platform 保留，任何包都不得声称）"
                         % (rid, set_id))
                continue
            if mode == "managed":
                if set_id is None:
                    diag.err(pack["where"],
                             "resources[].id %r 以 managed 声称，但 resources.yaml 里"
                             "没有任何集合声明它：managed 只能用于平台侧登记过的共享"
                             "物理资源（否则它就是一条绕过互斥判定的后门）。请先在"
                             "resources.yaml 的某个集合里登记这个 claim，或改用 "
                             "exclusive/shared 承担互斥语义" % rid)
                    continue
                managed.setdefault((pack["core"], set_id), []).append(
                    (key, pack, rid))
            else:
                # 同一个包的多个名字可能归并到同一个集合（i3c5 + i2c5 ->
                # i3c5_i2c5）：对互斥判定而言那是**一次**声称，不是两次。
                canon = set_id or rid
                prev = pack_modes.get(canon)
                if prev == "exclusive" or mode == "exclusive":
                    pack_modes[canon] = "exclusive"
                else:
                    pack_modes[canon] = "shared"
            rows.append({
                "pack": key,
                "core": cid,
                "role": pack["core"],
                "claim": rid,
                "set": set_id or rid,
                "mode": mode,
                # owner：“runtime” = 所有权交给运行期 owner（本层不实现）；
                # “pack” = 由本包自己承担互斥。
                "owner": "runtime" if mode == "managed" else "pack",
                "resolved": set_id is not None,
                "kind": _set(set_id).get("kind") or "",
                "nodes": list(_set(set_id).get("nodes") or []),
                "pins": list(_set(set_id).get("pins") or []),
            })
        # 包内归并后的声称进互斥集合：一个包对一份资源只有一次声称。
        for canon in sorted(pack_modes):
            claims.setdefault((pack["core"], canon), []).append(
                (key, pack, pack_modes[canon]))

    for (core, canon) in sorted(claims):
        owners = claims[(core, canon)]
        if len(owners) < 2:
            continue
        exclusive = [o for o in owners if o[2] == "exclusive"]
        if not exclusive:
            continue
        for key, pack, mode in exclusive:
            others = ", ".join(sorted({o[1]["where"] for o in owners
                                       if o[1] is not pack}))
            diag.err(pack["where"],
                     "互斥资源 %r 已被 %s 占用（同核不可同时启用；本包以 %s 声称）"
                     % (canon, others, mode))

    for (role, set_id) in sorted(managed):
        owners = claims.get((role, set_id)) or []
        if any(o[2] == "exclusive" for o in owners):
            continue
        users = sorted({o[1]["where"] for o in managed[(role, set_id)]})
        diag.warn("selection.json",
                  "managed 资源集合 %r 在 %s 核上没有 exclusive 声称者：%s 把所有权"
                  "交给运行期 owner，而本次装配里并没有这样的 owner（运行期仲裁属"
                  "后续任务）。装配不因此失败，但运行期这些包会与别的使用者共用同一份"
                  "物理资源" % (set_id, role, ", ".join(users)))

    rows.sort(key=lambda r: (r["core"], r["set"], r["pack"], r["claim"]))
    return rows


def _check_danger(packs, plat, diag):
    allowed = set(plat["destructive_capabilities"])
    provided = set()
    for pack in packs.values():
        for cap in pack["capabilities"]:
            provided.add(cap)
            if cap not in allowed:
                diag.err(pack["where"],
                         "capabilities 里的 %r 不在 platform.destructive_capabilities（%s）里"
                         % (cap, sorted(allowed)))
        if pack["execution"]["class"] == "destructive":
            if pack["execution"]["reset"] == "none" \
                    and pack["execution"]["reset_after"] == "none" \
                    and not (set(pack["capabilities"]) & allowed):
                diag.err(pack["where"],
                         "class=destructive 的包必须声明 reset / reset_after，"
                         "或提供平台承认的破坏性能力")
        if pack["execution"]["class"] == "blocked" and not pack["adaptations"]:
            diag.warn(pack["where"], "class=blocked 但 adaptations 里没有任何原因说明")
        if pack["execution"]["class"] != "blocked" and pack["execution"]["dispatch"]:
            if pack["core"] != "secondary":
                diag.warn(pack["where"],
                          "dispatch=true 但本包在 %s（通常被动派发发生在次核）" % pack["core"])
    declared = {n["capability"] for n in plat["not_provided"]}
    for cap in sorted(allowed - provided - declared):
        diag.warn("selection.json",
                  "平台承认的破坏性能力 %r 本次没有任何包提供（也没有写进 not_provided）；"
                  "对应命令会返回 NOT SUPPORTED" % cap)


def _check_budget(packs, plat, diag):
    pbudget = plat["budget"]
    report = {}
    for cid in ("cpu1", "cpu2"):
        mine = [p for p in packs.values() if p["core"] == plat["cores"][cid]["role"]]
        reserve = plat["cores"][cid]["reserve"]
        limit = plat["cores"][cid]["limit"]
        totals = {k: sum(p["budget"][k] for p in mine)
                  for k in ("rom_kb", "ram_kb", "stack_bytes", "mbox_channels",
                            "shmem_bytes")}
        for key in MEM_KEYS:
            need = reserve.get(key, 0) + totals[key]
            cap = limit.get(key, 0)
            text = "%d+%d=%d/%d" % (reserve.get(key, 0), totals[key], need, cap)
            report["%s_%s" % (cid, key)] = text
            if cap and need > cap:
                diag.err("selection.json",
                         "%s %s 预算超限：reserve %d + 包 %d = %d > 上限 %d。"
                         "把 selection.json 里最占空间的测试改成 false 再构建。"
                         % (cid, key.upper(), reserve.get(key, 0), totals[key], need, cap))
        if totals["mbox_channels"] > pbudget["max_mbox_channels"]:
            diag.err("selection.json", "%s 申请的 MBOX 通道 %d > 平台允许的 %d"
                     % (cid, totals["mbox_channels"], pbudget["max_mbox_channels"]))
        if totals["shmem_bytes"] > pbudget["max_shmem_bytes"]:
            diag.err("selection.json", "%s 申请的共享内存 %d > 平台允许的 %d"
                     % (cid, totals["shmem_bytes"], pbudget["max_shmem_bytes"]))
    return report


def _check_overlays(packs, plat, root, diag):
    seen = set()
    for pack in packs.values():
        for overlay in pack["overlay_abs"]:
            # 多核包的共享 overlay 会被两个实例各扫一次，报错会成对出现。
            if overlay in seen:
                continue
            seen.add(overlay)
            rel = os.path.relpath(overlay, root)
            check_overlay(overlay, rel, plat["guard"], diag)


# ------------------------------------------------------------ per-core plan

# 逐 case 结果同步的线格式版本。**不是**手抄的第二个常量：唯一权威是
# common/itest_res_proto.h 的 ITEST_RES_PROTO_VERSION，生成器在 build_app_plan
# 里直接解析头文件做核对（check_res_proto_version），不一致就拒绝生成；
# selftest 也会独立解析那一行做断言。这样“改了线格式却忘了改生成器”在构建期
# 就炸，而不是等 HELLO 判 INCOMPLETE。
RES_PROTO_VERSION = 2

RES_PROTO_HEADER = os.path.join(ITEST_SHARED_ROOT, "common", "itest_res_proto.h")
_RES_PROTO_DEFINE_RE = re.compile(
    r"^\s*#define\s+ITEST_RES_PROTO_VERSION\s+(\d+)u?\s*$", re.M)


def header_res_proto_version(path=None):
    """解析 itest_res_proto.h 里的 ITEST_RES_PROTO_VERSION（唯一权威）。

    返回 int；文件读不到或那一行解析不出来时返回 None —— 调用方必须把它
    当错误处理，不做“猜一个默认版本”的兜底。
    """
    try:
        with open(path or RES_PROTO_HEADER, encoding="utf-8") as fh:
            text = fh.read()
    except OSError:
        return None
    match = _RES_PROTO_DEFINE_RE.search(text)
    return int(match.group(1)) if match else None


def check_res_proto_version(diag, where="selection.json", path=None):
    """把生成器常量与 C 头文件里的线格式版本钉死（防再次漂移）。"""
    header = header_res_proto_version(path)
    if header is None:
        diag.err(where, "读不出 common/itest_res_proto.h 的 "
                        "ITEST_RES_PROTO_VERSION（%s）：生成器必须与线格式版本"
                        "同源核对，不允许拿默认值继续" % (path or RES_PROTO_HEADER))
    elif header != RES_PROTO_VERSION:
        diag.err(where, "生成器 RES_PROTO_VERSION=%d 与 common/itest_res_proto.h 的 "
                        "ITEST_RES_PROTO_VERSION=%d 不一致：改了线格式必须同步改 "
                        "tools/itest_pkg/model.py（summary.json 的 res_proto_version "
                        "与装配摘要的 proto 段都取自这个常量）"
                 % (RES_PROTO_VERSION, header))


def _sha16(path):
    """文件内容指纹（前 16 个 hex）。只用于装配摘要，不用于任何比较语义。"""
    try:
        with open(path, "rb") as fh:
            return hashlib.sha256(fh.read()).hexdigest()[:16]
    except OSError:
        return "-"


def _rel_input(path, root):
    """摘要里的路径名：优先用"相对应用根"的可读路径（换机器不变）。

    两边都先 ``realpath``：摘要不能因为调用方把 ``--root`` 写成相对路径还是
    绝对路径而变 —— 那会让同一棵树算出两个数。
    """
    path = os.path.realpath(path)
    if root:
        try:
            return os.path.relpath(path, os.path.realpath(root)).replace(
                os.sep, "/")
        except ValueError:
            pass
    return os.path.basename(path)


def _digest_segments(app_id, selection, packs, plat_path, root=None, shared=None,
                     resources=None):
    """装配摘要的输入清单（逐段累加，段分隔符写入哈希）。

    为什么不用 selection_hash：它只覆盖“哪几行是 true”。同一个选择面下，
    改了包内容 / suite.yaml / 源文件 / **被 include 的协议头** / 框架代码 /
    平台配置 / **物理资源集合**，它都看不出来，于是两份**内容不同**的镜像
    可以互相当成“同一批”。

    ``packs`` 必须是**两核的全集**：摘要描述的是"这一批固件"，单侧改动必须
    同时改变两核的数（这也是运行期 HELLO 比对的那个数）。
    """
    segs = ["app=" + app_id,
            "sel=" + canonical_selection(selection),
            "proto=%d" % RES_PROTO_VERSION,
            "plat=" + _sha16(plat_path)]
    # 物理资源集合（resources.yaml）：集合 id/kind/cores/nodes/pins/mode 都是
    # “这一批固件”的一部分 —— 归并关系一变，冲突判定与运行时资源表就变，
    # 两侧必须同时换摘要。
    for st in (resources or {}).get("sets") or []:
        segs.append("res=%s/%s/%s/%s/%s/%s" % (
            st["id"], st["kind"], ",".join(st.get("cores") or []),
            ",".join(st.get("nodes") or []), ",".join(st.get("pins") or []),
            st["mode"]))
    # 包的资源 id -> canonical 集合名：只把**归并结果**写进段里 —— 改一个
    # mode、或者把某个 id 改成归并到别的集合，摘要就必须变。
    by_claim = (resources or {}).get("by_claim") or {}
    for pid in sorted(packs):
        pack = packs[pid]
        peer = pack.get("peer") or {}
        # 段名用实例键（<包>/<核>）：同一个包的两核实例是两份不同的编译单元集，
        # 摘要必须能分开；单核包的实例键就是包目录名。
        segs.append("pack=" + pid)
        segs.append("pid=" + (pack["id"] or "-"))
        segs.append("sid=" + (pack["selection_id"] or "-"))
        segs.append("core=" + (pack["core"] or "-"))
        segs.append("peer=%s/%s/v%d" % (peer.get("protocol") or "-",
                                         peer.get("role") or "-",
                                         int(peer.get("version") or 0)))
        segs.append("def=" + ",".join(pack["defines"]))
        segs.append("feat=" + ",".join(pack["features"]))
        segs.append("caps=" + ",".join(pack["capabilities"]))
        # 每条资源声称（id -> canonical 集合名 + 模式）：这是“共享资源装配
        # 基础层”在跨核闸门上的唯一痕迹。
        for res in sorted(pack["resources"], key=lambda r: (r["id"], r["mode"])):
            segs.append("resreq=%s->%s/%s" % (
                res["id"], by_claim.get(res["id"], res["id"]), res["mode"]))
        segs.append("manifest=" + _sha16(os.path.join(pack["dir"], "suite.yaml")))
        # 真实编译输入：源码 + 自动发现/声明的包头 + include 解析出的工程内头。
        # 不再只看 suite.yaml 里那份手写 headers —— 它漏一个就是一个盲区。
        inputs = pack.get("input_abs") or (list(pack["src_abs"]) +
                                          list(pack["hdr_abs"]))
        for path in sorted(inputs):
            segs.append("in=%s:%s" % (_rel_input(path, root), _sha16(path)))
        for conf in pack["conf_abs"]:
            segs.append("conf=%s:%s" % (os.path.basename(conf), _sha16(conf)))
        for ov in pack["overlay_abs"]:
            segs.append("overlay=%s:%s" % (os.path.basename(ov), _sha16(ov)))
        for suite in pack["suites"]:
            segs.append("suite=%s/%s/%s/%d" %
                        (suite["name"], suite["class"], suite["display"],
                         1 if suite["dispatch"] else 0))
        # 逻辑测试声明也是装配输入：增删一条、改一个端点、改一次配对，
        # 都必须让两核摘要同时变化（否则一侧拿旧快照当本轮结果）。
        for entry in pack.get("logical") or []:
            eps = ";".join("%s/%s/%s/%s/%s/%d" % (
                ep["role"], ep["pack"] or "-", ep["suite"],
                ",".join(ep["tests"]), ep["kind"],
                1 if ep["required"] else 0)
                for ep in entry["endpoints"])
            segs.append("logical=%s/%s/%s/%s/%s/%s" % (
                entry["id"], entry["category"], entry["protocol"] or "-",
                entry["protocol_key"] or "-", entry["label"], eps))
    # 两核共编的框架代码与装配器本身（不是任何包的属性，但确是编译输入）。
    for path in sorted(shared or []):
        segs.append("sh=%s:%s" % (_rel_input(path, root), _sha16(path)))
    return segs


def _fnv_segments(segs):
    """段分隔 FNV-1a（与 C 侧 itest_res_eat 同一累积方式）。"""
    h = 0x811C9DC5
    for seg in segs:
        for byte in seg.encode("utf-8"):
            h ^= byte
            h = (h * 0x01000193) & 0xFFFFFFFF
        h ^= 0x1F
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def assembly_digest(app_id, selection, packs, plat_path, root=None, shared=None,
                    resources=None):
    """装配摘要（两核同一个数：它描述的是"这一批固件"）。

    ``packs`` 传两核实例的全集、``root`` 传应用根（只为可读路径名）、
    ``shared`` 传框架/生成器/应用自身的共享输入、``resources`` 传物理资源集合
    （resources.yaml 的解析结果）。四者都确定，因此两核各自算出的数一定相等。
    """
    return _fnv_segments(_digest_segments(app_id, selection, packs, plat_path,
                                          root, shared, resources))


def core_input_digest(app_id, selection, packs, plat_path, role,
                      root=None, shared=None, resources=None):
    """单核装配输入的摘要。

    对核交换"真实注册集合"时用它当戳：登记里的 core_digest 必须等于本核
    现在算出的值，否则说明对核那份登记是在别的源码/选择/conf 下产出的 ——
    拿它当权威表会把旧脏数据带进新镜像，所以必须重建对核。
    """
    mine = {k: v for k, v in packs.items() if v["core"] == role}
    return _fnv_segments(_digest_segments(app_id, selection, mine, plat_path,
                                          root, shared, resources))


def _own_registration(plan):
    """本核计划里"每个套件注册了哪些用例"（来自当前生效的枚举结果）。"""
    out = {}
    for pack in plan.get("_packs_full") or []:
        for suite in pack["suites"]:
            out[suite["name"]] = list(
                (pack.get("ztest_cases") or {}).get(suite["name"]) or [])
    return out


def _apply_registrations(plans, registrations, diag):
    """用**真实注册集合**覆盖静态枚举，并把声明与真实的差异报成 FATAL。

    三类差异都是构建期硬错误，不允许"差不多"：
      * 声明了但未注册（Kconfig/条件编译把整条源码排除了 —— 典型是
        ``#if defined(CONFIG_X)`` 包住的 ``ZTEST_SUITE``；声明必须反映
        实际编译条件，用 ``suites[].cores`` 限定或删掉）；
      * 注册了但未声明（新增了 ``ZTEST_SUITE`` 却忘了写 suite.yaml）；
      * 同一套件被两个包声明 / 镜像里重复注册（case_id 会碰撞或一 id 两义）。

    通过后，``pack["ztest_cases"]`` 就是真实注册名，case_id 因此从真实
    登记名算出（仍然只依赖规范串，不用链接序号）。
    """
    for cid in sorted(registrations):
        reg = registrations[cid]
        plan = plans[cid]
        where = "真实注册[%s/%s]" % (plan["app"], cid)
        by_suite = {}
        for pack in plan["_packs_full"]:
            for suite in pack["suites"]:
                other = by_suite.get(suite["name"])
                if other is not None:
                    diag.err(where, "套件 %r 同时被包 %s 与 %s 声明（一套件只能属于一个包）"
                             % (suite["name"], other["instance"], pack["instance"]))
                by_suite[suite["name"]] = pack
        for name in sorted(by_suite):
            if name not in reg.suites:
                diag.err(where, "suite.yaml 声明了套件 %r，但它在镜像里没有注册"
                                  "（该源码被 Kconfig/条件编译排除了）。声明必须"
                                  "反映实际编译条件：把该套件限定到真正编入的核"
                                  "（suites[].cores），或修正条件/删掉这条声明。" % name)
        for name in sorted(set(reg.suites) - set(by_suite)):
            diag.err(where, "镜像里注册了套件 %r（%d 条用例），但 suite.yaml 没声明它"
                     % (name, len(reg.suites[name])))
        for dup in reg.duplicates:
            diag.err(where, "镜像里重复注册：%s" % dup)
        for pack in plan["_packs_full"]:
            # LOCAL(810): 多核模板包的实例是 dict(template) 浅拷贝，
            # ``ztest_cases`` 这个嵌套 dict 被两核实例共享。原地 setdefault +
            # 逐项覆盖会让后应用的核（cpu2）把 cpu1 的用例表改成自己的——
            # 表现为 cpu1 的 catalog 多出只在 cpu2 上编译的用例。这里整体换新
            # dict，绝不原地改共享对象。
            cases = dict(pack.get("ztest_cases") or {})
            for suite in pack["suites"]:
                name = suite["name"]
                cases[name] = reg.tests_of(name)
                if name in reg.suites and not cases[name]:
                    diag.warn(where, "套件 %r 在镜像里注册了但没有任何用例" % name)
            pack["ztest_cases"] = cases
        plan["registration_source"] = reg.source or "real"


def build_app_plan(root, app_id, diag, registrations=None, selected_packs=None):
    """一次解析，产出 cpu1 / cpu2 两份计划 + 统一摘要 + CPU1 权威 case 表。

    ``registrations``（可选）是 ``{cpu: Registration}``：真实注册集合（构建期
    从 compile_commands.json 预处理得到，对核那一半来自对核构建产物）。
    给了就以它为准，逐套件/逐用例覆盖静态枚举结果，并把"声明与真实不符"
    报成 FATAL —— 权威表用于跨核结果身份，不接受任何计数偏差。
    """
    # 先把线格式版本钉在头文件上：summary.json 的 res_proto_version 与装配摘要
    # 的 proto 段都取自生成器常量，一旦与 common/itest_res_proto.h 漂移，就不
    # 允许产出任何计划（selftest 里还有一条同源断言守住这条链）。
    check_res_proto_version(diag)
    state = resolve(root, app_id, diag, selected_packs=selected_packs)
    if state is None:
        return None
    plat = state["platform"]
    packs = state["packs"]
    dual = state["dual"]
    budget_report = state["budget_report"]
    res_state = state["resources"]
    catalog = res_state["catalog"]
    plat_path = os.path.join(root, "platform.yaml")
    # 两核共编的框架代码 + 生成器/装配器本身 + 应用自身的源码/头/conf/overlay
    # （共享输入）。它们不属于任何包，但同样是“这一批固件”的编译输入：换一版
    # 框架或一行公共设施代码，就是换了一批固件。
    fw_inputs = framework_inputs()
    own_inputs = app_inputs(root)
    # resources.yaml 是 .yaml，不在 APP_INPUT_SUFFIXES 里 —— 必须显式算作共享
    # 输入，否则“改了物理资源归并关系”既不改摘要、也不触发重装配，两核可以
    # 拿着不同的资源表互认成同一批。
    res_path = catalog.get("path")
    if res_path:
        own_inputs = list(own_inputs) + [os.path.realpath(res_path)]
    shared_inputs = sorted(set(fw_inputs) | set(own_inputs))
    # 一次选择里**两核全部**的真实编译输入并集。两核拿同一份：装配摘要是
    # 跨核闸门，单侧改动也必须同时改变两侧的数。
    input_set = set(shared_inputs)
    # 每个输入属于哪个包实例（或框架/应用自身）：compile_inputs.json 用它分组，
    # 审计时一眼能看出“这个头是谁带进来的”。同一个文件被两个包 include 时保留
    # 第一个说明（文本审计用，不参与摘要）。
    input_labels = {path: "framework" for path in fw_inputs}
    for path in own_inputs:
        input_labels.setdefault(path, "app")
    if res_path:
        input_labels[os.path.realpath(res_path)] = "resources"
    for pid in sorted(packs):
        pack = packs[pid]
        input_set.update(pack["input_abs"])
        for path in pack["input_abs"]:
            input_labels.setdefault(path, "pack:" + pid)
    all_inputs = sorted(input_set)

    plans = {}
    for cid in ("cpu1", "cpu2"):
        role = plat["cores"][cid]["role"]
        mine = [p for p in packs.values() if p["core"] == role]
        mine.sort(key=lambda p: (p["selection_id"], p["id"]))
        plans[cid] = _core_plan(cid, role, mine, plat, state, dual, root,
                                budget_report)
        plans[cid]["core_digest"] = core_input_digest(
            app_id, state["selection"], packs, plat_path, role,
            root, shared_inputs, catalog)
        # 两核同一份输入清单：CMake 用它挂依赖（任一侧变化都触发重装配），
        # 生成器用它输出 compile_inputs.json（构建期拿它跟编译器 -M 对账）。
        plans[cid]["input_abs"] = all_inputs
        # 本核自己那几个包的输入（不含对核）：给审计/回归脚本定位“对核那个
        # 文件”用。摘要不用它 —— 摘要必须用两核并集。
        plans[cid]["own_input_abs"] = sorted(
            {path for pack in packs.values() if pack["core"] == role
             for path in pack["input_abs"]})
        plans[cid]["input_labels"] = input_labels

    if registrations:
        _apply_registrations(plans, registrations, diag)

    # 逐 case 的 CPU1 权威表：一条记录 = 一个用例，不是一条套件。
    # case_id 只用规范身份串算（<app>/<core>/<suite>/<test>），**不用链接顺序**，
    # 并且当场做碰撞检查：两个不同身份算出同一个数就必须失败，否则两侧会
    # 把两个用例当成一条。
    # “这一侧会不会去驱动对核的派发用例”：凡是与被派发包同一个 selection_id
    # 且自己不被派发的套件就是驱动方（i3c_controller 就是这个角色）。它只决定
    # “这一组要不要把 target 用例算进本批的期待集”，不参与 case_id。
    dispatch_sids = {p["selection_id"] for p in packs.values()
                     if any(s["dispatch"] for s in p["suites"])}

    case_table = []
    seen_ids = {}
    for cid in ("cpu1", "cpu2"):
        for pack in plans[cid]["_packs_full"]:
            for suite in pack["suites"]:
                # None = 静态枚举没看到这个套件（条件不明）；[] = 真实注册
                # 集合里它就是 0 条用例。两者不能混为一谈：前者按 "*"
                # 兜底，后者不能凭空造出一条根本不存在的用例。
                tests = pack.get("ztest_cases", {}).get(suite["name"], None)
                tokens = ["*"] if tests is None else case_token(tests)
                for token in tokens:
                    canon = "%s/%s/%s/%s" % (app_id, cid, suite["name"], token)
                    case_id = _fnv1a32(canon)
                    if case_id == 0:
                        diag.err(pack.get("where") or "包 %s" % pack["id"],
                                 "用例 %r 的 case_id 算成了 0（规范串过长？）" % canon)
                    elif case_id in seen_ids:
                        diag.err(pack.get("where") or "包 %s" % pack["id"],
                                 "case_id 碰撞 0x%08x：%r 与 %r"
                                 % (case_id, seen_ids[case_id], canon))
                    else:
                        seen_ids[case_id] = canon
                    case_table.append({
                        "suite": suite["name"],
                        "pack": pack["instance"],
                        "core": cid,
                        "class": suite["class"],
                        "dispatch": bool(suite["dispatch"]),
                        "drive": (not suite["dispatch"]) and
                                 pack["selection_id"] in dispatch_sids and
                                 cid == "cpu1",
                        "display": suite["display"],
                        "test": token,
                        "case_id": case_id,
                        "synthetic": token == "*",
                        # 本核没有真实注册（静态枚举）⇒ 这些行是候选：
                        # 次核到底有没有编入，运行期由结果流确认。
                        "candidate": (plans[cid].get("registration_source") ==
                                      "static"),
                        "canonical": canon,
                    })

    # 三级 catalog：父组（唯一可执行单元）/ 逻辑 case / 执行端（case 行）。
    # 运行期只消费这张表 —— 名字、前缀、数组位置都不参与判定。
    logical, logical_cases = build_logical_plan(app_id, plans, case_table, diag)
    # catalog 是产物，不是建议：父组预算越界、selector 撞号、用例没归入任何
    # 逻辑测试，都必须让这次装配失败 —— 否则下游会拿到一张自相矛盾的表，
    # 而错误只在“跑到一半发现少了条结果”时才暴露。
    diag.raise_if_bad()

    for cid in ("cpu1", "cpu2"):
        plan = plans[cid]
        plan["peer_expect"] = _dedup(c["suite"] for c in case_table
                                     if c["core"] != cid and c["dispatch"])
        # 本核那一半的真实登记（校验与 `--verify` 逐名比对用）。
        plan["own_cases"] = {suite: list(tests) for suite, tests in
                             sorted(_own_registration(plan).items())}
        plan.pop("_packs_full", None)

    digest = assembly_digest(app_id, state["selection"], packs, plat_path,
                             root, shared_inputs, catalog)
    for cid in ("cpu1", "cpu2"):
        # 两核拿同一个摘要（它描述的是“这一批固件”，不是某一核）。
        plans[cid]["assembly_digest"] = digest
    if len({plans[cid]["assembly_digest"] for cid in ("cpu1", "cpu2")}) != 1:
        # 结构上不可能，但两核装配摘要一旦不等就是运行期必挂，宁可在生成期报。
        diag.err("selection.json", "两核装配摘要不一致（%s）：摘要必须由两核输入"
                                   "的并集算出"
                 % {cid: "0x%08x" % plans[cid]["assembly_digest"]
                    for cid in ("cpu1", "cpu2")})

    summary = {
        "app": app_id,
        "selection_hash": state["selection_hash"],
        "assembly_digest": digest,
        "res_proto_version": RES_PROTO_VERSION,
        "inputs": {
            "count": len(all_inputs),
            "shared": len(shared_inputs),
        },
        "selection": {
            "enabled": state["selection"]["enabled"],
            "disabled": state["selection"]["disabled"],
            "logical_total": len(state["selection"]["tests"]),
        },
        "logical": {
            # 三级口径：父组（唯一可执行单元）/ 逻辑 case / 执行端（case 行）
            "groups": len(logical),
            "parents": len(logical),
            "logical_cases": sum(len(p["logical"]) for p in logical),
            "endpoints": len(logical_cases),
            "cases": len(logical_cases),
            "declared": sum(1 for p in logical for lg in p["logical"]
                            if lg["declared"]),
            "fullmatch": sum(1 for c in logical_cases if c["fullmatch"]),
            "budget_ms": sum(p["budget_ms"] for p in logical),
            "selectors": {p["selection_id"]: "0x%04x" % p["selector"]
                          for p in logical},
        },
        "dual": dual,
        "cores": {
            cid: {
                "role": plans[cid]["role"],
                "packs": [p["id"] for p in plans[cid]["packs"]],
                "selection_ids": _dedup(p["selection_id"] for p in plans[cid]["packs"]),
                "suites": sum(len(p["suites"]) for p in plans[cid]["packs"]),
                "cases": sum(1 for c in case_table if c["core"] == cid),
                "core_digest": plans[cid]["core_digest"],
                "registration": {
                    "source": plans[cid].get("registration_source", "static"),
                    "suites": len(plans[cid]["own_cases"]),
                    "cases": sum(len(v) for v in plans[cid]["own_cases"].values()),
                },
                "dispatch": plans[cid]["dispatch"],
                "features": plans[cid]["features"],
                "budget": budget_report.get("%s_ram_kb" % cid, ""),
            } for cid in ("cpu1", "cpu2")
        },
        "case_table": case_table,
        "warnings": list(diag.warnings),
        # 三件不混为一谈的事：请求了什么（selection=true）/ 迁移到哪一步（status +
        # 原因 + 解除条件）/ 真的编进了什么（按核的实例键）。没有任何“effective
        # 包集”：assembled 就是 requested 的直接结果，status 不参与裁剪。
        "packs": {
            "requested": list(state["requested"]),
            "assembled": state["assembled"],
            "migration": state["migration"],
        },
        # 包的全局库存（含关掉/blocked 的）：让 --check-all 能直接报“全目录映射了
        # 多少、其中几个还 blocked”，而不用去翻 selection.json。
        "inventory": state["inventory"],
        # 物理资源层：声明了哪些集合、本次装配里有多少条声称、其中多少交给
        # 运行期 owner（managed）、多少能解析到集合（resolved）。
        "resources": {
            "present": bool(catalog.get("present")),
            "declared": [s["id"] for s in catalog["sets"]],
            "sets": len(catalog["sets"]),
            "claims": len(res_state["rows"]),
            "managed": sum(1 for r in res_state["rows"]
                           if r["mode"] == "managed"),
            "resolved": sum(1 for r in res_state["rows"] if r["resolved"]),
        },
    }
    return {"plans": plans, "case_table": case_table, "summary": summary,
            "dual": dual, "app_id": app_id,
            "logical": logical, "logical_cases": logical_cases,
            "selection": state["selection"],
            "selection_hash": state["selection_hash"],
            "assembly_digest": digest,
            "inputs": all_inputs,
            "shared_inputs": shared_inputs,
            "resources": res_state}


def _slug(text):
    """声明 id 与生成 id 共用一个字符集：小写字母/数字/下划线，字母开头。"""
    out = []
    for ch in (text or ""):
        out.append(ch if (ch.isalnum() or ch == "_") else "_")
    slug = "".join(out).lower().strip("_")
    if not slug or not slug[0].isalpha():
        slug = "lg_" + slug
    return slug[:40]


def _parent_selector(selection_id):
    """父组的稳定数字 selector：只由 selection_id 决定，与排列顺序无关。

    为什么不用序号：新增/删除/重排一个选择项会让所有序号漂移，于是“上一次
    执行的是第 3 项”在下一次装配后指向别的测试。内容哈希是寻址式的，重排
    不变。0 保留为“无选择器”，碰撞在 build 阶段就是硬错误。
    """
    return (_fnv1a32("itest/parent/%s" % selection_id) & 0xFFFF) or 1


def build_logical_plan(app_id, plans, case_table, diag):
    """构建用户可见的三级 catalog：父组 / 逻辑 case / 执行端。

    第一级 **父组**：``selection.json`` 里的一个选择项（``selection_id``）。
        它是**唯一**可执行单元 —— ``itest run <selection_id>``。父组不按
        套件名、也不按 ``display`` 拆分，所以生成器永远不会产出 suite 短
        名称或单 case 执行入口。父组带稳定数字 selector 与完整执行预算
        （成员包 ``execution.timeout_ms`` 之和，受业务上限约束）。

    第二级 **逻辑 case**：组内可定位的测试语义单元。
        * 该包有 ``logical:`` 声明：一条声明 = 一条逻辑 case，``protocol_key``
          就是它的键（I3C 的 34 条协议项走这条，每条 2 个执行端）；
        * 没有声明：一条**真实 ZTEST 用例** = 一条逻辑 case。
        判据只有“有没有声明”这个结构事实，不看任何名字 —— QSPI / eMMC /
        TRNG / sec_iwdg / crypto 多套件因此走完全同一条路径。

    第三级 **执行端**：逻辑 case 在某个核的某个套件上的一次执行。
        运行期只有它落成 catalog 的 case 行（一核一行），端点 mask 由行的
        cpu 列聚合。``fullmatch`` 表示该执行端覆盖了所在套件的全部真实用例。

    返回 ``(parents, endpoints)``：parents 落成 ``ITEST_CATALOG_GROUPS``
    （7 参不变，语义 = 父组）与 ``ITEST_CATALOG_PARENTS``；endpoints 落成
    ``ITEST_CATALOG_CASES``（8 参不变，一行一个执行端）与
    ``ITEST_CATALOG_LOGICAL_CASES``。运行期不再算归属、不再看名字。
    """
    # 注意：pack["core"] 是**角色**（primary/secondary），catalog 的 core 列是
    # 核 id（cpu1/cpu2）：这里一次性建立 “包 -> (核 id, 实例)” 映射。
    instances = {}
    for cid in ("cpu1", "cpu2"):
        for pack in plans[cid]["_packs_full"]:
            instances[pack["instance"]] = (cid, pack)
            instances.setdefault(pack["pack_id"], (cid, pack))

    rows_by_suite = {}
    for row in case_table:
        rows_by_suite.setdefault((row["core"], row["suite"]), []).append(row)
    # fullmatch 的基准：套件在权威表里的**全部** token。必须在用例被逻辑
    # case 消费之前取，否则“先声明的部分”会让后面那条永远判为不完整。
    all_tokens = {key: frozenset(r["test"] for r in rows)
                  for key, rows in rows_by_suite.items()}

    parents = []
    by_sid = {}
    endpoints = []
    mapped = {}
    used_ids = set()

    def _lid(candidate):
        sid = _slug(candidate)
        base, n = sid, 2
        while sid in used_ids:
            sid = "%s_%d" % (base, n)
            n += 1
        used_ids.add(sid)
        return sid

    def _parent(pack, cid):
        """父组容器：一个 selection_id 一行，成员包/套件/预算按实例登记一次。"""
        sid = pack["selection_id"]
        p = by_sid.get(sid)
        if p is None:
            p = {
                "index": len(parents),
                "id": _slug(sid),
                "label": sid,
                "selection_id": sid,
                "selector": _parent_selector(sid),
                "protocol": "",
                "packs": [],
                "suites": [],
                "cores": [],
                "timeouts": [],
                "logical": [],
                "fullmatch": True,
            }
            by_sid[sid] = p
            parents.append(p)
        if pack["instance"] in p["packs"]:
            return p
        p["packs"].append(pack["instance"])
        if cid not in p["cores"]:
            p["cores"].append(cid)
        for suite in pack["suites"]:
            if suite["name"] not in p["suites"]:
                p["suites"].append(suite["name"])
        p["timeouts"].append(int(pack["execution"]["timeout_ms"]))
        peer = pack.get("peer") or {}
        if peer.get("protocol"):
            p["protocol"] = peer["protocol"]
        return p

    def _add_logical(parent, pack, lid, label, category, protocol, pkey,
                     eps, declared):
        """把一条逻辑 case 挂到父组上；它的每个端点落成一行执行端。"""
        keep = []
        for ep in eps:
            if not ep["cases"] and ep["kind"] == "case":
                # 空端点（服务/跨 boot 不看 ztest；或用例已被前面的逻辑测试
                # 消费完）不落进表：一个 0 用例的执行端在运行期永远是
                # MISSING，只会把声明错误伪装成“测试失败”。
                continue
            keep.append(ep)
        if not keep:
            return None
        lid = _lid(lid)
        idx = len(parent["logical"])
        ep_meta = []
        full_all = True
        for ep in keep:
            covered = frozenset(r["test"] for r in ep["cases"])
            full = bool(covered) and \
                covered == all_tokens.get((ep["core"], ep["suite"]),
                                          frozenset())
            ep_pos = len(ep_meta)
            ep_meta.append({
                "index": ep_pos,
                "role": ep["role"],
                "core": ep["core"],
                "pack": ep["pack"],
                "suite": ep["suite"],
                "tests": list(ep["tests"]),
                "required": ep["required"],
                "kind": ep["kind"],
                "case_count": len(ep["cases"]),
                "fullmatch": full,
            })
            for row in ep["cases"]:
                if row["case_id"] in mapped:
                    diag.err(pack.get("where") or "包 %s" % pack["pack_id"],
                             "用例 %s/%s 被两个逻辑测试同时声明（%r 与 %r）"
                             % (row["core"], row["suite"],
                                mapped[row["case_id"]], lid))
                    continue
                mapped[row["case_id"]] = lid
                endpoints.append({
                    "case_id": row["case_id"],
                    "parent": parent["index"],
                    "logical": idx,
                    "endpoint": ep_pos,
                    "suite": row["suite"],
                    "test": row["test"],
                    "core": row["core"],
                    "key": pkey or "",
                    "fullmatch": full,
                })
            if not full:
                full_all = False
        parent["logical"].append({
            "index": idx,
            "id": lid,
            "logical_id": _fnv1a32("%s/logical/%s" % (app_id, lid)),
            "key": pkey or "",
            "label": label,
            "category": category or "single",
            "protocol": protocol or "",
            "declared": declared,
            "fullmatch": full_all,
            "endpoints": ep_meta,
            "cases": sum(m["case_count"] for m in ep_meta),
        })
        if not full_all:
            parent["fullmatch"] = False
        return idx

    def _resolve(decl_pack, ep):
        where = decl_pack.get("where") or ("包 %s" % decl_pack["pack_id"])
        found = instances.get(ep["pack"] or decl_pack["instance"])
        if found is None:
            diag.err(where, "逻辑测试 %r 的端点引用了未知包 %r"
                     % (ep.get("role"), ep["pack"]))
            return None
        icid, inst = found
        if ep["kind"] != "case":
            # 固件运行时只保留 group / case / endpoint mask 三级：service、
            # multi_role、boot_state 这类语义由包内部消化（用一个普通 ztest
            # 用例把状态机跑完）。生成期可以接受声明并做结构校验，但不把它
            # 变成运行时的第三种端点。
            diag.warn(where, "端点 %s/%s 的 kind=%r 不进入运行时分类："
                             "service / boot 语义必须由包内用例自行表达"
                      % (inst["instance"], ep["suite"], ep["kind"]))
        if ep["suite"] not in {s["name"] for s in inst["suites"]}:
            diag.err(where, "逻辑测试端点 %s/%s 不在包 %r 的套件声明里"
                     % (inst["instance"], ep["suite"], inst["instance"]))
            return None
        rows = list(rows_by_suite.get((icid, ep["suite"]), []))
        if ep["tests"] != ["*"]:
            rows = [r for r in rows if r["test"] in ep["tests"]]
        if ep["kind"] == "case" and not rows:
            diag.err(where, "逻辑测试端点 %s/%s 在权威 case 表里没有对应用例"
                     % (inst["instance"], ep["suite"]))
        return {"role": ep["role"], "core": icid,
                "pack": inst["instance"], "suite": ep["suite"],
                "tests": list(ep["tests"]), "required": ep["required"],
                "kind": ep["kind"], "cases": rows}

    # 1) 显式声明（顺序 = 声明顺序，稳定）：一条声明 = 一条逻辑 case，
    #    protocol_key 就是组内 case 的键（I3C 的 34 条协议项走这条）。
    for cid in ("cpu1", "cpu2"):
        for pack in plans[cid]["_packs_full"]:
            parent = _parent(pack, cid)
            for decl in pack.get("logical") or []:
                eps = []
                for ep in decl["endpoints"]:
                    resolved = _resolve(pack, ep)
                    if resolved is not None:
                        eps.append(resolved)
                if len(eps) != len(decl["endpoints"]):
                    continue
                _add_logical(parent, pack, decl["id"], decl["label"],
                             decl["category"], decl["protocol"],
                             decl["protocol_key"], eps, True)

    # 2) 其余真实 ZTEST 用例：一条用例 = 一条逻辑 case = 一个执行端。
    #    这里没有 display / 套件名分支：多套件包与单套件包走同一条路径，
    #    所以“按套件折叠成短名 group”这种入口在产物里根本不会出现。
    for cid in ("cpu1", "cpu2"):
        for pack in plans[cid]["_packs_full"]:
            parent = _parent(pack, cid)
            for suite in pack["suites"]:
                rows = [r for r in rows_by_suite.get((cid, suite["name"]), [])
                        if r["case_id"] not in mapped]
                for row in rows:
                    token = row["test"]
                    # 单用例套件在权威表里归一化成 "*"：此时名字就是套件名。
                    if token == "*":
                        label, lid = suite["name"], suite["name"]
                    else:
                        label = "%s/%s" % (suite["name"], token)
                        lid = "%s_%s" % (suite["name"], token)
                    ep = {"role": "local", "core": cid,
                          "pack": pack["instance"], "suite": suite["name"],
                          "tests": ["*"], "required": True, "kind": "case",
                          "cases": [row]}
                    # key = 逻辑 case 在组内的定位键（与 LOGICAL_CASES 表同值）：
                    # 单用例套件是套件名，否则是 套件/用例。
                    _add_logical(parent, pack, lid, label, "single",
                                 "", label, [ep], False)

    # 3) 父组级契约：完整执行预算（成员包预算之和）、稳定 selector，以及
    #    “父组必须真的可执行”。越界是声明错误，不是运行期可调项。
    by_selector = {}
    for p in parents:
        p["budget_ms"] = sum(p["timeouts"])
        p["budget_max_ms"] = max(p["timeouts"]) if p["timeouts"] else 0
        if p["budget_ms"] > PARENT_BUDGET_MS_MAX:
            diag.err("selection.json",
                     "父组 %r 的执行预算合计 %d ms 超过业务上限 %d ms"
                     "（成员包：%s）"
                     % (p["selection_id"], p["budget_ms"],
                        PARENT_BUDGET_MS_MAX, ", ".join(p["packs"])))
        other = by_selector.get(p["selector"])
        if other is not None:
            diag.err("selection.json",
                     "父组 %r 与 %r 的稳定 selector 都是 0x%04x：数字选择器"
                     "必须一一对应" % (p["selection_id"], other, p["selector"]))
        by_selector[p["selector"]] = p["selection_id"]

    # 4) 没有执行端行的父组不进表：它无法被执行，也无法被判定，留着只会
    #    变成一条永远 NOT RUN 的假测试。
    live = {c["parent"] for c in endpoints}
    remap = {}
    kept = []
    for p in parents:
        if p["index"] not in live:
            continue
        remap[p["index"]] = len(kept)
        kept.append(p)
    for p in kept:
        p["index"] = remap[p["index"]]
    for c in endpoints:
        c["parent"] = remap[c["parent"]]
    parents = kept

    # 5) 权威表里的每一条都必须恰好属于一个逻辑测试：漏掉一条就是漏掉
    #    一个用户可见的结果，多算一条就是重复计数。
    for row in case_table:
        if row["case_id"] not in mapped:
            diag.err("包 %s" % row["pack"],
                     "用例 %s/%s/%s 没有归入任何一个逻辑测试"
                     % (row["core"], row["suite"], row["test"]))
    return parents, endpoints


def _core_plan(cid, role, mine, plat, state, dual, root, budget_report):
    plan = {
        "cpu": cid,
        "role": role,
        "app": state["app"],
        "image_id": "%s/%s" % (state["app"], cid),
        "selection_hash": state["selection_hash"],
        "confs": [], "overlays": [], "srcs": [], "incs": [], "defs": [],
        "features": [],
        "registration_source": "static",
        "classes": {k: [] for k in SUITE_CLASSES},
        "fold": [], "pack_commands": [], "dispatch": [], "dispatch_group": "",
        "packs": [], "pair": None,
        "budget": plat["cores"][cid]["reserve"],
        "limits": plat["cores"][cid]["limit"],
        "budget_report": {k: v for k, v in budget_report.items()
                          if k.startswith(cid + "_")},
    }
    my_pair = [p for p in mine if p["peer"] and p["peer"]["role"] == role]
    if my_pair:
        p = my_pair[0]
        plan["pair"] = {"id": p["selection_id"], "protocol": p["peer"]["protocol"],
                        "version": p["peer"]["version"], "role": p["peer"]["role"]}
    # 本核没有自己的 peer 包时 pair 留空（按"未绑定"上报），绝不拿对核身份冒充自己。

    for pack in mine:
        plan["confs"].extend(pack["conf_abs"])
        plan["overlays"].extend(pack["overlay_abs"])
        plan["srcs"].extend(pack["src_abs"])
        plan["incs"].extend(pack["inc_abs"])
        plan["defs"].extend(pack["defines"])
        plan["features"].extend(pack["features"])
        suite_names = []
        for suite in pack["suites"]:
            plan["classes"][suite["class"]].append(suite["name"])
            suite_names.append(suite["name"])
            if suite["dispatch"]:
                plan["dispatch"].append(suite["name"])
                if not plan["dispatch_group"]:
                    plan["dispatch_group"] = pack["name"]
            if suite["display"] == "suite":
                # 仅供 manifest.json 的展示提示，不参与 catalog 分组。
                plan["fold"].append((pack["name"], suite["name"]))
        # 第三列是该包声明的执行预算（suite.yaml 的 execution.timeout_ms）：
        # 父组 run（`itest run <selection_id>`）与批量都按套件所属包的预算
        # 武装 deadline，于是“包允许跑多久”在生成期就定死，运行期不再猜。
        plan["pack_commands"].append((pack["command"],
                                      ",".join(suite_names),
                                      int(pack["execution"]["timeout_ms"])))
        plan["packs"].append({
            # id = 实例键（<包>/<角色>），单核包就是包目录名：ITEST_GEN_PACK_IDS、
            # manifest.json、摘要行都靠它区分两核实例；pack_id 保留目录名便于对账。
            "id": pack["instance"],
            "pack_id": pack["id"],
            "selection_id": pack["selection_id"],
            "name": pack["name"], "command": pack["command"],
            "description": pack["description"], "core": pack["core"],
            "class": pack["execution"]["class"],
            "status": pack["status"],
            # 迁移状态是**诊断元数据**：本核真把这个包编进去了，才更需要把“它还没
            # 适配完”的理由与解除条件写在编译表里（manifest 直接取这两个字段）。
            "blocked_reason": pack["blocked_reason"],
            "unblock_conditions": list(pack.get("unblock_conditions") or []),
            "reset": pack["execution"]["reset"],
            "reset_after": pack["execution"]["reset_after"],
            "capabilities": pack["capabilities"],
            "features": pack["features"],
            "dependencies": pack["dependencies"],
            "blocked_cores": [b for b in pack.get("blocked_cores") or []],
            "resources": pack["resources"],
            "budget": pack["budget"],
            "sources": [os.path.relpath(p, root) for p in pack["src_abs"]],
            "suites": pack["suites"],
            "adaptations": pack["adaptations"],
        })

    # 本核的资源视图：
    #   resource_sets —— 描述在本核 DTS 上的物理集合（容器节点的镜像）；
    #   resources     —— 本核包对资源的逐条声称（已按 canonical 集合归并）。
    # 两者都是**只读事实**，不含任何运行期仲裁状态（owner 字段只是标注
    # “这份资源的所有权在包自己手里还是在运行期 owner 手里”）。
    res_state = state.get("resources") or {}
    plan["resource_sets"] = [s for s in
                             (res_state.get("catalog") or {}).get("sets") or []
                             if cid in s["cores"]]
    plan["resources"] = [r for r in res_state.get("rows") or []
                         if r["core"] == cid]

    plan["defs"] = _dedup(plan["defs"])
    plan["incs"] = _dedup(plan["incs"])
    for key in ("srcs", "confs", "overlays", "features"):
        plan[key] = _dedup(plan[key])
    for key in plan["classes"]:
        plan["classes"][key] = _dedup(plan["classes"][key])

    plan["peer_pair"] = None
    if dual is not None:
        mine_role = "primary" if role == "primary" else "secondary"
        mine_keys = [p["instance"] for p in mine]
        if dual["primary_pack"] in mine_keys or dual["secondary_pack"] in mine_keys:
            plan["peer_pair"] = {"id": dual["selection_id"],
                                 "protocol": dual["protocol"],
                                 "version": dual["version"],
                                 "role": "secondary" if mine_role == "primary"
                                         else "primary"}
    plan["_packs_full"] = mine
    return plan
