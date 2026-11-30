# -*- coding: utf-8 -*-
"""把 apps/itest 打成可直接交给对端的交付包。

和旧 integrated/scripts/make_handoff.py 的区别：
  * 交付面从 integrated/（vendor + sets + core）换成 apps/itest/（framework + app）；
  * 不再做“逐文件 BSP patch 断言”——新框架的移植前置是两条平台事实
    （模块注册、板级 overlay），已写在 810-MIGRATION.md 里；
  * 仍然产出 sha256 与文件清单，方便对方核对“拿到的是同一批”。

版本管理（2026-11-27 起，见 apps/itest/framework/docs/RELEASE.md）：
  * 包名默认 `itest_handoff-v<VERSION>-<date>.zip`，版本读 `apps/itest/VERSION`；
  * HANDOFF-MANIFEST.json 增加 version / git_commit / git_dirty / suite_counts；
    suite_counts 额外带每核 registration_origin / registration_sha256。
  * 文本文件在打包时**脱敏**（本机绝对路径 / 用户名 → `<repo>` / `<user>`），
    打包后自检：命中脱敏前模式或用户名即报错退出（防复发）。
    注意：manifest 的 files[].sha256 是**脱敏后（交付态）**字节的 sha。

不入交付包的（2026-11-27）：
  * 构建产物 / 本机缓存：build/、itest_gen/、__pycache__、*.o/.elf/.bin/.map、*.map.gz；
  * 历史归档：docs/archive/**（含成员头带本机用户名的 tar，仅在仓库内保留）。

用法：
    python scripts/itest/make_handoff.py                # 默认 tag = v<VERSION>-<今天>
    python scripts/itest/make_handoff.py --tag v1 --out apps
    python scripts/itest/make_handoff.py --apps driver_test --tag driver-2026-11-16
    python scripts/itest/make_handoff.py \
        --registration cpu1=<build>/itest_gen/driver_test/cpu1/registration.json \
        --registration cpu2=<build>/itest_gen/driver_test/cpu2/registration.json
"""
import argparse
import datetime
import hashlib
import json
import os
import subprocess
import sys
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SRC = os.path.join(ROOT, "apps", "itest")
VERSION_PATH = os.path.join(SRC, "VERSION")

# 构建产物 / 本机缓存，一律不进交付包。
EXCLUDE_DIRS = {"__pycache__", ".pytest_cache", "build", "itest_gen"}
EXCLUDE_SUFFIXES = (".pyc", ".pyo", ".o", ".obj", ".elf", ".bin", ".map", ".map.gz")
# 历史归档不进交付包（内含成员头带本机用户名的 tar）；只在仓库内保留。
EXCLUDE_REL_PREFIXES = ("docs/archive/",)
# 顶层记录文档始终随包交付（--apps 只限定测试 app 目录）。
ALWAYS_DIRS = {"framework", "docs"}

# 脱敏表：本机绝对路径 / 用户名 -> 占位符（顺序敏感：先长后短）。
_SANITIZE = (
    ("D:\\zephyr4_0", "<repo>"),
    ("d:\\zephyr4_0", "<repo>"),
    ("D:/zephyr4_0", "<repo>"),
    ("d:/zephyr4_0", "<repo>"),
    ("C:\\Users\\26502", "<user>"),
    ("c:\\Users\\26502", "<user>"),
    ("C:/Users/26502", "<user>"),
    ("c:/Users/26502", "<user>"),
)
# 自检：含任一模式（已脱敏后不应再出现）即报错。
_FORBIDDEN = [a for a, _ in _SANITIZE] + ["C:\\Users\\", "C:/Users/"]
_USER_TOKEN = "26502"
_ENCODING = "utf-8"


def _is_excluded_rel(rel):
    for pref in EXCLUDE_REL_PREFIXES:
        if rel.startswith(pref):
            return True
    return False


