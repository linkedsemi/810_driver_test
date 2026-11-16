# SPDX-License-Identifier: Apache-2.0
"""itest_pkg.cli —— 构建期入口 / 提交前校验 / 生成器自测。

    # configure 阶段：解析整个应用的选择，落盘两核计划（不含权威表）
    python3 cli.py --root <app> --app driver_test --cpu cpu1 --out <gen>

    # 构建期（compile_commands.json 已生成）：用**真实编译条件**重算权威表
    python3 cli.py --root <app> --app driver_test --cpu cpu1 --out <gen> \
        --tables --compile-db <build>/compile_commands.json \
        [--peer-registration <共享目录>/cpu2.json] \
        [--registration-out <共享目录>/cpu1.json]

    # 链接后强校验：生成表逐名 vs 最终 ELF
    python3 cli.py --verify --app driver_test --cpu cpu1 --out <gen> \
        --elf <build>/zephyr/zephyr.elf [--nm <toolchain-nm>]

    # 只校验，不落盘（两核一起校验）
    python3 cli.py --root <app> --check
    python3 cli.py --root <app> --check-all -v      # 同上，带预算明细

    # 生成器自测（不需要 Zephyr、不需要板子）
    python3 cli.py --selftest

退出码：0 = 通过；1 = 校验失败；2 = 用法错误。
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import sys
import tempfile

if __package__ in (None, ""):                      # 允许 python3 cli.py 直接跑
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from itest_pkg import generate, model, registration, selftest   # noqa: E402
else:
    from . import generate, model, registration, selftest           # noqa: F401

def _app_root_ok(root, need_selection=True):
    names = ["platform.yaml"]
    if need_selection:
        names.insert(0, "selection.json")
    for name in names:
        if not os.path.exists(os.path.join(root, name)):
            sys.stderr.write("itest_pkg: %s 下缺少 %s —— --root 指向该测试应用目录"
                             "（不是 apps/ 也不是测试包目录）\n" % (root, name))
            return False
    if not model.scan_pack_dirs(root):
        sys.stderr.write("itest_pkg: %s 下没有任何测试包目录（期望 "
                         "cpu1|cpu2/src/test_<id>/suite.yaml\n" % root)
        return False
    return True


# packs.cmake 的 set() 形态：--check-all 这类人工调用从它取清单，与构建同源。
_CMAKE_SET_RE = re.compile(r"set\(\s*([A-Za-z0-9_]+)\s+([^)]*)\)", re.S)
_CMAKE_VAR_RE = re.compile(r"\$\{([A-Za-z0-9_]+)\}")


def _expand_cmake_list(tokens, variables, depth=0):
    out = []
    for token in tokens:
        match = _CMAKE_VAR_RE.fullmatch(token)
        if match and depth < 8:
            out.extend(_expand_cmake_list(variables.get(match.group(1), []),
                                          variables, depth + 1))
        else:
            out.append(token)
    return out


def _packs_from_cmake(root, app_id):
    """从 <app>/packs.cmake 读两核并集包列表（只认 set(<APP>_PACKS ...)）。

    构建期由 CMake 直接传 --packs；这条解析只服务 ``--check-all`` 这类人工
    调用：它必须与构建读同一份清单，否则“本地校验通过、构建装错包”会重现。
    只支持 set() 拼接形态（当前清单就是）；更复杂的 CMake 逻辑请显式 --packs。

    双核测试单列一栏（``<APP>_PACKS_dual``）：那一栏写的是 selection_id，不是
    包 id（CMake 侧按 suite.yaml 的 selection_id 把两半展开到各核）。这里原样
    带回去交给 model 整组展开 —— 不在文本层猜包目录，只靠一个规则：一个
    selection_id 下的包全有或全无。
    """
    path = os.path.join(root, "packs.cmake")
    if not os.path.isfile(path):
        return None
    with open(path, "r", encoding="utf-8") as fh:
        text = fh.read()
    text = "\n".join(line.split("#", 1)[0] for line in text.splitlines())
    variables = {}
    for name, body in _CMAKE_SET_RE.findall(text):
        variables[name] = [tok for tok in body.split() if tok]
    want = (app_id or "").upper().replace("-", "_") + "_PACKS"
    if want not in variables:
        # 不再“退回到第一个 *_PACKS”：那样会把 _dual 栏静默丢掉（实测：
        # 应用目录改名后 _VAR_TRIM_PACKS 不存在，退回 DRIVER_TEST_PACKS
        # 的并集文本，而 _dual 是按 want+"_dual" 取的，于是 i2c/i3c/mbox
        # 两半全丢）。变量前缀是硬约定，缺失就明确失败。
        sys.stderr.write(
            "itest_pkg ERROR %s/packs.cmake 里没有 set(%s ...)：变量前缀必须"
            "与应用目录名一致（<APP 大写+下划线>_PACKS）；不会退回其它 "
            "*_PACKS（那会静默丢双核栏）\n" % (root, want))
        return None
    ids = _expand_cmake_list(variables[want], variables)
    ids = list(ids) + list(variables.get(want + "_dual", []))
    seen = set()
    return [tok for tok in ids if not (tok in seen or seen.add(tok))]


def _fail(lines):
    for line in lines:
        sys.stderr.write(line + "\n")
    return 1


def _suite_meta(plan, cpu):
    """套件属性（class/dispatch/drive/display）—— 对核渲染权威表要用。"""
    dispatch_sids = {p["selection_id"] for p in plan["packs"]
                     if any(s["dispatch"] for s in p["suites"])}
    meta = {}
    for pack in plan["packs"]:
        for suite in pack["suites"]:
            meta[suite["name"]] = {
                "class": suite["class"],
                "dispatch": bool(suite["dispatch"]),
                "display": suite["display"],
                "pack": pack["id"],
                "drive": (not suite["dispatch"]) and
                         pack["selection_id"] in dispatch_sids and cpu == "cpu1",
            }
    return meta


def _write_registration_doc(plan, cpu, reg, path):
    # 注意：plan 是**应用级**计划（键是 app_id / plans），而 role / core_digest /
    # assembly_digest 都在本核的 core plan 里。
    core = plan["plans"][cpu]
    doc = reg.to_doc(app=plan["app_id"], cpu=cpu,
                     role=core["role"],
                     core_digest=core["core_digest"],
                     assembly_digest=core["assembly_digest"],
                     selection_hash=core["selection_hash"],
                     meta=_suite_meta(core, cpu))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    generate.write_if_changed(path, json.dumps(doc, indent=2, ensure_ascii=False) + "\n")
    return doc


def _run(root, app_id, cpu, out, check_only, verbose, selected_packs=None):
    diag = model.Diagnostics()
    try:
        plan = model.build_app_plan(root, app_id, diag,
                                    selected_packs=selected_packs)
    except model.ValidationError as exc:
        # 校验失败是“声明写错了”，不是程序崩溃：逐条打错误，不打 traceback。
        # CMake 侧靠 rc!=0 拦下，并把这段文本原样带进 FATAL_ERROR。
        for err in exc.errors:
            sys.stderr.write("itest_pkg ERROR %s\n" % err)
        for warn in exc.warnings:
            sys.stderr.write("itest_pkg WARN  %s\n" % warn)
        sys.stderr.write("itest_pkg: %s 的 selection 校验失败（单独复查："
                         "python3 cli.py --root %s --check-all -v）\n"
                         % (app_id, root))
        return 1, None
    if plan is None:
        for warn in diag.warnings:
            sys.stderr.write("itest_pkg WARN  %s\n" % warn)
        sys.stderr.write("itest_pkg: %s 的 selection 校验失败\n" % app_id)
        return 1, None

    for plan_cpu in ("cpu1", "cpu2"):
        sys.stdout.write(generate.core_summary_line(plan["plans"][plan_cpu]) + "\n")
    for warn in plan["summary"]["warnings"]:
        sys.stderr.write("itest_pkg WARN  %s\n" % warn)

    if verbose:
        for cpu_id in ("cpu1", "cpu2"):
            for key, value in sorted(plan["plans"][cpu_id]["budget_report"].items()):
                sys.stdout.write("  budget %-12s %s\n" % (key, value))

    if check_only:
        for line in generate.summary_lines(plan["summary"]):
            sys.stdout.write(line + "\n")
        # 两层校验的说法要写出来，否则“关掉的包没报错”看起来像漏查。
        sys.stdout.write("  注：basic 层（YAML/字段/路径/扩展名/文件存在/包边界/"
                         "selection_id 映射/迁移状态三件套）对每一个登记包成立；"
                         "semantic 层（ZTEST_SUITE 交叉校验、套件与用例枚举）只对"
                         "装配清单里 true 的项做（不论 status）。\n"
                         "  注：status: blocked 只是迁移状态与诊断元数据：它不阻止"
                         "装配，原因与解除条件进 summary/manifest 与构建告警；"
                         "execution.class: blocked 才是“源码编入但 runner 不启动”。\n")
        # 静态枚举只看得懂源码里的 #define：真正的判据是最终 Kconfig，
        # 只有在构建期（--tables）才被核实。这里明说，免得把 --check 当成证据。
        sys.stdout.write("  注：条件是 Kconfig/宏的真实结果，"
                         "由构建期 --tables（预处理）与 --verify（ELF）强制核对；"
                         "--check 只做声明一致性。\n")
        return 0, plan

    if cpu not in plan["plans"]:
        sys.stderr.write("itest_pkg: 未知的核 %r\n" % cpu)
        return 2, plan
    # configure 阶段不写权威表：它们必须由构建期规则用真实编译条件生成。
    artifacts = generate.emit(plan, out, tables=False)
    if verbose:
        for cpu_id, items in sorted(artifacts.items()):
            for key in sorted(items):
                sys.stdout.write("  %-9s %-12s %s\n" % (cpu_id, key, items[key]))
    return 0, plan


def _sha256(path):
    try:
        with open(path, "rb") as fh:
            return hashlib.sha256(fh.read()).hexdigest()
    except OSError:
        return "-"


def _app_units(compile_db, roots):
    """compile_commands.json 里落在源码作用域内的**全部**编译单元。

    对账不能只看测试包源码：应用自己的启动链 / port / glue 也是真实编译单元，
    它们读了清单外的工程内文件，同样是“改了不触发重装配”的静默洞。这里只按
    作用域筛，不按文件名或包名挑——挑了就等于把没挑中的那些豁免掉。
    """
    try:
        with open(compile_db, "r", encoding="utf-8") as fh:
            entries = json.load(fh)
    except (OSError, ValueError):
        return []
    units = set()
    for entry in entries:
        path = entry.get("file") or ""
        if not path:
            continue
        if not os.path.isabs(path):        # v1 允许相对 directory 的写法
            path = os.path.join(entry.get("directory") or "", path)
        real = os.path.realpath(path)
        if os.path.isfile(real) and model.path_in_roots(real, roots):
            units.add(real)
    return sorted(units)


def _generated_entry(item, out_roots, build_trees, cpu, stamp):
    """把一个**派生**依赖落成登记项 ``{scope, path, sha256}``；不适用返回 None。

    两种结构化作用域的处置一致（登记、不进摘要），只是路径口径不同：

      * ``out``（本次 ``--out`` 生成产物根）：path 规范化（见
        ``model.generated_scope_path``）—— out 可以落在应用树外的独立构建目录
        里，两核的 out 绝对路径必然不同，绝对路径一旦进证据就无法跨核比较；
      * ``app-build-tree``（应用目录内的构建树）：path 就是真实路径—— 它本来
        就是这个应用的构建目录，不跨核，也不需要换口径。

    ``stamp`` 是内容戳函数（按真实路径记忆）：同一张生成头会被几十个编译单元
    的 ``-M`` 重复列出，重复读文件没有意义。
    两者都不是就是外部文件（Zephyr / 工具链 / SDK）：不登记，也不算漏项。
    """
    for root in out_roots:
        norm = model.generated_scope_path(item, root, cpu)
        if norm is not None:
            return {"scope": model.GENERATED_SCOPE_OUT, "path": norm,
                    "sha256": stamp(item)}
    if model.path_in_roots(item, build_trees):
        return {"scope": model.GENERATED_SCOPE_BUILD_TREE, "path": item,
                "sha256": stamp(item)}
    return None


def _reconcile_inputs(root, plan_cpu, srcs, compile_db, out_root=None):
    """拿编译器真实依赖（``-M``）对账配置期算出的规范输入清单。

    作用域分四层，每一层的处置都是**规则**，不是豁免：

    1. **源码作用域**（应用树 + 框架目录，按真实目录算）：编译器读到但清单里
       没有的文件 = 改了不触发重装配的静默洞，直接 FATAL。投影里 cpu1/cpu2/
       packs 是指回源码树的软链，编译器 ``-M`` 报的是真实源码路径；若只拿
       ``realpath(root)`` 当作用域，这些文件全部“看不见”，守卫会静默放过。
    2. **应用内构建树**（``CMakeCache.txt`` 标记，见 ``model.is_build_tree``）：
       里面的文件是**派生物**——源码作用域和生成器（生成器自身已在
       ``FRAMEWORK_EXTRA_INPUTS`` 里，是摘要输入）的确定函数。它们不能进
       ``files``/摘要：摘要一旦依赖构建产物，两核（构建目录不同）就必然配
       不上。但它们必须被**登记**到 ``generated``（含 sha256）作为“这一批
       派生输入”的机读证据，而不是当作没看见。
    3. **显式输出根**（命令行 ``--out``，见 ``model.generated_scope_roots``）：
       构建目录可以完全落在应用树之外（``build/verifyNNN/cpu2/itest_gen`` 就是
       实测现场），那里面的 ``itest_catalog.h`` / ``itest_pair_identity.h`` 是
       编译器真实读到的权威生成件。它们同样只登记、不进摘要，并且路径必须
       **规范化**（``<cpu>/<相对 out 的相对路径>``）：绝对路径会让证据取决于
       构建目录，两核（输出根不同）就无法等价比较。
    4. 以上作用域外（Zephyr / 工具链 / SDK 头）：不属于本项目的装配输入，拿
       它们进摘要只会让摘要随 SDK 版本漂。

    返回 ``(deps_report, problem_lines)``，``problem_lines`` 非空即失败。
    """
    canonical = {os.path.realpath(p) for p in (plan_cpu.get("input_abs") or [])}
    roots = model.app_scope_roots(root) + [
        os.path.realpath(model.ITEST_SHARED_ROOT)]
    build_trees = model.app_build_trees(root)
    out_roots = model.generated_scope_roots(out_root)
    # 规范路径必须能**区分本核产物**：拿不到核身份就不能靠猜（猜成 cpu1 会把
    # cpu2 的登记项错标成另一核，证据当场失真），所以直接报错。
    cpu = plan_cpu.get("cpu")
    if not cpu:
        return ({"status": "failed", "generated": [], "unlisted": []},
                ["itest_pkg ERROR 计划里缺少核身份（plan['cpu']）：派生物登记的"
                 "规范路径必须能区分本核产物，不能靠猜"])

    def in_source_scope(path):
        # 构建树经常是作用域目录的**子目录**（如 <app>/cpu2/build）：只按目录前缀
        # 判断会把它当成源码作用域，派生物就被报成“清单漏项”（或者反过来，
        # 把真正的源码漏项当成派生物豁免掉）。所以先按构建树排除。
        if model.path_in_roots(path, build_trees):
            return False
        return model.path_in_roots(path, roots)

    # 对账源集合 = 作用域内全部编译单元（含应用自身启动链/port/glue）+ 声明源码。
    # 只看 srcs 会让应用自己的那批编译单元完全绕过闸门。构建树里的生成单元也进
    # 来：它们的**源码作用域**依赖同样必须被覆盖，构建树内那一部分走登记。
    units = _app_units(compile_db, roots)
    targets = sorted(set(units) | {os.path.realpath(p) for p in srcs})
    if not targets:
        # 本核确实没有任何参与编译的源文件（最小服务镜像）：不是漏项。
        return {"status": "skipped", "reason": "本核没有参与编译的源文件"}, []

    deps, missing, errors = registration.deps_from_compile_db(compile_db, targets)
    lines = ["itest_pkg ERROR %s" % err for err in errors]
    for path in missing:
        lines.append("itest_pkg ERROR 源码没有编译条目：%s" % path)
    seen = set()
    generated = {}
    stamps = {}

    def stamp(path):
        real = os.path.realpath(path)
        if real not in stamps:
            stamps[real] = _sha256(real)
        return stamps[real]

    for files in deps.values():
        for item in files:
            if in_source_scope(item):
                seen.add(item)
                continue
            # 派生物：按结构化作用域登记（out 走规范路径，应用内构建树走真实
            # 路径），都以规范路径为键去重；外部 SDK 两种都不是，不登记。
            entry = _generated_entry(item, out_roots, build_trees, cpu, stamp)
            if entry is not None:
                generated[entry["path"]] = entry
    unlisted = sorted(seen - canonical)
    if not lines and deps and not seen and not generated:
        # 作用域算错时 seen 会变成空集，漏项检查就退化成空转（过去的静默 PASS）。
        # 真有源文件参与编译，它们本身必定落在应用/框架目录、`--out` 输出根
        # 或应用内构建树里。
        lines.append(
            "itest_pkg ERROR 对账作用域为空：编译器读了 %d 个源文件，却没有一个"
            "落在应用/框架目录、`--out` 输出根或应用内构建树里（--root %s）："
            "作用域算错会把漏项静默放过" % (len(deps), root))
    report = {
        "status": "ok",
        "sources": len(deps),
        "units": len(units),
        "dependencies": sum(len(v) for v in deps.values()),
        "in_scope": len(seen),
        # 派生依赖（path + sha256）：``out`` 作用域用规范化路径（<cpu>/<相对
        # --out 的路径>），应用内构建树用真实路径。均不入摘要：它们是源码作用
        # 域与生成器的确定函数，入摘要会让摘要取决于用哪个构建目录。
        "generated": [generated[p] for p in sorted(generated)],
        "unlisted": unlisted,
    }
    if lines:
        return report, lines
    if unlisted:
        lines.append(
            "itest_pkg ERROR 装配输入清单漏了编译器实际读到的文件（改它们不会触发"
            "重装配，两核摘要也不会变）：")
        lines.extend("    %s" % path for path in unlisted)
        lines.append(
            "  清单由 model.build_app_plan 的输入集合生成：包内源/头 + 自动发现的"
            "包头 + 被 include 的工程内头 + 框架 core/common/port + 应用自身"
            "源码/conf/overlay。漏项意味着某个 include 搜索目录不在那个集合里，"
            "补上源头，不要往测试包里抄一份手写清单。")
        report["status"] = "failed"
    return report, lines


class _ArtifactTxn(object):
    """构建期产物目录的事务（快照 → 提交 / 回滚）。

    为什么需要它：--tables 必须“先生成权威 catalog，再拿它做依赖对账”，
    而对账失败后正式路径上就多了一份本次的半成品。ninja 只认“产物存在且
    比依赖新”，一份半成品足以让下一次构建直接跳过这条规则 —— 静默地拿旧
    产物当本次结果。

    语义：
      * 进入时把目标目录整体复制到系统临时目录（``copy2`` 保 mtime，回滚后
        “内容不变就不写”的增量语义不被破坏）；
      * ``commit()`` 之前无论是返回还是抛异常，都把正式目录整体换回快照；
      * 干净构建（原本没有产物）回滚后就是“什么都没有”，增量构建就是
        “上一次完整一致的那一套”。

    产物目录是生成器独占的（banner 已声明“勿手改”），所以回滚按**目录**整体
    换回，不需要按文件名挑拣 —— 新增产物也不会漏在回滚之外。
    """

    def __init__(self, roots):
        self._roots = [os.path.abspath(path) for path in roots]
        self._work = None
        self._saved = {}
        self._committed = False

    def __enter__(self):
        self._work = tempfile.mkdtemp(prefix="itest-tables-txn-")
        for index, path in enumerate(self._roots):
            if not os.path.exists(path):
                continue
            saved = os.path.join(self._work, "%02d" % index)
            shutil.copytree(path, saved, symlinks=True,
                            copy_function=shutil.copy2)
            self._saved[path] = saved
        return self

    def commit(self):
        self._committed = True

    def __exit__(self, exc_type, exc, tb):
        try:
            if not self._committed:
                # 反序回滚：一核目录可能嵌套在应用目录里，先拆内层再拆外层。
                for path in reversed(self._roots):
                    self._drop(path)
                    saved = self._saved.get(path)
                    if saved:
                        os.makedirs(os.path.dirname(path), exist_ok=True)
                        shutil.move(saved, path)
        finally:
            shutil.rmtree(self._work, ignore_errors=True)
        return False                     # 异常照旧向上抛，不吞

    @staticmethod
    def _drop(path):
        if os.path.isdir(path):
            shutil.rmtree(path, ignore_errors=True)
        elif os.path.lexists(path):
            try:
                os.remove(path)
            except OSError:
                pass


_CASE_ROW_RE = re.compile(
    r'X\(0x([0-9a-fA-F]+)u,\s*\d+u,\s*([12])u,\s*"[^"]*",\s*"[^"]*",\s*'
    r'"[^"]*",\s*0x([0-9a-fA-F]+)u')


def _check_candidate_flags(catalog, cpu, primary, peer_cpu, peer_used):
    """候选标志必须与“这一核用没用真实登记”一致。

    这是回归闸：`generate.py` 曾经把候选位取自逻辑端点（不带 registration
    来源）而不是 case 行，于是 0x10 一条都没落进 catalog，运行期的对核清单
    裁剪静默失效——构建与 --verify 只看名字，发现不了。
    """
    with open(catalog, "r", encoding="utf-8") as fh:
        text = fh.read()
    counts = {1: [0, 0], 2: [0, 0]}  # core -> [rows, candidate rows]
    for m in _CASE_ROW_RE.finditer(text):
        core = int(m.group(2))
        flags = int(m.group(3), 16)
        counts[core][0] += 1
        if flags & 0x10:
            counts[core][1] += 1
    own = 1 if cpu == "cpu1" else 2
    problems = []
    if counts[own][1]:
        problems.append("本核 case 行带了候选标志 0x10（%d 条）：本核行来自真实"
                        "编译，不可能是候选" % counts[own][1])
    if primary:
        peer = 2 if peer_cpu == "cpu2" else 1
        rows, cand = counts[peer]
        if not peer_used and rows and cand != rows:
            problems.append("对核 %s 是静态枚举，但 %d 条行里只有 %d 条带候选标志"
                            " 0x10（必须全部带）" % (peer_cpu, rows, cand))
        elif peer_used and cand:
            problems.append("对核 %s 用的是真实登记，却有 %d 条行带候选标志 0x10"
                            "（不应有）" % (peer_cpu, cand))
    return problems


def _run_tables(root, app_id, cpu, out, compile_db, peer_registration,
                registration_out, verbose, selected_packs=None,
                peer_static=False):
    """构建期：用 compile_commands.json 里的真实编译命令重算权威表。

    阶段顺序（顺序本身是语义）：
      1. 生成并原子落盘权威 catalog / table.json / 摘要 / 身份表 / plan；
      2. 拿**刚落盘的那份 catalog** 做依赖对账（``-M``，按全部作用域编译单元）；
      3. 写本核真实登记与对账证据；
      4. 提交事务，再发布对核共享登记。

    1 必须在 2 之前：``core/itest_logic.h`` 通过 ITEST_CATALOG_FILE include 权威
    catalog，干净构建里它还不存在时，任何包含 itest_logic.h 的编译单元都会在
    ``-M`` 处报缺头 —— 那不是装配结论，只是阶段的先后搞错了。
    """
    # 先做一次"只看结构"的解析：要拿到本核真正参与编译的源文件清单。
    base = model.build_app_plan(root, app_id, model.Diagnostics(),
                                selected_packs=selected_packs)
    if base is None:
        return _fail(["itest_pkg: %s 的 selection 校验失败（无法生成真实注册表）" % app_id])
    srcs = base["plans"][cpu]["srcs"]
    if srcs:
        reg, missing, errors = registration.from_compile_db(compile_db, srcs)
    else:
        # 本核没有测试包（最小服务镜像）：真实登记就是**空集** —— 这不是错误。
        # 但必须照样落一份 registration.json，让主核拿到“对核 0 套件 / 0 用例”
        # 这个事实，而不是“对核登记缺失”而导致主核构建失败。
        reg, missing, errors = (
            registration.Registration({}, "preproc", compile_db), [], [])
    lines = ["itest_pkg ERROR %s" % err for err in errors]
    for path in missing:
        lines.append("itest_pkg ERROR 声明里的源码没有编译条目：%s"
                     "（它没有真正参与编译，权威表不能凭声明生成）" % path)
    if reg.duplicates:
        lines.extend("itest_pkg ERROR 镜像里重复注册：%s" % dup
                     for dup in reg.duplicates)
    if lines:
        return _fail(lines)

    regs = {cpu: reg}
    peer_cpu = "cpu2" if cpu == "cpu1" else "cpu1"
    peer_used = False
    # 只有**主核**写的权威表是“两核合一”的（`itest_run.c` 只有主核 include 它，
    # 并用 `itest_case_count_peer()` 数对核行），所以只有主核需要对核真实登记。
    # 次核只写自己的表，不要求对核先建 —— 否则“cpu2 先出”的构建顺序会自锁。
    primary = base["plans"][cpu]["role"] == "primary"
    if peer_static:
        # 默认路径：单核独立构建，不读取对核任何构建产物。对核执行端按
        # packs.cmake + suite.yaml 静态枚举成候选行，运行期由对核清单裁剪。
        # 这是“两核互不依赖”的默认语义；需要构建期严格表时显式开
        # -DITEST_USE_PEER_REGISTRATION=ON。
        pass
    elif primary and base["plans"][peer_cpu]["packs"]:
        # 对核有包就必须用对核的**真实登记**，不能拿声明凑：权威表是跨核身份，
        # 差一条就把对核报来的用例判成未知 id。
        # 2026-11-16：对核登记改为可选。没有（或与当前源码不是同一批）时，
        # 对核用例按 packs.cmake + suite.yaml 静态枚举成“候选行”，次核到底
        # 编入了哪些用例由运行期的结果流确认（见 ITEST_CAT_CANDIDATE）。
        # 这样两核可以各自独立构建，构建期只依赖本核的 packs 选择。
        doc = None
        peer_why = None
        if not peer_registration or not os.path.isfile(peer_registration):
            peer_why = "没有对核构建产物（%s）" % (
                peer_registration or "<未传 --peer-registration>")
        else:
            try:
                doc = registration.load(peer_registration)
            except (OSError, ValueError) as exc:
                peer_why = "读取对核登记失败：%s" % exc
            else:
                if doc.get("app") != app_id:
                    peer_why = "对核登记属于另一个应用（%r != %r）" % (
                        doc.get("app"), app_id)
                elif doc.get("cpu") != peer_cpu:
                    peer_why = "对核登记不是 %s 的（收到 %r）" % (
                        peer_cpu, doc.get("cpu"))
                elif doc.get("core_digest") != base["plans"][peer_cpu]["core_digest"]:
                    peer_why = ("对核登记与当前源码/选择不是同一批"
                                "（core_digest %r != 现值 0x%08x）" % (
                                    doc.get("core_digest"),
                                    base["plans"][peer_cpu]["core_digest"]))
        if peer_why is None:
            regs[peer_cpu] = registration.to_registration(doc)
            peer_used = True
        else:
            sys.stderr.write(
                "itest_pkg WARN  %s 的权威表没有得到 %s 的真实登记：%s\n"
                "  对核用例按 packs.cmake + suite.yaml 静态枚举为候选行，"
                "运行期由次核结果流确认（未编入的候选不会判缺片）。\n"
                % (app_id, peer_cpu, peer_why))

    diag = model.Diagnostics()
    plan = model.build_app_plan(root, app_id, diag, regs,
                               selected_packs=selected_packs)
    if plan is None or diag.errors:
        out_lines = ["itest_pkg ERROR %s" % err for err in diag.errors]
        return _fail(out_lines or ["itest_pkg: 真实注册表校验失败"])
    for warn in diag.warnings:
        sys.stderr.write("itest_pkg WARN  %s\n" % warn)

    # 权威表：主核构建写“两核合一”，次核构建只写自己（它不 include 这张表，
    # 也不该凭空渲染另一核没拿到的真实登记）。
    # 主核的权威表始终含两核行（对核行可能是候选）；次核只写自己。
    table_cores = ["cpu1", "cpu2"] if primary else [cpu]

    plan_cpu = plan["plans"][cpu]
    own = plan_cpu["own_cases"]
    adir = generate.app_dir(out, app_id)
    cdir = generate.core_dir(out, app_id, cpu)

    # 产物目录是生成器独占的，所以整段产物写入包成一个事务（见 _ArtifactTxn）：
    # 提交之前的任何失败都会把目录换回快照 —— 要么是上一次完整一致的那一套，
    # 要么什么都没有，不会是“这次只写了一半”的 catalog/registration/manifest。
    txn = _ArtifactTxn([adir])
    with txn:
        # 【顺序即语义】权威 catalog 必须先落盘，依赖对账才可能正确：
        # core/itest_logic.h 通过 ITEST_CATALOG_FILE include 它，而对账用的是
        # 同一条编译命令的 -M。干净构建里这张表还不存在时，凡是间接包含
        # itest_logic.h 的框架编译单元（itest_logic.c / itest_rsync.c /
        # itest_run.c）都会在 -M 处报“找不到头”，于是“先对账、后生成”的顺序
        # 把一次正常构建判成了缺头失败。
        #
        # 反过来做同时满足更硬的要求：对账看到的就是最终编译用的**同一份文件**
        # （提交前再核一次内容，防止将来有人在中间插一次重写而不自知）。
        artifacts = generate.emit(plan, out, tables=True,
                                  table_cores=table_cores)
        catalog = artifacts[cpu]["catalog"]
        if not os.path.isfile(catalog):
            return _fail([
                "itest_pkg ERROR 权威 catalog 没有落盘：%s" % catalog,
                "  依赖对账必须在真实的 catalog 上跑（core/itest_logic.h 通过"
                " ITEST_CATALOG_FILE include 它）：缺它就只能报“缺头”，"
                "而缺头不是本次装配的结论。"])
        flag_problems = _check_candidate_flags(catalog, cpu, primary,
                                               peer_cpu, peer_used)
        if flag_problems:
            return _fail(
                ["itest_pkg ERROR %s" % p for p in flag_problems] +
                ["  候选标志决定运行期能否按对核清单裁剪：缺了它，静态枚举的"
                 "对核行会被当成一定存在（2026-11-16 实际发生过）。"])
        scanned = _sha256(catalog)

        # 规范输入清单 vs 编译器真实依赖。摘要里的输入清单是配置期算的（两核同一
        # 份、确定性），它必须是编译器实际读到的源码输入文件的**超集** —— 否则
        # “改了却不重装配”就是个静默洞。这里直接问编译器（-M），不猜 include
        # 关系；对账源集合是本核作用域内的**全部**编译单元（含应用自身启动链/
        # port/glue 与框架单元），一个都不豁免。
        deps_report, problem = _reconcile_inputs(root, plan_cpu, srcs, compile_db,
                                                 out)
        if problem:
            return _fail(problem)

        doc = _write_registration_doc(
            plan, cpu, reg, os.path.join(cdir, "registration.json"))
        # 把“这份清单已经对过编译器”这件事写成机读证据（与 registration.json 同在
        # 本核产物目录），审计时不必重跑构建。
        generate.write_compile_inputs(plan_cpu, cdir, deps_report)

        # 事务不变量：被对账的那份 catalog 必须就是即将被编译的那份。顺序一旦
        # 被人改回“先对账后生成”、或中途再写一次表，这里立刻失败而不是静默
        # 接受一份“对账的是旧表、编的是新表”的产物。
        if _sha256(catalog) != scanned:
            return _fail([
                "itest_pkg ERROR 提交期的权威 catalog 与对账时看到的不是同一份："
                "%s" % catalog,
                "  依赖对账（-M）与最终编译必须读同一张表，否则“已对账”是假的。"])
        txn.commit()

    # 对核共享登记最后写、且是原子替换（同目录临时文件 + os.replace）：对核构建
    # 只会读到“上一份完整的”或“这一份完整的”，读不到半截 JSON。放在事务提交之后
    # 是因为它描述的是本核**成功**的真实登记：本次失败就不该让别人看见它。
    if registration_out:
        reg_path = os.path.abspath(registration_out)
        try:
            os.makedirs(os.path.dirname(reg_path), exist_ok=True)
            generate.write_if_changed(
                reg_path, json.dumps(doc, indent=2, ensure_ascii=False) + "\n")
        except OSError as exc:
            return _fail([
                "itest_pkg ERROR 对核共享登记写不进去：%s（%s）" % (reg_path, exc),
                "  本核产物已提交且自洽；这条失败会让构建重跑 authority 表规则。"])
    sys.stdout.write(
        "itest 编译输入 [%s/%s]: 清单 %d 项，已与编译器依赖对账"
        "（%d 个源文件 / %d 个依赖 / 工程内 %d 个，未登记 %d 个，"
        "生成/构建派生已登记 %d 个）\n"
        % (app_id, cpu, len(plan_cpu.get("input_abs") or []),
           deps_report.get("sources", 0), deps_report.get("dependencies", 0),
           deps_report.get("in_scope", 0), len(deps_report.get("unlisted") or []),
           len(deps_report.get("generated") or [])))
    sys.stdout.write(
        "itest 真实注册 [%s/%s]: %d 个套件 / %d 条用例"
        "（来源：compile_commands 预处理）%s\n"
        % (app_id, cpu, len(own), sum(len(v) for v in own.values()),
           "；权威表含对核 %d 个套件 / %d 条用例"
           % (len(plan["plans"][peer_cpu]["own_cases"]),
              sum(len(v) for v in plan["plans"][peer_cpu]["own_cases"].values()))
           if (peer_used and primary) else ""))
    if verbose:
        for suite, tests in sorted(own.items()):
            sys.stdout.write("  %-32s %d\n" % (suite, len(tests)))
    return 0


def _run_verify(app_id, cpu, out, elf, nm, verbose):
    """链接后强校验：落盘的生成表 / 真实登记 与最终 ELF 逐名比对。"""
    adir = generate.app_dir(out, app_id)
    cdir = generate.core_dir(out, app_id, cpu)
    cases = os.path.join(adir, "itest_catalog.h")
    table_json = os.path.join(adir, "table.json")
    reg_json = os.path.join(cdir, "registration.json")
    for path in (cases, table_json, reg_json):
        if not os.path.isfile(path):
            return _fail([
                "itest_pkg ERROR 缺少构建期产物：%s" % path,
                "  权威 catalog 必须由构建期 --tables 规则生成（configure 阶段不写），"
                "没生成就说明规则没跑或产物被删了。"])
    if not os.path.isfile(elf):
        return _fail(["itest_pkg ERROR 找不到 ELF：%s" % elf])

    doc = registration.load(reg_json)
    if doc.get("cpu") != cpu:
        return _fail(["itest_pkg ERROR %s 不是 %s 的登记（%r）"
                      % (reg_json, cpu, doc.get("cpu"))])
    expected = registration.to_registration(doc)

    try:
        actual, suite_symbols = registration.from_elf(elf, nm)
    except (OSError, ValueError) as exc:
        return _fail(["itest_pkg ERROR 读取 ELF 注册符号失败：%s" % exc])

    problems = registration.compare(expected, actual,
                                    names=("生成表(真实登记)", "最终ELF"))
    # 生成表本身（C 头）与本核真实登记必须逐项一致：防"登记对了但表写错"。
    all_rows, declared_count = generate.read_catalog_header(cases)
    rows = all_rows.get(cpu) or {}
    n_rows = sum(len(v) for v in rows.values())
    if declared_count is None:
        problems.append("%s 里没有 ITEST_CATALOG_CASE_COUNT" % cases)
    else:
        total_rows = sum(len(v) for per in all_rows.values()
                         for v in per.values())
        if declared_count != total_rows:
            problems.append("ITEST_CATALOG_CASE_COUNT=%d 与表里实际行数 %d 不一致"
                            % (declared_count, total_rows))
    table_reg = registration.Registration(rows, "table", cases)
    problems.extend(registration.compare(expected, table_reg,
                                         names=("生成表(真实登记)", "itest_catalog.h")))
    # 套件节点符号也必须对得上：只有用例符号相等而套件节点缺失，说明套件被
    # 条件编译掉了却还留着一堆用例（ztest 不会让这种事发生，但校验要能说出来）。
    missing_nodes = sorted(set(expected.suites) - set(suite_symbols))
    extra_nodes = sorted(set(suite_symbols) - set(expected.suites))
    if missing_nodes:
        problems.append("ELF 里没有套件节点符号：%s" % ", ".join(missing_nodes))
    if extra_nodes:
        problems.append("ELF 里有未登记的套件节点符号：%s" % ", ".join(extra_nodes))
    if expected.suite_count == 0 and n_rows:
        # 表里有行但镜像里一条 ztest 都没注册：套件被条件编译吃掉了。
        # 反过来说，本核本来就没测试包（最小服务镜像）时表也是空的，那不算错。
        problems.append("本核真实登记是空集（%s）：镜像里一条 ztest 都没有，"
                        "生成表却有 %d 行" % (cpu, n_rows))

    # table.json：case_id 必须等于规范串的 FNV-1a，且两核之间不撞号。
    with open(table_json, "r", encoding="utf-8") as fh:
        table = json.load(fh)
    seen = {}
    for row in table.get("rows") or []:
        want = generate.fnv1a32(row.get("canonical"))
        if row.get("case_id") != want:
            problems.append("table.json 的 case_id 0x%08x 与规范串 %r 的哈希 0x%08x 不符"
                            % (row.get("case_id") or 0, row.get("canonical"), want))
        prev = seen.get(row.get("case_id"))
        if prev is not None:
            problems.append("case_id 碰撞 0x%08x：%r 与 %r"
                            % (row.get("case_id"), prev, row.get("canonical")))
        else:
            seen[row.get("case_id")] = row.get("canonical")
    table_rows = [r for r in (table.get("rows") or []) if r.get("core") == cpu]
    if len(table_rows) != n_rows:
        problems.append("table.json 里 %s 有 %d 行，itest_catalog.h 有 %d 行"
                        % (cpu, len(table_rows), n_rows))

    if problems:
        return _fail(["itest_pkg ERROR [%s/%s] 生成表与最终 ELF 不一致（%d 项）："
                      % (app_id, cpu, len(problems))] +
                     ["  - %s" % p for p in problems] +
                     ["  构建在此停止：镜像不可签名。修 suite.yaml/条件编译/生成器后重编。"])
    sys.stdout.write(
        "itest 校验 [%s/%s]: 生成表 %d 套件 / %d 用例 == 最终 ELF（逐名一致，%s）\n"
        % (app_id, cpu, expected.suite_count, expected.test_count,
           os.path.basename(elf)))
    if verbose:
        for suite, tests in sorted(expected.suites.items()):
            sys.stdout.write("  %-32s %d\n" % (suite, len(tests)))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(
        prog="itest_pkg",
        description="通用集成测试装配生成器（cpuN/src/test_<id>/suite.yaml）",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="支持的 YAML 子集：%s" % model.yamlite.SUPPORTED_SYNTAX)
    ap.add_argument("--root", help="测试应用目录（含 platform.yaml 与包目录："
                                    "cpu1|cpu2/src/test_<id>/；旧布局为 packs/<id>/）")
    ap.add_argument("--packs",
                    help="启用的测试包 id，逗号分隔（两核并集）。给了就不读 "
                         "selection.json；包归属由 suite.yaml 的 core 字段决定")
    ap.add_argument("--app", help="应用 id（默认取 --root 的目录名）")
    ap.add_argument("--cpu", choices=("cpu1", "cpu2"), help="目标核")
    ap.add_argument("--out", help="产物根目录（不写则只做校验）")
    ap.add_argument("--check", action="store_true", help="只校验，不落盘")
    ap.add_argument("--check-all", action="store_true", help="校验两核并打印统一摘要")
    ap.add_argument("--selftest", action="store_true", help="跑生成器离线自测")
    ap.add_argument("--tables", action="store_true",
                    help="构建期：按 compile_commands 的真实条件重算权威表")
    ap.add_argument("--compile-db", help="构建目录里的 compile_commands.json")
    ap.add_argument("--peer-static", action="store_true",
                    help="不读取对核构建产物；对核执行端按声明静态枚举为候选行"
                         "（两核独立构建的默认路径）")
    ap.add_argument("--peer-registration",
                    help="对核构建产出的 registration.json（主核权威表要用）")
    ap.add_argument("--registration-out",
                    help="把本核真实登记另存一份（供对核构建读取）")
    ap.add_argument("--verify", action="store_true",
                    help="链接后强校验：生成表逐名 vs 最终 ELF")
    ap.add_argument("--elf", help="最终 ELF（zephyr/zephyr.elf）")
    ap.add_argument("--nm", default="nm", help="符号表工具（默认 nm）")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args(argv)

    selected_packs = None
    if args.packs is not None:
        selected_packs = [p.strip() for p in args.packs.split(",") if p.strip()]
        if not selected_packs:
            ap.error("--packs 不能为空")
    elif args.root:
        # 没显式给 --packs：与构建读同一份 packs.cmake（有就用，没有退回 selection.json）。
        selected_packs = _packs_from_cmake(
            os.path.abspath(args.root),
            args.app or os.path.basename(
                os.path.abspath(args.root).rstrip(os.sep)))

    if args.selftest:
        return selftest.run(verbose=args.verbose)

    if args.verify:
        if not args.app or not args.cpu or not args.out or not args.elf:
            ap.error("--verify 需要 --app --cpu --out --elf")
        out = args.out if os.path.isabs(args.out) else os.path.join(os.getcwd(), args.out)
        return _run_verify(args.app, args.cpu, out, args.elf, args.nm, args.verbose)

    if args.tables:
        if not args.root or not args.app or not args.cpu or not args.out \
                or not args.compile_db:
            ap.error("--tables 需要 --root --app --cpu --out --compile-db")
        root = os.path.abspath(args.root)
        if not _app_root_ok(root, need_selection=selected_packs is None):
            return 2
        out = args.out if os.path.isabs(args.out) else os.path.join(os.getcwd(), args.out)
        return _run_tables(root, args.app, args.cpu, out, args.compile_db,
                           args.peer_registration, args.registration_out,
                           args.verbose, selected_packs=selected_packs,
                           peer_static=args.peer_static)

    if not args.root:
        ap.error("需要 --root（或用 --selftest）")
    root = os.path.abspath(args.root)
    if not _app_root_ok(root, need_selection=selected_packs is None):
        return 2
    app_id = args.app or os.path.basename(root.rstrip(os.sep))

    if args.check or args.check_all:
        code, _ = _run(root, app_id, "cpu1", None, True, args.verbose,
                       selected_packs=selected_packs)
        return code

    if not args.cpu or not args.out:
        ap.error("构建需要 --cpu 与 --out（或改用 --check / --check-all / --selftest）")
    out = args.out if os.path.isabs(args.out) else os.path.join(os.getcwd(), args.out)
    code, _ = _run(root, app_id, args.cpu, out, False, args.verbose,
                   selected_packs=selected_packs)
    return code


if __name__ == "__main__":
    sys.exit(main())
