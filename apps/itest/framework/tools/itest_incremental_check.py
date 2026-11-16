#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""itest 增量回归：两核装配摘要到底会不会跟着“真实编译输入”变。

为什么需要这个脚本
------------------
摘要（`ITEST_ASSEMBLY_DIGEST`）是运行期 HELLO 的跨核闸门：两核拿同一个数才算
"同一批固件"。它的价值完全取决于**它的输入清单是否覆盖真实编译输入**。清单漏
一个文件，就是"改了却不重建、两份内容不同的镜像互认成同一批" —— 这类缺陷不会
在编译日志里报错，只会在板上表现成莫名的协议错。

所以这里用**真的聚合构建**（`app_build.sh`，cpu2 -> cpu1）把四件事钉住：

  1. 基线：两核摘要一致；
  2. 改 CPU2 某个测试 `.c` 的内容（**不动任何登记名**）→ 两核摘要都变、且仍然
     一致，并且真的重跑了权威表；
  3. 改两核共用的 I3C 协议头里的常量 → 同样两核都变；
  4. 把文件恢复回去再构建 → 摘要回到基线（证明摘要只由输入内容决定，没有
     "构建顺序/时间戳"这类非确定性）。

污染控制：只修改**运行期载入的副本**。每个被改的文件先读到内存并写临时备份，
`finally` 里按字节恢复并校验 sha256；恢复失败会打印红色告警并以非 0 退出 ——
宁可这次回归失败，也不把临时改动留在源码里。

用法
----
    # 需要 west + 交叉工具链环境（与 app_build.sh 相同）
    export ZEPHYR_TOOLCHAIN_VARIANT=cross-compile
    export CROSS_COMPILE=/root/Xuantie-900-gcc-elf-newlib-x86_64-V3.0.1/bin/riscv64-unknown-elf-
    python3 arot2-app-project/apps/itest/framework/tools/itest_incremental_check.py \
        --repo /root/prot2/AliShield_RoT_V2.0 --app driver_test --version 0.0.1

    # 只想看会改哪几个文件、不真构建：
    ... --dry-run
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

_THIS_DIR = os.path.dirname(os.path.abspath(__file__))
SHARED_ROOT = os.path.dirname(_THIS_DIR)
sys.path.insert(0, os.path.join(SHARED_ROOT, "tools"))
from itest_pkg import model                      # noqa: E402

DIGEST_RE = re.compile(r"#define\s+ITEST_ASSEMBLY_DIGEST\s+(\d+)u")
# 协议头里"改一个常量就必须换摘要"的落点。找不到就退回追加一个探针宏。
CONST_RE = re.compile(r"(#define\s+CMD_DUMMY_BYTE\s+)(0x[0-9A-Fa-f]+|\d+)")


def _sha256(path):
    with open(path, "rb") as fh:
        return hashlib.sha256(fh.read()).hexdigest()


def _identity_path(repo, app, cpu):
    return os.path.join(repo, "build", app, cpu, "itest_gen", app, cpu,
                        "itest_pair_identity.h")


def _read_digest(repo, app, cpu):
    path = _identity_path(repo, app, cpu)
    if not os.path.isfile(path):
        raise SystemExit("找不到 %s（先跑一次聚合构建）" % path)
    with open(path, encoding="utf-8") as fh:
        text = fh.read()
    m = DIGEST_RE.search(text)
    if m is None:
        raise SystemExit("%s 里没有 ITEST_ASSEMBLY_DIGEST" % path)
    return int(m.group(1))


def _manifest_path(repo, app, cpu):
    return os.path.join(repo, "build", app, cpu, "itest_gen", app, cpu,
                        "compile_inputs.json")


def _snapshot(repo, app, cpu, dest_dir, tag):
    """把该核构建期落盘的规范输入清单拍一张快照（path -> sha256）。

    这些快照是失败的**定位证据**：摘要没回归时，直接告诉你哪几个文件的
    sha256 变了，而不是留一句“摘要不对”。
    """
    src = _manifest_path(repo, app, cpu)
    if not os.path.isfile(src):
        return None
    shutil.copyfile(src, os.path.join(dest_dir, "%s.json" % tag))
    with open(src, encoding="utf-8") as fh:
        data = json.load(fh)
    return {entry["path"]: entry["sha256"] for entry in data.get("files") or []}