def _iter_files(base):
    for dirpath, dirnames, filenames in os.walk(base):
        dirnames[:] = sorted(d for d in dirnames if d not in EXCLUDE_DIRS)
        for name in sorted(filenames):
            if name.endswith(EXCLUDE_SUFFIXES):
                continue
            path = os.path.join(dirpath, name)
            rel = os.path.relpath(path, base).replace(os.sep, "/")
            if _is_excluded_rel(rel):
                continue
            yield path, rel


def _sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def _sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def _sanitize_text(data):
    """Return (bytes, was_text). Text files get path/user tokens replaced."""
    try:
        text = data.decode(_ENCODING)
    except UnicodeDecodeError:
        return data, False
    if "\x00" in text:
        return data, False
    for a, b in _SANITIZE:
        text = text.replace(a, b)
    # 交付态统一 LF：下游在 Linux 下 diff/脚本不受 CRLF 干扰（M4）。
    text = text.replace("\r\n", "\n")
    return text.encode(_ENCODING), True


def _sanitize_str(s):
    for a, b in _SANITIZE:
        s = s.replace(a, b)
    return s


def _read_version():
    try:
        with open(VERSION_PATH, "r", encoding="utf-8") as fh:
            value = fh.read().strip()
        return value or None
    except OSError:
        return None


def _git(args):
    """Run a read-only git query against the ROOT tree; never mutates anything."""
    try:
        out = subprocess.run(
            ["git", "-C", ROOT] + args,
            capture_output=True, text=True, timeout=20,
        )
        if out.returncode != 0:
            return None
        return out.stdout
    except (OSError, subprocess.TimeoutExpired):
        return None


def _git_identity():
    commit = _git(["rev-parse", "HEAD"])
    commit = commit.strip() if commit else None
    status = _git(["status", "--porcelain"])
    dirty = None if status is None else bool(status.strip())
    return commit, dirty


def _suite_counts(specs):
    """specs = ["cpu1=<registration.json>", ...]
    -> {"cpu1": {"suites": N, "cases": M, "registration_origin": ..., "registration_sha256": ...}}"""
    counts = {}
    for spec in specs:
        if "=" not in spec:
            print("bad --registration (expect cpu=path): %s" % spec, file=sys.stderr)
            return None
        core, path = spec.split("=", 1)
        try:
            with open(path, "r", encoding="utf-8") as fh:
                data = json.load(fh)
        except (OSError, ValueError) as exc:
            print("cannot read registration %s: %s" % (path, exc), file=sys.stderr)
            return None
        counts[core] = {
            "suites": data.get("suite_total"),
            "cases": data.get("test_total"),
            "registration_origin": _sanitize_str(os.path.abspath(path).replace(os.sep, "/")),
            "registration_sha256": _sha256(path),
        }
    return counts or None


def _case_sets(specs):
    """Per-core suite -> [case names] from registration.json (itest-manifest/1).

    Downstream sync tools compare case names, not just directory names; without
    this map a case added/removed inside an existing suite is invisible.
    """
    cores = {}
    for spec in specs:
        if "=" not in spec:
            continue
        core, path = spec.split("=", 1)
        try:
            with open(path, "r", encoding="utf-8") as fh:
                data = json.load(fh)
        except (OSError, ValueError):
            continue
        cores[core] = data.get("suites") or {}
    return cores or None


