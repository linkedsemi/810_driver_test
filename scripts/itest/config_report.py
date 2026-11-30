#!/usr/bin/env python3
"""打印每核 DT/Kconfig 的合并顺序，并标出“同一属性被多处赋值”的位置。

回答两个问题：
  1. 这次构建到底按什么顺序应用了哪些 conf / overlay（后者覆盖前者）；
  2. 哪些 `node.property` 或 Kconfig 键被多个文件赋值（容易误读的正是这些）。

输入是一个构建目录（自带 itest_gen/<app>/<cpu>/plan.cmake）。默认只报告，
`--strict` 时把“包与包互相覆盖”和“包覆盖平台”都当作失败（返回码 2）。

注意：overlay 的解析是文本级启发式（去注释 + 花括号配对 + 单行属性），
用于“找重复赋值”，最终事实仍以构建产物 `zephyr.dts` / `.config` 为准。
"""
import argparse
import os
import re
import sys

PLAN_RE = re.compile(r'set\(ITEST_GEN_(CONF|OVERLAY)\s*\n(.*?)\n\)', re.S)
QUOTED = re.compile(r'"([^"]+)"')
NODE_RE = re.compile(r'&([A-Za-z0-9_]+)\s*\{')
PROP_RE = re.compile(r'^\s*([A-Za-z0-9_,\-]+)\s*=\s*(.+?);', re.M)


def _plan_lists(plan_path):
    text = open(plan_path, encoding="utf-8", errors="replace").read()
    out = {"CONF": [], "OVERLAY": []}
    for kind, body in PLAN_RE.findall(text):
        out[kind] = [p.replace("\\\\", "\\") for p in QUOTED.findall(body)]
    return out