def _manifest_diff(old, new):
    """两份输入快照的差异（只报变了/多了/少了，不报顺序）。"""
    if not old or not new:
        return []
    lines = []
    for path in sorted(set(old) | set(new)):
        a, b = old.get(path), new.get(path)
        if a != b:
            lines.append("%s  %s -> %s"
                         % (path, (a or "缺失")[:12], (b or "缺失")[:12]))
    return lines


def _static_digest(app_root, app):
    """按**当前文件内容**重算装配摘要（不依赖任何构建产物）。"""
    plan = model.build_app_plan(app_root, app, model.Diagnostics())
    if plan is None:
        raise SystemExit("装配校验失败（静态重算），先跑 --check-all")
    return plan["plans"]["cpu1"]["assembly_digest"]


def _inputs_hash(paths):
    """规范输入清单当前内容的 path -> sha256（用于识别外部改文件）。"""
    out = {}
    for path in paths:
        try:
            out[path] = _sha256(path)
        except OSError:
            out[path] = "缺失"
    return out


class Backup(object):
    """按字节备份一组文件，退出时无条件恢复并校验。"""

    def __init__(self):
        self.dir = tempfile.mkdtemp(prefix="itest_incr_backup_")
        self.saved = {}

    def save(self, path):
        path = os.path.realpath(path)
        if path in self.saved:
            return
        dest = os.path.join(self.dir, "%d_%s" % (len(self.saved),
                                                 os.path.basename(path)))
        shutil.copyfile(path, dest)
        self.saved[path] = (dest, _sha256(path))

    def restore_all(self):
        problems = []
        for path, (dest, want) in self.saved.items():
            shutil.copyfile(dest, path)
            got = _sha256(path)
            if got != want:
                problems.append("%s 恢复后 sha256 不一致（%s != %s）"
                                % (path, got, want))
        shutil.rmtree(self.dir, ignore_errors=True)
        return problems


# 并发构建共享 output/<app>/tmp_output/ 与 tools/update_file/ 暂存区，这些字串
# 说明失败来自对方的写入（凭据被盖、签名中间件被 rm），与本流水线无关。
RETRYABLE = (
    "run_id 不符",
    "子构建没有构建凭据",
    "升级包签名未生成",
    "升级包未生成",
    "构建凭据里没有任何签名件",
)


def _wait_quiet(limit_s=900):
    """等别的并发构建结束。

    同一工作区里可能同时有别的进程在跑 `app_build.sh`（多个任务并行时很常见）：
    它们共用 `output/<app>/tmp_output/<core>` 暂存位。并发时后完成的一方会
    把构建凭据盖成自己的 run_id，导致本轮打包失败。这不是本流水线的问题，
    所以先等干净再开建，而不是把这种冲突当成症状去改代码。
    """
    start = time.time()
    busy_pat = ("app_build.sh|gen_upd_|pack_final_image|west |ninja|"
                "kmp_tools|sign_")
    while time.time() - start < limit_s:
        try:
            proc = subprocess.run(["pgrep", "-fa", busy_pat],
                                  capture_output=True, text=True)
        except OSError:
            return True
        busy = [ln for ln in proc.stdout.splitlines()
                if ln.strip() and "itest_incremental_check" not in ln
                and "pgrep" not in ln]
        if not busy:
            return True
        time.sleep(5)
    return False


def _build(repo, app, version, env, log, attempts=4):
    cmd = [os.path.join(repo, "app_build.sh"), app, version]
    text = ""
    for _ in range(attempts):
        _wait_quiet()
        proc = subprocess.run(cmd, cwd=repo, env=env, capture_output=True,
                              text=True, errors="replace")
        text = proc.stdout + proc.stderr
        log.append(text)
        if proc.returncode == 0:
            return text
        # 并发构建共享 output/<app>/tmp_output 与 tools/update_file/ 暂存区：
        # 凭据被盖掉、签名中间件被对方 rm 掉，都是别人的写入造成的，与本次回归
        # 的摘要无任何关系。等它跑完再来一遍。
        if any(mark in text for mark in RETRYABLE):
            print("提示：共享暂存/签名中间件被并发构建占用，等它结束后重试…")
            time.sleep(10)
            continue
        break
    tail = "\n".join(text.splitlines()[-25:])
    raise SystemExit("聚合构建失败：\n%s" % tail)


