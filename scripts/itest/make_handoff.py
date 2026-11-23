# -*- coding: utf-8 -*-
"""把 apps/itest 打成可直接交给对端的交付包。

和旧 integrated/scripts/make_handoff.py 的区别：
  * 交付面从 integrated/（vendor + sets + core）换成 apps/itest/（framework + app）；
  * 不再做“逐文件 BSP patch 断言”——新框架的移植前置是两条平台事实
    （模块注册、板级 overlay），已写在 810-MIGRATION.md 里；
  * 仍然产出 sha256 与文件清单，方便对方核对“拿到的是同一批”。

用法：
    python scripts/itest/make_handoff.py                # 默认 --tag 今天
    python scripts/itest/make_handoff.py --tag v1 --out apps
    python scripts/itest/make_handoff.py --apps driver_test --tag driver-2026-11-16
        # 只交付 framework + driver_test（crypto_test 尚未验收时用这个）
"""
import argparse
import datetime
import hashlib
import json
import os
import sys
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SRC = os.path.join(ROOT, "apps", "itest")

# 构建产物 / 本机缓存，一律不进交付包。
EXCLUDE_DIRS = {"__pycache__", ".pytest_cache", "build", "itest_gen"}
EXCLUDE_SUFFIXES = (".pyc", ".pyo", ".o", ".obj", ".elf", ".bin", ".map")
# 顶层记录文档始终随包交付（--apps 只限定测试 app 目录）。
ALWAYS_DIRS = {"framework", "docs"}


def _iter_files(base):
    for dirpath, dirnames, filenames in os.walk(base):
        dirnames[:] = sorted(d for d in dirnames if d not in EXCLUDE_DIRS)
        for name in sorted(filenames):
            if name.endswith(EXCLUDE_SUFFIXES):
                continue
            path = os.path.join(dirpath, name)
            yield path, os.path.relpath(path, base).replace(os.sep, "/")


def _sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", default=datetime.date.today().isoformat())
    ap.add_argument("--out", default=os.path.join(ROOT, "apps"))
    ap.add_argument("--apps", default="",
                    help="只打包这些顶层 app 目录（逗号分隔）；"
                         "framework 与 itest/ 顶层文档始终包含")
    args = ap.parse_args(argv)

    if not os.path.isdir(SRC):
        print("找不到 apps/itest：%s" % SRC, file=sys.stderr)
        return 2

    os.makedirs(args.out, exist_ok=True)
    zip_path = os.path.join(args.out, "itest_handoff-%s.zip" % args.tag)

    keep_apps = {a.strip() for a in args.apps.split(",") if a.strip()}
    files = []
    for path, rel in _iter_files(SRC):
        if keep_apps:
            top = rel.split("/", 1)[0]
            # 顶层文件（README/TEST-GUIDE/...）与 framework 永远包含；
            # 其余只保留 --apps 点名的 app 目录。
            if "/" in rel and top not in ALWAYS_DIRS and top not in keep_apps:
                continue
        files.append((path, rel))
    manifest = {
        "schema": "itest-handoff/1",
        "tag": args.tag,
        "created": datetime.datetime.now().isoformat(timespec="seconds"),
        "root": "apps/itest",
        "file_count": len(files),
        "files": [{"path": rel, "sha256": _sha256(path)}
                  for path, rel in files],
    }

    with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for path, rel in files:
            zf.write(path, "apps/itest/" + rel)
        zf.writestr("apps/itest/HANDOFF-MANIFEST.json",
                    json.dumps(manifest, indent=2, ensure_ascii=False) + "\n")

    digest = _sha256(zip_path)
    with open(zip_path + ".sha256", "w", encoding="utf-8", newline="\n") as fh:
        fh.write("%s  %s\n" % (digest, os.path.basename(zip_path)))

    print("wrote %s" % zip_path)
    print("files %d  sha256 %s" % (len(files), digest))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