def _scan_zip_for_leaks(zip_path):
    """Return list of (entry, pattern) leaks found in the built zip."""
    leaks = []
    with zipfile.ZipFile(zip_path) as zf:
        for name in zf.namelist():
            data = zf.read(name)
            try:
                text = data.decode(_ENCODING)
            except UnicodeDecodeError:
                text = None
            hay_text = text if text is not None else ""
            # bytes-level scan also (covers binary with embedded strings)
            hay_bytes = data
            for pat in _FORBIDDEN:
                if pat in hay_text or pat.encode(_ENCODING) in hay_bytes:
                    leaks.append((name, pat))
                    break
            else:
                if _USER_TOKEN in hay_text or _USER_TOKEN.encode(_ENCODING) in hay_bytes:
                    leaks.append((name, _USER_TOKEN))
    return leaks


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", default=None,
                    help="覆盖包名 tag；缺省 = v<VERSION>-<今天>")
    ap.add_argument("--out", default=os.path.join(ROOT, "apps"))
    ap.add_argument("--apps", default="",
                    help="只打包这些顶层 app 目录（逗号分隔）；"
                         "framework 与 itest/ 顶层文档始终包含")
    ap.add_argument("--registration", action="append", default=[],
                    help="cpuN=<registration.json>；重复给出两核，用于 suite_counts")
    args = ap.parse_args(argv)

    if not os.path.isdir(SRC):
        print("找不到 apps/itest：%s" % SRC, file=sys.stderr)
        return 2

    version = _read_version()
    date = datetime.date.today().isoformat()
    tag = args.tag if args.tag else ("v%s-%s" % (version, date) if version else date)

    git_commit, git_dirty = _git_identity()
    suite_counts = _suite_counts(args.registration)
    case_sets = _case_sets(args.registration)

    not_verified = []
    if version is None:
        not_verified.append("version")
    if git_commit is None:
        not_verified.append("git_commit")
    if git_dirty is None:
        not_verified.append("git_dirty")
    if suite_counts is None:
        not_verified.append("suite_counts")
    if case_sets is None:
        not_verified.append("itest_manifest")

    os.makedirs(args.out, exist_ok=True)
    zip_path = os.path.join(args.out, "itest_handoff-%s.zip" % tag)

    keep_apps = {a.strip() for a in args.apps.split(",") if a.strip()}

    # 先收集并脱敏（文本文件），manifest 的 sha 记交付态字节。
    entries = []  # (rel, stored_bytes)
    for path, rel in _iter_files(SRC):
        if keep_apps:
            top = rel.split("/", 1)[0]
            if "/" in rel and top not in ALWAYS_DIRS and top not in keep_apps:
                continue
        with open(path, "rb") as fh:
            data = fh.read()
        data, _ = _sanitize_text(data)
        entries.append((rel, data))

    manifest = {
        "schema": "itest-handoff/1",
        "version": version,
        "tag": tag,
        "created": datetime.datetime.now().isoformat(timespec="seconds"),
        "git_commit": git_commit,
        "git_dirty": git_dirty,
        "suite_counts": suite_counts,
        "itest_manifest": {
            "schema": "itest-manifest/1",
            "cores": case_sets,
        },
        "not_verified": not_verified,
        "root": "apps/itest",
        "file_count": len(entries),
        "excluded": ["build/", "itest_gen/", "__pycache__", "*.map.gz", "docs/archive/**"],
        "files": [{"path": rel, "sha256": _sha256_bytes(data)}
                  for rel, data in entries],
    }
    manifest_bytes = (json.dumps(manifest, indent=2, ensure_ascii=False) + "\n").encode("utf-8")

    with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for rel, data in entries:
            zf.writestr("apps/itest/" + rel, data)
        zf.writestr("apps/itest/HANDOFF-MANIFEST.json", manifest_bytes)

    # 出厂自检：不得残留本机绝对路径 / 用户名。
    leaks = _scan_zip_for_leaks(zip_path)
    if leaks:
        try:
            os.remove(zip_path)
        except OSError:
            pass
        print("SANITIZE CHECK FAILED: leaks in %d entr(ies):" % len(leaks), file=sys.stderr)
        for name, pat in leaks[:20]:
            print("  %s -> %r" % (name, pat), file=sys.stderr)
        return 3

    digest = _sha256(zip_path)
    with open(zip_path + ".sha256", "w", encoding="utf-8", newline="\n") as fh:
        fh.write("%s  %s\n" % (digest, os.path.basename(zip_path)))

    print("wrote %s" % zip_path)
    print("version %s  git %s%s" % (
        version, git_commit,
        " (dirty)" if git_dirty else (" (clean)" if git_dirty is False else "")))
    print("suite_counts %s" % json.dumps(suite_counts, ensure_ascii=False))
    print("files %d  sha256 %s" % (len(entries), digest))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