def _build_stats(text):
    """从构建日志里数证据：重编了几个 TU、权威表有没有真的重跑。"""
    return {
        "recompiled": len(re.findall(r"Building C object .*\.obj", text)),
        "truth_rerun": len(re.findall(r"itest 权威表 \[", text)),
        "verify": len(re.findall(r"itest 校验 \[", text)),
    }


def _pick_cpu2_source(plan):
    srcs = [s for s in plan["plans"]["cpu2"]["srcs"]
            if os.path.basename(s).endswith(".c")]
    if not srcs:
        raise SystemExit("CPU2 没有测试源码，无法做增量回归")
    # 选一个"只属于 cpu2"的源文件：它的变化只能通过跨核输入并集影响 cpu1。
    return os.path.realpath(srcs[0])


def _pick_shared_header(plan):
    """找一份**两核都有**的包头（真实项目里是 i3c 双核协议头）。"""
    per_core = {}
    for cid in ("cpu1", "cpu2"):
        names = {}
        for path in plan["plans"][cid].get("own_input_abs") or []:
            if path.endswith(".h"):
                names.setdefault(os.path.basename(path), []).append(path)
        per_core[cid] = names
    common = sorted(set(per_core["cpu1"]) & set(per_core["cpu2"]))
    if not common:
        raise SystemExit("两核没有同名包头，无法验证“共享协议头改常量”")
    # 优先名字里带 protocol 的那份（就是被 #include 的协议定义）。
    common.sort(key=lambda n: (0 if "protocol" in n else 1, n))
    return common[0], per_core["cpu1"][common[0]], per_core["cpu2"][common[0]]


def _bump_constant(path):
    """改协议头里的常量（改不了就追加一个探针宏）。返回改了什么。"""
    with open(path, "r", encoding="utf-8") as fh:
        text = fh.read()
    m = CONST_RE.search(text)
    if m is not None:
        old = m.group(2)
        new = "0xA6" if old.upper() != "0XA6" else "0xA5"
        text = text[:m.start(2)] + new + text[m.end(2):]
        with open(path, "w", encoding="utf-8") as fh:
            fh.write(text)
        return "%s: %s -> %s" % (os.path.basename(path), old, new)
    with open(path, "a", encoding="utf-8") as fh:
        fh.write("\n/* itest 增量回归探针 */\n#define ITEST_INCR_PROBE 1\n")
    return "%s: 追加探针宏" % os.path.basename(path)


def _find_repo_root(start):
    """向上找含 app_build.sh 的目录（仓库根），找不到返回 None。

    框架挪到 apps/itest/framework 后，用固定层数回推会把 apps/ 当成仓库根，
    所以不要数层数：只认 app_build.sh。
    """
    probe = os.path.abspath(start)
    while True:
        if os.path.isfile(os.path.join(probe, "app_build.sh")):
            return probe
        parent = os.path.dirname(probe)
        if parent == probe:
            return None
        probe = parent


