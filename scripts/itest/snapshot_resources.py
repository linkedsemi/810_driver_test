#!/usr/bin/env python3
"""Snapshot the merged itest firmware's resource facts for later diff/debug.

Why: resource conflicts (DMA channel leaks, IRQ double-registration, clock
ownership) are easier to prevent when the *built* device tree, Kconfig, memory
map and test registration are archived together. This script copies those
artifacts out of a build directory (never from tmp) and writes a compact
summary that can be diffed between iterations.

Usage:
    python scripts/itest/snapshot_resources.py \
        --app-root apps/itest/driver_test \
        --out apps/itest/docs/resource-snapshot-2026-11-18

Output per core:
    cpuN/{zephyr.dts,.config,table.json,registration.json,compile_inputs.json}
    cpuN/zephyr.map.gz
    cpuN/summary.txt          (region ends, bin md5/size, dmas consumers, IRQs)
    inventory.md              (suite -> case counts from registration.json)
"""
import argparse
import gzip
import hashlib
import json
import re
import shutil
import sys
from pathlib import Path

REGION_SYMS = ("_image_ram_start", "_image_ram_end",
               "__rom_region_start", "__rom_region_end",
               "_image_ram_size", "__rom_region_size")


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def md5(path):
    h = hashlib.md5()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def parse_map(path):
    """Return {symbol: '0x...'} for the region symbols."""
    out = {}
    pat = re.compile(r"0x([0-9a-fA-F]+)\s+(" + "|".join(REGION_SYMS) + r")\s*=")
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        m = pat.search(line)
        if m and m.group(2) not in out:
            out[m.group(2)] = "0x" + m.group(1).lower()
    return out


def parse_dts(path):
    """Brace-depth DT scanner: node -> attributes (dmas/interrupts/reg/...)."""
    nodes = {}
    stack = []
    node_re = re.compile(r"^\s*(?:([A-Za-z0-9_,.@\-]+)\s*:\s*)?"
                         r"([A-Za-z0-9_,.@\-]+)\s*\{\s*$")
    attr_re = re.compile(r"^\s*([A-Za-z0-9_,.\-]+)\s*=\s*(.*);\s*$")
    for raw in path.read_text(encoding="utf-8", errors="replace").splitlines():
        line = raw.split("//")[0].rstrip()
        s = line.strip()
        if not s:
            continue
        if s in ("};", "}"):
            if stack:
                stack.pop()
            continue
        m = node_re.match(line)
        if m:
            stack.append(m.group(2) or m.group(1))
            continue
        a = attr_re.match(line)
        if a and stack:
            nodes.setdefault(stack[-1], {})[a.group(1)] = a.group(2).strip()
            continue
        if "{" in s:
            stack.append(s.split("{")[0].strip() or "?")
            continue
        if "}" in s:
            for _ in range(s.count("}")):
                if stack:
                    stack.pop()
    return nodes


def summarize_core(app_root, cpu, out_dir):
    build = app_root / "build" / cpu
    zdir = build / "zephyr"
    gen = build / "itest_gen" / app_root.name
    dst = out_dir / cpu
    dst.mkdir(parents=True, exist_ok=True)

    for src, name in [
        (zdir / "zephyr.dts", "zephyr.dts"),
        (zdir / ".config", "config.txt"),
        (gen / "table.json", "table.json"),
        (gen / cpu / "registration.json", "registration.json"),
        (gen / cpu / "compile_inputs.json", "compile_inputs.json"),
        (gen / "summary.json", "summary.json"),
    ]:
        if src.exists():
            shutil.copy2(src, dst / name)

    map_src = zdir / "zephyr.map"
    if map_src.exists():
        with open(map_src, "rb") as fin, gzip.open(dst / "zephyr.map.gz", "wb",
                                                    compresslevel=9) as fout:
            shutil.copyfileobj(fin, fout)

    lines = ["=== %s ===" % cpu]
    bins = sorted(zdir.glob("zephyr_flash_*.bin")) or sorted(zdir.glob("zephyr.bin"))
    for b in bins:
        lines.append("bin: %s  size=%d md5=%s sha256=%s"
                     % (b.name, b.stat().st_size, md5(b), sha256(b)))
    regs = parse_map(map_src) if map_src.exists() else {}
    for sym in REGION_SYMS:
        if sym in regs:
            lines.append("map: %-20s %s" % (sym, regs[sym]))

    if (zdir / "zephyr.dts").exists():
        dts = parse_dts(zdir / "zephyr.dts")
        lines.append("")
        lines.append("--- DMA consumers (dmas=) ---")
        for node, attrs in dts.items():
            if "dmas" in attrs:
                lines.append("%-28s dmas=%s  dma-names=%s  status=%s  compatible=%s"
                             % (node, attrs["dmas"], attrs.get("dma-names", "-"),
                                attrs.get("status", "-"),
                                attrs.get("compatible", "-")))
        lines.append("")
        lines.append("--- IRQ users (interrupts=) ---")
        for node, attrs in dts.items():
            if "interrupts" in attrs:
                lines.append("%-28s irq=%s  status=%s  compatible=%s"
                             % (node, attrs["interrupts"],
                                attrs.get("status", "okay"),
                                attrs.get("compatible", "-")))
        lines.append("")
        lines.append("--- flash partitions ---")
        for node, attrs in dts.items():
            if "partition" in node and "reg" in attrs:
                lines.append("%-28s label=%s  reg=%s  status=%s"
                             % (node, attrs.get("label", "-"), attrs["reg"],
                                attrs.get("status", "-")))

    (dst / "summary.txt").write_text("\n".join(lines) + "\n",
                                     encoding="utf-8", newline="\n")
    return dst


def write_inventory(app_root, out_dir):
    rows = []
    for cpu in ("cpu1", "cpu2"):
        reg = out_dir / cpu / "registration.json"
        if not reg.exists():
            rows.append((cpu, {}, 0))
            continue
        suites = json.loads(reg.read_text(encoding="utf-8")).get("suites", {})
        total = sum(len(v) for v in suites.values())
        rows.append((cpu, suites, total))

    lines = ["# Test inventory (%s)" % app_root.name, "",
             "Source: build/<cpu>/itest_gen/<app>/<cpu>/registration.json",
             "Authoritative case list: use framework/tools/itest_pkg/emit_manifest.py", ""]
    for cpu, suites, total in rows:
        lines.append("## %s — %d suites / %d cases" % (cpu, len(suites), total))
        lines.append("")
        lines.append("| suite | cases |")
        lines.append("|---|---:|")
        for name in sorted(suites):
            lines.append("| `%s` | %d |" % (name, len(suites[name])))
        lines.append("")
    (out_dir / "inventory.md").write_text("\n".join(lines) + "\n",
                                         encoding="utf-8", newline="\n")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--app-root", default="apps/itest/driver_test")
    ap.add_argument("--out", required=True)
    args = ap.parse_args(argv)

    app_root = Path(args.app_root).resolve()
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    for cpu in ("cpu1", "cpu2"):
        if not (app_root / "build" / cpu / "zephyr").is_dir():
            sys.exit("ERROR: %s not built (missing %s)" %
                     (cpu, app_root / "build" / cpu / "zephyr"))
        summarize_core(app_root, cpu, out_dir)
        print("[snapshot] %s done" % cpu)
    write_inventory(app_root, out_dir)
    print("[snapshot] -> %s" % out_dir)


if __name__ == "__main__":
    main()
