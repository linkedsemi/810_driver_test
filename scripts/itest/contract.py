#!/usr/bin/env python3
"""itest 契约快照与差异（itest-contract/1）。

用途：把“下游能依赖的东西”固化成一份可比对的数据，而不是散落在文档里。
每次并入（Gate A）与交付（Gate B）各跑一次：

    # 生成当前契约（registration 来自构建产物，是唯一权威计数）
    python scripts/itest/contract.py generate \
        --registration cpu1=<build>/cpu1/itest_gen/driver_test/cpu1/registration.json \
        --registration cpu2=<build>/cpu2/itest_gen/driver_test/cpu2/registration.json \
        --out docs/releases/<date>/contract.json

    # 与上一版对比；有破坏性变更时返回码 2
    python scripts/itest/contract.py diff --old <old>/contract.json --new docs/releases/<date>/contract.json

分类规则：
  * 新增包 / 新增用例 / 新增 interface_rev 键        -> additive
  * 删除包 / 删除用例 / interface_rev 变更或删除      -> breaking
  * exclusive_engine 变更、status 变化               -> review（需人判断）
"""
import argparse
import json
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # 810_driver_test
APP = os.path.join(REPO, "apps", "itest")
sys.path.insert(0, os.path.join(APP, "framework", "tools", "itest_pkg"))
import yamlite  # noqa: E402


def _read_version():
    try:
        with open(os.path.join(APP, "VERSION"), encoding="utf-8") as fh:
            return fh.read().strip() or None
    except OSError:
        return None


def _packages(root):
    packs = {}
    for p in sorted(os.path.join(root, d) for d in os.listdir(root)):
        src = os.path.join(p, "src")
        if not os.path.isdir(src):
            continue
        for pack_dir in sorted(os.listdir(src)):
            sy = os.path.join(src, pack_dir, "suite.yaml")
            if not os.path.isfile(sy):
                continue
            try:
                data = yamlite.load_file(sy)
            except Exception as exc:  # noqa: BLE001 - 契约工具要报错但不能中断扫描
                print("skip %s: %s" % (sy, exc), file=sys.stderr)
                continue
            packs.setdefault(os.path.basename(p), {})[data.get("id", pack_dir)] = {
                "status": data.get("status"),
                "interface_rev": data.get("interface_rev") or {},
                "exclusive_engine": data.get("exclusive_engine") or [],
                "suites": {s.get("name"): s.get("class") for s in (data.get("suites") or [])},
            }
    return packs


def _registrations(specs):
    out = {}
    for spec in specs:
        if "=" not in spec:
            raise SystemExit("bad --registration (expect cpu=path): %s" % spec)
        core, path = spec.split("=", 1)
        with open(path, encoding="utf-8") as fh:
            out[core] = json.load(fh).get("suites") or {}
    return out


def build_contract(root, regs, version):
    packs = _packages(root)
    cores = {}
    for core in ("cpu1", "cpu2"):
        suites = regs.get(core, {})
        packs_on_core = packs.get(core, {})
        # suite -> pack
        suite_pack = {}
        for pack, meta in packs_on_core.items():
            for name in meta["suites"]:
                suite_pack[name] = pack
        cores[core] = {
            "packages": packs_on_core,
            "suites": {
                name: {"pack": suite_pack.get(name), "cases": sorted(cases or [])}
                for name, cases in sorted(suites.items())
            },
        }
    return {"schema": "itest-contract/1", "version": version, "cores": cores}


def _diff(old, new):
    rows = []  # (level, core, item, detail)
    for core in ("cpu1", "cpu2"):
        o = old["cores"].get(core, {})
        n = new["cores"].get(core, {})
        op, np_ = o.get("packages", {}), n.get("packages", {})
        for pack in sorted(set(np_) - set(op)):
            rows.append(("additive", core, "package+" + pack, "新增包"))
        for pack in sorted(set(op) - set(np_)):
            rows.append(("breaking", core, "package-" + pack, "删除包"))
        for pack in sorted(set(op) & set(np_)):
            a, b = op[pack], np_[pack]
            if a.get("status") != b.get("status"):
                rows.append(("review", core, pack + ".status", "%s -> %s" % (a.get("status"), b.get("status"))))
            ir_a, ir_b = a.get("interface_rev") or {}, b.get("interface_rev") or {}
            for k in sorted(set(ir_a) | set(ir_b)):
                va, vb = ir_a.get(k), ir_b.get(k)
                if va == vb:
                    continue
                level = "additive" if va is None else "breaking"
                rows.append((level, core, "%s.interface_rev.%s" % (pack, k), "%s -> %s" % (va, vb)))
            ea, eb = a.get("exclusive_engine") or [], b.get("exclusive_engine") or []
            if ea != eb:
                rows.append(("review", core, pack + ".exclusive_engine", "%s -> %s" % (ea, eb)))
        os_, ns = o.get("suites", {}), n.get("suites", {})
        for suite in sorted(set(ns) - set(os_)):
            rows.append(("additive", core, "suite+" + suite, "新增套件"))
        for suite in sorted(set(os_) - set(ns)):
            rows.append(("breaking", core, "suite-" + suite, "删除套件"))
        for suite in sorted(set(os_) & set(ns)):
            ca, cb = set(os_[suite]["cases"]), set(ns[suite]["cases"])
            for case in sorted(cb - ca):
                rows.append(("additive", core, suite + "/" + case, "新增用例"))
            for case in sorted(ca - cb):
                rows.append(("breaking", core, suite + "/" + case, "删除用例"))
    return rows


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)

    g = sub.add_parser("generate")
    g.add_argument("--root", default=os.path.join(APP, "driver_test"))
    g.add_argument("--registration", action="append", default=[])
    g.add_argument("--out", required=True)

    d = sub.add_parser("diff")
    d.add_argument("--old", required=True)
    d.add_argument("--new", required=True)
    d.add_argument("--json", action="store_true")

    args = ap.parse_args()

    if args.cmd == "generate":
        contract = build_contract(args.root, _registrations(args.registration), _read_version())
        os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
        with open(args.out, "w", encoding="utf-8", newline="\n") as fh:
            json.dump(contract, fh, indent=2, ensure_ascii=False)
            fh.write("\n")
        print("wrote %s (version %s)" % (args.out, contract["version"]))
        return 0

    with open(args.old, encoding="utf-8") as fh:
        old = json.load(fh)
    with open(args.new, encoding="utf-8") as fh:
        new = json.load(fh)
    rows = _diff(old, new)
    if args.json:
        print(json.dumps([{"level": l, "core": c, "item": i, "detail": d} for l, c, i, d in rows],
                         indent=2, ensure_ascii=False))
    else:
        if not rows:
            print("契约无变化")
        for level, core, item, detail in rows:
            print("%-8s %-4s %-40s %s" % (level, core, item, detail))
    return 2 if any(l == "breaking" for l, *_ in rows) else 0


if __name__ == "__main__":
    sys.exit(main())