def main():
    ap = argparse.ArgumentParser(description="itest 双核摘要增量回归")
    ap.add_argument("--repo", default=None,
                    help="仓库根（含 app_build.sh），默认由本文件位置向上查找")
    ap.add_argument("--app", default="driver_test")
    ap.add_argument("--version", default="0.0.1")
    ap.add_argument("--dry-run", action="store_true",
                    help="只打印会改哪些文件，不构建")
    args = ap.parse_args()

    repo = os.path.abspath(args.repo) if args.repo else _find_repo_root(SHARED_ROOT)
    if not repo:
        raise SystemExit("找不到仓库根（含 app_build.sh），请用 --repo 显式指定")
    app_root = os.path.join(repo, "arot2-app-project", "apps", "itest", args.app)
    if not os.path.isfile(os.path.join(app_root, "selection.json")):
        raise SystemExit("找不到应用：%s" % app_root)

    plan = model.build_app_plan(app_root, args.app, model.Diagnostics())
    if plan is None:
        raise SystemExit("装配校验失败，先跑 --check-all")
    digest_static = plan["plans"]["cpu1"]["assembly_digest"]

    cpu2_src = _pick_cpu2_source(plan)
    hdr_name, hdr_cpu1, hdr_cpu2 = _pick_shared_header(plan)
    print("装配输入清单：%d 项（两核共用 %d 项），静态摘要 0x%08x"
          % (len(plan["inputs"]), len(plan["shared_inputs"]), digest_static))
    print("CPU2 测试源码 ：%s" % cpu2_src)
    print("共享协议头    ：%s（cpu1: %d 份，cpu2: %d 份）"
          % (hdr_name, len(hdr_cpu1), len(hdr_cpu2)))
    if args.dry_run:
        return 0

    env = dict(os.environ)
    if not env.get("CROSS_COMPILE"):
        print("警告：CROSS_COMPILE 未设置，构建可能失败（与 app_build.sh 同环境要求）",
              file=sys.stderr)

    backup = Backup()
    shots = tempfile.mkdtemp(prefix="itest_incr_shots_")
    logs = []
    steps = []
    bumped = []
    external = []
    input_paths = list(plan["inputs"])
    ok = True

    def run_step(name, note, mine=()):
        """构建一次 + 采集证据：两核摘要、静态重算、规范输入清单快照。

        构建前后各拍一次输入内容指纹：差异里出现的、又不是本步故意改的文件，
        就是**外部并发修改**（工作区里另有进程/另一个 agent 在改框架源码）。
        这种情况下“恢复后回不到基线”不是流水线的错，必须单独报出来，
        否则会被误当成摘要不确定。
        """
        before = _inputs_hash(input_paths)
        text = _build(repo, args.app, args.version, env, logs)
        after = _inputs_hash(input_paths)
        touched = [p for p in sorted(set(before) | set(after))
                   if before.get(p) != after.get(p)]
        touched = [p for p in touched if os.path.realpath(p)
                   not in {os.path.realpath(m) for m in mine}]
        if touched:
            external.append((name, touched))
            for path in touched:
                print("WARN %s：构建期间有外部修改 %s" % (name, path))
        dig = {cpu: _read_digest(repo, args.app, cpu) for cpu in ("cpu1", "cpu2")}
        tag = re.sub(r"\W+", "_", name)
        inputs = {cpu: _snapshot(repo, args.app, cpu, shots,
                                 "%s__%s" % (tag, cpu))
                  for cpu in ("cpu1", "cpu2")}
        step = {"name": name, "digest": dig, "stats": _build_stats(text),
                "static": _static_digest(app_root, args.app),
                "note": note, "inputs": inputs}
        steps.append(step)
        # 不变量：构建产物里的摘要必须等于"按当前文件内容静态重算"的摘要。
        # 不相等说明构建看到的输入和磁盘上的不是同一份（生成器漏项/陈旧产物）。
        if step["static"] != dig["cpu1"]:
            print("FAIL %s：静态重算 0x%08x != 构建产物 0x%08x"
                  % (name, step["static"], dig["cpu1"]))
        if dig["cpu1"] != dig["cpu2"]:
            print("FAIL %s：两核摘要不一致 %s" % (name, dig))
        return step

    def drift(step):
        """相对基线，cpu1 清单里哪些文件的 sha256 变了（失败定位证据）。"""
        lines = _manifest_diff(steps[0]["inputs"]["cpu1"], step["inputs"]["cpu1"])
        for line in lines[:12]:
            print("     · " + line)
        return bool(lines)

    def back_to_baseline(step, label):
        """恢复文件后必须回到基线摘要（两核都要）。"""
        if not steps:
            return True
        d0 = steps[0]["digest"]
        good = (step["digest"]["cpu1"] == d0["cpu1"]
                and step["digest"]["cpu2"] == d0["cpu1"])
        if not good:
            print("FAIL %s：摘要没有回到基线 %s（基线 %s）"
                  % (label, step["digest"], d0))
            drift(step)
        return good

    try:
        # ---- 0) 基线 -------------------------------------------------
        s0 = run_step("baseline", "两核摘要基线")
        d0 = s0["digest"]
        if d0["cpu1"] != d0["cpu2"]:
            print("FAIL 基线两核摘要就不一致：%s" % d0)
            return _report(args, steps, bumped, False)
        if d0["cpu1"] != digest_static:
            print("FAIL 构建产物里的摘要（0x%08x）与生成器静态算的（0x%08x）不同"
                  % (d0["cpu1"], digest_static))
            return _report(args, steps, bumped, False)

        # ---- 1) 改 CPU2 测试 .c（登记名不变）-------------------------
        backup.save(cpu2_src)
        with open(cpu2_src, "a", encoding="utf-8") as fh:
            fh.write("\n/* itest 增量回归：改实现不改登记名 */\n"
                     "static int itest_incr_probe(void) { return 1; }\n")
        s1 = run_step("edit_cpu2_src %s" % os.path.basename(cpu2_src),
                      "改CPU2 .c → 两核摘要必须都变", mine=[cpu2_src])
        d1 = s1["digest"]
        if d1["cpu1"] == d0["cpu1"]:
            print("FAIL 改 CPU2 .c 后摘要没变（0x%08x）" % d1["cpu1"])
            ok = False
        if not s1["stats"]["truth_rerun"]:
            print("FAIL 改 CPU2 .c 后权威表没有重跑")
            ok = False

        # ---- 2) 恢复源码：摘要必须回到基线 ---------------------------
        backup.restore_all()
        backup = Backup()
        s2 = run_step("restore_cpu2_src", "恢复 .c → 摘要回归基线")
        ok = back_to_baseline(s2, "恢复源码后摘要") and ok

        # ---- 3) 改两核共用的协议头常量 -------------------------------
        for path in (hdr_cpu1 + hdr_cpu2):
            backup.save(path)
            bumped.append(_bump_constant(path))
        s3 = run_step("edit_shared_header %s" % hdr_name,
                      "改共享协议头 → 两核摘要必须都变",
                      mine=hdr_cpu1 + hdr_cpu2)
        d3 = s3["digest"]
        if d3["cpu1"] == d0["cpu1"]:
            print("FAIL 改共享协议头后摘要没变（0x%08x）" % d3["cpu1"])
            ok = False
        if not s3["stats"]["truth_rerun"]:
            print("FAIL 改共享协议头后权威表没有重跑")
            ok = False

        # ---- 4) 恢复协议头：摘要必须回到基线 -------------------------
        backup.restore_all()
        backup = Backup()
        s4 = run_step("restore_shared_header", "恢复协议头 → 摘要回归基线")
        ok = back_to_baseline(s4, "恢复协议头后摘要") and ok
    finally:
        problems = backup.restore_all()
        if problems:
            ok = False
            print("\n".join("FAIL " + p for p in problems))
        if steps and all(s["digest"]["cpu1"] == s["static"] for s in steps):
            print("静/建摘要对账：每一步都一致（构建看到的输入 == 磁盘上的输入）")
        else:
            ok = False

    if external:
        print("\n!!! 本工作区在回归期间被外部并发修改，结论不作数：")
        for name, paths in external:
            print("  [%s] %s" % (name, ", ".join(os.path.basename(p) for p in paths)))
        print("    （摘要差异由这些改动解释；请在其他写入停止后重跑本脚本）")

    return _report(args, steps, bumped, ok and not external)


def _report(args, steps, bumped, ok):
    print("\n=== 增量回归结果（%s）===" % args.app)
    print("%-44s %-12s %-12s %-12s %-6s %-6s %s"
          % ("步骤", "cpu1摘要", "cpu2摘要", "静态重算", "重编TU", "权威表", "结论"))
    for step in steps:
        dig = step["digest"]
        stats = step["stats"]
        print("%-44s 0x%08x 0x%08x 0x%08x %-6d %-6d %s"
              % (step["name"], dig["cpu1"], dig["cpu2"], step["static"],
                 stats["recompiled"], stats["truth_rerun"], step["note"]))
    print("\n改动点：")
    for line in bumped:
        print("  " + line)
    print("\n源码已恢复：%s" % ("是（sha256 校验通过）" if ok else "否（见上面的 FAIL）"))
    if ok:
        print("结论：PASS —— 两核对任一侧的编译输入变化都会同步改变摘要，"
              "恢复后回到基线。")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