def _strip_comments(text):
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def _conf_entries(path):
    entries = []
    for lineno, line in enumerate(open(path, encoding="utf-8", errors="replace"), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        m = re.match(r'(CONFIG_[A-Za-z0-9_]+)\s*=\s*(.*)', line)
        if m:
            entries.append((m.group(1), m.group(2).strip(), lineno))
        elif line.startswith("# CONFIG_"):
            m = re.match(r'#\s*(CONFIG_[A-Za-z0-9_]+) is not set', line)
            if m:
                entries.append((m.group(1), "n", lineno))
    return entries


def _overlay_entries(path):
    """node -> prop -> (value, lineno)。只处理 `&label { prop = value; }`。"""
    text = _strip_comments(open(path, encoding="utf-8", errors="replace").read())
    out = []
    for m in NODE_RE.finditer(text):
        node = m.group(1)
        depth, i = 0, m.end() - 1
        start = m.end()
        while i < len(text):
            if text[i] == "{":
                depth += 1
            elif text[i] == "}":
                depth -= 1
                if depth == 0:
                    break
            i += 1
        body = text[start:i]
        for pm in PROP_RE.finditer(body):
            out.append((node, pm.group(1), pm.group(2).strip()))
    return out


def _rel(path):
    for anchor in ("apps/itest/", "driver_test/"):
        idx = path.replace("\\", "/").find(anchor)
        if idx >= 0:
            return path.replace("\\", "/")[idx:]
    return os.path.basename(path)


def report_core(core_dir, strict):
    plan = os.path.join(core_dir, "itest_gen", "driver_test", os.path.basename(core_dir.rstrip("/\\")), "plan.cmake")
    if not os.path.isfile(plan):
        cand = []
        for root, _dirs, files in os.walk(os.path.join(core_dir, "itest_gen")):
            cand += [os.path.join(root, f) for f in files if f == "plan.cmake"]
        if not cand:
            print("  (找不到 plan.cmake，跳过)")
            return 0
        plan = cand[0]

    lists = _plan_lists(plan)
    app_root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(plan))))
    # plan 位于 <build>/itest_gen/driver_test/<cpu>/plan.cmake，platfrom 文件在源码树
    # 由 plan 里的绝对路径反推 apps/itest/driver_test/<cpu>
    src_core = None
    for p in lists["CONF"] + lists["OVERLAY"]:
        idx = p.replace("\\", "/").find("/driver_test/")
        if idx >= 0:
            src_core = p.replace("\\", "/")[: idx + len("/driver_test")] + "/" + os.path.basename(core_dir.rstrip("/\\"))
            break
    if not src_core:
        src_core = os.path.join(os.getcwd(), "apps", "itest", "driver_test", os.path.basename(core_dir.rstrip("/\\")))

    platform_conf = os.path.join(src_core, "prj.conf")
    platform_overlay = os.path.join(src_core, "app.overlay")

    print("\n== %s ==" % os.path.basename(core_dir.rstrip("/\\")))
    print("  conf 应用顺序（后者覆盖前者）：")
    conf_files = [platform_conf] + lists["CONF"]
    for i, f in enumerate(conf_files):
        tag = "platform" if i == 0 else "pack"
        print("   %2d. [%s] %s" % (i + 1, tag, _rel(f)))
    print("  overlay 应用顺序（后者优先级最高）：")
    ov_files = [platform_overlay] + lists["OVERLAY"]
    for i, f in enumerate(ov_files):
        tag = "platform" if i == 0 else "pack"
        print("   %2d. [%s] %s" % (i + 1, tag, _rel(f)))

    # ---- Kconfig 重复赋值 ----
    seen = {}
    conflicts = 0
    overrides = 0
    for i, f in enumerate(conf_files):
        if not os.path.isfile(f):
            continue
        for key, val, lineno in _conf_entries(f):
            if key in seen:
                prev_val, prev_f, prev_pack = seen[key]
                # 同一文件内重复只保留最后一次；跨文件且值不同才算潜在误读。
                if os.path.abspath(prev_f) != os.path.abspath(f) and prev_val != val:
                    kind = "pack-overrides-platform" if prev_pack == "platform" else "pack-vs-pack"
                    print("  [KCONFIG %s] %s: %s (%s) -> %s (%s)" % (
                        kind, key, prev_val, _rel(prev_f), val, _rel(f)))
                    if kind == "pack-vs-pack":
                        conflicts += 1
                    else:
                        overrides += 1
            seen[key] = (val, f, "platform" if i == 0 else "pack")

    # ---- DT 同一属性多处赋值 ----
    prop_seen = {}
    for i, f in enumerate(ov_files):
        if not os.path.isfile(f):
            continue
        for node, prop, val in _overlay_entries(f):
            key = (node, prop)
            if key in prop_seen:
                prev_val, prev_f, prev_kind = prop_seen[key]
                if os.path.abspath(prev_f) != os.path.abspath(f) and prev_val != val:
                    kind = "pack-vs-pack" if prev_kind == "pack" else "pack-overrides-platform"
                    print("  [DT %s] &%s.%s: %s (%s) -> %s (%s)" % (
                        kind, node, prop, prev_val[-40:], _rel(prev_f), val[-40:], _rel(f)))
                    if kind == "pack-vs-pack":
                        conflicts += 1
                    else:
                        overrides += 1
            prop_seen[key] = (val, f, "platform" if i == 0 else "pack")

    if conflicts or overrides:
        print("  结论：pack-vs-pack %d 处（必须处理），包覆盖平台 %d 处（需确认是否预期）" % (conflicts, overrides))
    else:
        print("  结论：无跨文件重复赋值")
    print("  最终事实：<build>/zephyr/zephyr.dts 与 .config")
    return conflicts, overrides


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("build_dirs", nargs="+", help="构建目录（含 itest_gen），如 tmp/.../build/cpu1")
    ap.add_argument("--strict", action="store_true")
    args = ap.parse_args()
    pack_total = 0
    over_total = 0
    for d in args.build_dirs:
        c, o = report_core(d, args.strict)
        pack_total += c
        over_total += o
    if pack_total or (args.strict and over_total):
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
