#!/usr/bin/env python3
"""perf_test 双核性能回归入口（cpu1 OTBN + TRNG；cpu2 硬件加密 + DMA + Flash）。

判定（本项目专属，与 app_iwdg_cpu2_test 同型）：
    case PASS = 两核各自 ZT_BOOT + 至少 1 个测试项 + 全部项 PASS +
                PROJECT EXECUTION SUCCESSFUL
cpu1(TGT) 运行 perf_otbn_crypto / perf_otbn_ecdsa / perf_trng；
cpu2(CTRL) 运行 perf_crypto / perf_dma / perf_flash*（各自 ztest 流）。
两核测试项结构上不同名（被测对象不同）——这是与通用双核判据的有意偏离，
与 app_iwdg_cpu2_test / i3c_dualcore_test 同源，见 SPEC_REFERENCE §6.2.4。

性能数值以 `PERF <module> | <op> | ...` 行输出；速率不设硬门限，
功能通路仍由各套件的 zassert 守住。

归档：reports/<YYYY-MM-DD>-<idx>/<driver>_<case>/<driver>_report.{md,json}
"""

import argparse
import os
import re
import subprocess
import sys
import threading
import time
from datetime import datetime
from pathlib import Path

import serial

sys.stdout.reconfigure(encoding="utf-8", errors="replace")

SAMPLE_ROOT = Path(__file__).resolve().parents[1]
REPORTS_ROOT = SAMPLE_ROOT.parents[1] / "reports"

sys.path.insert(0, str(REPORTS_ROOT.parent / "common"))
from ztest_report import parse_ztest  # noqa: E402
import process  # noqa: E402  —— L2（归档 → 判定 → 报告）
import acquire  # noqa: E402  —— L1（构建/烧录/采集/落归档）
from report_dir import allocate_session_dir  # noqa: E402
from judge import (REPORT_TABLE_HEADER, REPORT_TABLE_SEP,  # noqa: E402
                   format_report_header, has_evidence, md_table_row,
                   result_text, truncation_evidence)

DRIVER_NAME = "perf_test"
REPORT_BASE = f"{DRIVER_NAME}_report"

CTRL_BANNERS = ("CPU2 PERF_PEER",)
TGT_BANNERS = ("CPU1 PERF",)

FLASH_SCRIPT = REPORTS_ROOT.parent / "scripts" / "flash_program.py"
XIP_ADDR_TGT = "0x08000000"
XIP_ADDR_CTRL = "0x08100000"


def read_case_meta(case_dir):
    """Per-case run mode.  `mode.single` = 1os cpu1 only; `mode.xip` = flash
    boot instead of GDB load; `board` holds the single-core board string."""
    board_file = case_dir / "board"
    board = board_file.read_text(encoding="utf-8").strip() if board_file.exists() else ""
    return {
        "single": (case_dir / "mode.single").exists(),
        "xip": (case_dir / "mode.xip").exists(),
        "board": board,
    }

# cpu1 = OTBN crypto (mbedtls OTBN ALT) + TRNG.
# Link order = SORT_BY_NAME over z_ztest_unit_test__<suite>__<test>:
#   perf_otbn_crypto (7) -> perf_otbn_ecdsa (2) -> perf_trng (2).
TGT_TEST_NAMES = [
    "rsa2048_modexp",
    "sha256_otbn", "sha256_otbn_unaligned",
    "sha512_otbn", "sha512_otbn_unaligned",
    "sm3_otbn", "sm3_otbn_unaligned",
    "otbn_ecdsa_p256", "otbn_sm2",
    "trng0_throughput", "trng1_throughput",
]
# cpu2 = hardware crypto (mbedtls hardware ALT) + DMA + flash qspi/spi.
# Link order = SORT_BY_NAME over z_ztest_unit_test__<suite>__<test>:
#   perf_crypto (11) -> perf_dma (1) -> perf_flash (6)
#   -> perf_flash_qspi1 (3) -> perf_flash_qspi2 (5) -> perf_flash_spi (5).
CTRL_TEST_NAMES = [
    "aes128_cbc", "aes128_ctr", "aes128_ecb",
    "sha256", "sha256_unaligned",
    "sha512", "sha512_unaligned",
    "sm3", "sm3_unaligned",
    "sm4_ctr", "sm4_ecb",
    "mem2mem",
    "flash1_erase", "flash1_read", "flash1_write",
    "flash2_erase", "flash2_read", "flash2_write",
    "flash1_erase_sector", "flash1_read_sweep", "flash1_write_page",
    "flash2_erase_sector", "flash2_read_aligned_sweep",
    "flash2_read_unaligned_sweep", "flash2_write_aligned_page",
    "flash2_write_unaligned_page",
    "spif_erase_sector", "spif_read_aligned_sweep",
    "spif_read_unaligned_sweep", "spif_write_aligned_page",
    "spif_write_unaligned_page",
]

CORE_PREFIX = {"CTRL": "cpu2::", "TGT": "cpu1::"}

# cpu2 does not print test data locally: its lines arrive on cpu1's console
# with this envelope (see cpu1_perf_test/src/perf_telemetry.c).
CTRL_RELAY_PREFIX = "PERF_TEST:CTRL:"


def split_ctrl_relay(lines_by_core):
    """Move relayed cpu2 lines from the cpu1 stream back to the CTRL stream.

    The framework's own split_relay_lines assumes CTRL is the primary serial
    outlet; this project is the opposite way round, so do the split here.
    """
    ctrl = list(lines_by_core.get("CTRL") or [])
    tgt = []
    for ln in lines_by_core.get("TGT") or []:
        s = str(ln)
        idx = s.find(CTRL_RELAY_PREFIX)
        if idx >= 0:
            ctrl.append(s[:idx] + s[idx + len(CTRL_RELAY_PREFIX):])
        else:
            tgt.append(ln)
    return {"CTRL": ctrl, "TGT": tgt}


# --- PERF lines -> report "实测" column -------------------------------------
# The firmware prints rates with printk (not ZT_INFO), so parse_ztest cannot
# attach them to a test item.  Extract them here and merge into the report's
# per-item info dict, keyed by the test name.
_PERF_RE = re.compile(
    r"PERF\s+(\w+)\s*\|\s*([A-Za-z0-9_]+)\s*\|\s*(.*)$")


def _perf_test_name(module, op):
    if module == "flash":
        return op.replace("qspi1_", "flash1_").replace("qspi2_", "flash2_")
    if module == "trng":
        return {"trng0_apb": "trng0_throughput",
                "trng1_dw": "trng1_throughput"}.get(op, op)
    return op


def perf_infos(lines, core):
    out = {}
    for ln in lines or []:
        m = _PERF_RE.search(str(ln))
        if not m:
            continue
        module, op, rest = m.group(1), m.group(2), m.group(3)
        fields = {}
        for part in rest.split("|"):
            part = part.strip()
            if "=" in part:
                key, val = part.split("=", 1)
                fields[key.strip()] = val.strip()
        entry = out.setdefault(f"{core}::{_perf_test_name(module, op)}", {})
        if "bytes" in fields and "MB/s" in fields:
            # Stepped matrix lines carry `step=`: one row keeps all hash
            # points instead of overwriting mb_s_<total>k.
            key = "step" if "step" in fields else "bytes"
            try:
                kb = int(fields[key]) // 1024
            except ValueError:
                kb = 0
            entry[f"mb_s_{'step' if key == 'step' else ''}{kb}k"] = fields["MB/s"]
        if "ops/s" in fields:
            entry["ops_s"] = fields["ops/s"]
    return out


def log(msg):
    print(msg, flush=True)


def evaluate(case_name, ctrl_lines, tgt_lines):
    ctrl = parse_ztest(ctrl_lines, ctrl_banners=CTRL_BANNERS,
                       tgt_banners=TGT_BANNERS)
    tgt = parse_ztest(tgt_lines, ctrl_banners=CTRL_BANNERS,
                      tgt_banners=TGT_BANNERS)

    items = []
    for name, v in sorted(ctrl["tests"].items()):
        items.append({"name": f"cpu2::{name}", "result": v.get("result"),
                      "reason": v.get("reason", "")})
    for name, v in sorted(tgt["tests"].items()):
        items.append({"name": f"cpu1::{name}", "result": v.get("result"),
                      "reason": v.get("reason", "")})

    core_items = {"CTRL": [i for i in items if i["name"].startswith("cpu2::")],
                  "TGT": [i for i in items if i["name"].startswith("cpu1::")]}

    ctrl_ok = (ctrl["boot_seen"] and ctrl["execution"] == "SUCCESSFUL"
               and has_evidence(core_items["CTRL"])
               and all(i["result"] == "PASS" for i in core_items["CTRL"]))
    tgt_ok = (tgt["boot_seen"] and tgt["execution"] == "SUCCESSFUL"
              and has_evidence(core_items["TGT"])
              and all(i["result"] == "PASS" for i in core_items["TGT"]))

    if not ctrl["boot_seen"]:
        items.append({"name": "cpu2::boot", "result": "FAIL",
                      "reason": "未收到 ZT_BOOT（load 后无日志 / 固件未跑）"})
    elif not has_evidence(core_items["CTRL"]):
        items.append({"name": "cpu2::evidence", "result": "FAIL",
                      "reason": "零证据：cpu2 没有任何测试项"})
    if not tgt["boot_seen"]:
        items.append({"name": "cpu1::boot", "result": "FAIL",
                      "reason": "未收到 ZT_BOOT（load 后无日志 / 固件未跑）"})
    elif not has_evidence(core_items["TGT"]):
        items.append({"name": "cpu1::evidence", "result": "FAIL",
                      "reason": "零证据：cpu1 没有任何测试项"})

    # F1 truncation acceptance: a window that ends after every declared item
    # has a definite result (but before the closing marker) is not a failure.
    ctrl_trunc = tgt_trunc = False
    for core, declared, boot, execution in (
            ("CTRL", CTRL_TEST_NAMES, ctrl["boot_seen"], ctrl["execution"]),
            ("TGT", TGT_TEST_NAMES, tgt["boot_seen"], tgt["execution"])):
        prefix = CORE_PREFIX[core]
        status = {i["name"][len(prefix):]: i["result"]
                  for i in core_items[core]}
        ev_ok, _missing = truncation_evidence(execution, declared, status)
        trunc = (ev_ok and boot and bool(core_items[core])
                 and all(i["result"] == "PASS" for i in core_items[core]))
        if core == "CTRL":
            ctrl_trunc = trunc
        else:
            tgt_trunc = trunc

    if ctrl_trunc:
        ctrl_ok = True
    if tgt_trunc:
        tgt_ok = True

    infos = {**{f"cpu2::{k}": v for k, v in ctrl["infos"].items()},
             **{f"cpu1::{k}": v for k, v in tgt["infos"].items()}}
    for key, val in {**perf_infos(ctrl_lines, "cpu2"),
                     **perf_infos(tgt_lines, "cpu1")}.items():
        infos.setdefault(key, {}).update(val)

    return {
        "case": case_name,
        "result": "PASS" if (ctrl_ok and tgt_ok) else "FAIL",
        "ctrl_execution": ("TRUNCATED_AFTER_ALL_ITEMS" if ctrl_trunc
                           else (ctrl["execution"] or "UNKNOWN")),
        "tgt_execution": ("TRUNCATED_AFTER_ALL_ITEMS" if tgt_trunc
                          else (tgt["execution"] or "UNKNOWN")),
        "items": items,
        "infos": infos,
    }


def evaluate_single(case_name, tgt_lines, board):
    """Single-core (1os cpu1) counterpart of evaluate()."""
    tgt = parse_ztest(tgt_lines, ctrl_banners=CTRL_BANNERS,
                      tgt_banners=TGT_BANNERS)

    items = [{"name": f"cpu1::{name}", "result": v.get("result"),
              "reason": v.get("reason", "")}
             for name, v in sorted(tgt["tests"].items())]

    ok = (tgt["boot_seen"] and tgt["execution"] == "SUCCESSFUL"
          and bool(items) and all(i["result"] == "PASS" for i in items))

    if not tgt["boot_seen"]:
        items.append({"name": "cpu1::boot", "result": "FAIL",
                      "reason": "未收到 ZT_BOOT（load 后无日志 / 固件未跑）"})
        ok = False
    elif not items:
        items.append({"name": "cpu1::evidence", "result": "FAIL",
                      "reason": "零证据：没有任何测试项"})
        ok = False

    infos = {f"cpu1::{k}": v for k, v in tgt["infos"].items()}
    infos.update(perf_infos(tgt_lines, "cpu1"))

    return {
        "case": case_name,
        "result": "PASS" if ok else "FAIL",
        "tgt_execution": tgt["execution"] or "UNKNOWN",
        "items": items,
        "infos": infos,
        "board": board,
    }


def _scored_items(items):
    return [it for it in items if not str(it.get("name", "")).startswith("run::")]


def print_report(results):
    print("\n--- perf_test 双核测试结果 ---")
    for r in results:
        items = r.get("items", [])
        scored = _scored_items(items)
        passed = sum(1 for i in scored if i.get("result") == "PASS")
        print(f"## {r['case']}: {r['result']} ({passed}/{len(scored)}) "
              f"[CTRL(cpu2)={r.get('ctrl_execution')}, "
              f"TGT(cpu1)={r.get('tgt_execution')}]")
        for it in items:
            extra = f"  reason: {it['reason']}" if it.get("reason") else ""
            print(f"  {it['name']:<44} {it.get('result')}{extra}")


def write_markdown_report(cdir, result):
    base = cdir / f"{REPORT_BASE}.md"
    items = result.get("items", [])
    scored = _scored_items(items)
    passed = sum(1 for it in scored if it.get("result") == "PASS")
    status = result.get("result") or "FAIL"
    core_exec = ", ".join(
        f"{k.upper()}={result[k]}"
        for k in ("ctrl_execution", "tgt_execution") if result.get(k))
    lines = [
        f"# {DRIVER_NAME} 测试报告",
        "",
        *format_report_header(
            DRIVER_NAME, result.get("case", ""),
            result.get("board") or "lsqsh_evb@2os（cpu1 / cpu2）",
            date=datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
            env="无外部接线（TRNG/crypto/DMA/flash 片内或板载）",
            # The dual-core judge returns ctrl_execution/tgt_execution, not
            # "execution"; omitting the field avoids a misleading
            # "执行标记: UNKNOWN".  The real values are in the next line.
            mem_line="内存兜底: 不适用（本工程无内存兜底）",
            result=f"{status} ({passed}/{len(scored)})"),
        *([f"- 核执行标记: {core_exec}"] if core_exec else []),
        "",
        "## 测试项结果",
        "",
        REPORT_TABLE_HEADER,
        REPORT_TABLE_SEP,
    ]
    infos = result.get("infos", {})
    for it in items:
        name = it.get("name", "?")
        kv = infos.get(name) or infos.get(
            name.replace("cpu2::", "").replace("cpu1::", ""))
        actual = ", ".join(f"{k}={v}" for k, v in kv.items()) if kv else "-"
        lines.append(md_table_row([
            name, result_text(it.get("result", "?")), "token",
            "-", actual, it.get("reason", "")]))
    lines.append("")
    lines.append(f"## 汇总\n\nOVERALL: {status}\n")
    base.write_text("\n".join(lines), encoding="utf-8")
    return base


def l2_spec(facts=None, board=None, single=False):
    def _judge(ci):
        if single:
            result = evaluate_single(ci.case, ci.lines.get("TGT", []), board)
        else:
            result = evaluate(ci.case, ci.lines["CTRL"], ci.lines["TGT"])
            result["board"] = board
        if ci.facts.get("timed_out"):
            result["items"].append({
                "name": "run::timeout", "result": "NOTE",
                "reason": f"case_timeout={ci.facts.get('case_timeout')}s "
                          "到点截断（非失败）"})
        return result

    return process.ProcessSpec(
        project=DRIVER_NAME, driver=DRIVER_NAME, report_base=REPORT_BASE,
        judge=_judge,
        render_md=lambda jl, cdir: write_markdown_report(cdir, jl[0]),
        console=lambda jl: print_report(jl),
    )


def _open_capture(uarts):
    """Open the given UARTs and accumulate decoded lines in the background.

    Capture starts before XIP flashing so the boot banner and ZT_BOOT are not
    missed when the programmer resets the board at the end of its session.
    """
    sers = {}
    for name in uarts:
        if not name:
            continue
        try:
            sers[name] = serial.Serial(name, 115200, timeout=0.1)
        except Exception as exc:
            log(f"[run] WARNING: cannot open {name}: {exc}")
    out = {name: [] for name in sers}
    stop = threading.Event()

    def reader(ser, buf):
        while not stop.is_set():
            try:
                raw = ser.readline()
            except Exception:
                break
            if raw:
                buf.append(raw.decode("utf-8", errors="replace")
                           .rstrip("\r\n"))

    for name, ser in sers.items():
        threading.Thread(target=reader, args=(ser, out[name]),
                         daemon=True).start()
    return sers, out, stop


def _close_capture(sers, stop):
    stop.set()
    for ser in sers.values():
        try:
            ser.close()
        except Exception:
            pass


def _wait_for(out, needed, timeout):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if all(any(marker in ln for ln in out.get(port, []))
               for port, marker in needed.items()):
            return True
        time.sleep(0.2)
    return False


def flash_xip(bins, timeout=600):
    """Program one or both XIP images in a single session and boot them.

    DebugServer must not be connected while the flash programmer owns the
    CKLink; --kill-debugserver does that for us.
    """
    cmd = [sys.executable, str(FLASH_SCRIPT), "--erase", "0",
           "--kill-debugserver", "--verify", "--raw"]
    for path, addr in bins:
        cmd += ["--bin", f"{Path(path).as_posix()}@{addr}"]
    cmd += ["--reset-and-run"]
    log("[run] XIP flash: " + " ".join(cmd))
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True,
                              timeout=timeout)
    except subprocess.TimeoutExpired:
        return False, "flash timeout"
    if proc.returncode != 0:
        return False, ((proc.stdout or "")[-2000:]
                       + (proc.stderr or "")[-2000:])
    return True, proc.stdout or ""


def _first_bin(build_dir, patterns, exclude=()):
    d = Path(build_dir) / "zephyr"
    for pat in patterns:
        cands = [p for p in sorted(d.glob(pat))
                 if not any(x in p.name for x in exclude)]
        if cands:
            return cands[-1]
    return None


def _single_spec(case_dir, board, args, session):
    return acquire.PortsDictSpec(
        driver=DRIVER_NAME, root=SAMPLE_ROOT, tests_dir=SAMPLE_ROOT / "tests",
        case=case_dir.name, board=board, tgt_uart=args.tgt_uart,
        timeout=args.case_timeout, skip_build=args.skip_build,
        archive=not args.no_archive, session=session, script=__file__,
        target_rom_start="0x10000000",
        src_dir="cpu1_perf_test", build_subdir="", build_progress="auto",
        build_timeout=900, build_conf=True,
        driver_kind="watch", hold_cpu2=False, stall_s=300,
        retry_on_no_boot=True, tgt_banners=TGT_BANNERS)


def run_single_ram(case_dir, board, args, session):
    """1os cpu1 case: west build + GDB load + single-UART capture."""
    spec = _single_spec(case_dir, board, args, session)
    acq = acquire.ports_dict_case(spec, case_dir.name)
    if not acq.ok:
        log(f"[run] ERROR: {acq.err}")
    return acq


def run_single_xip(case_dir, board, args, session):
    """1os cpu1 case: flash the XIP image, reset, capture one UART."""
    spec = _single_spec(case_dir, board, args, session)
    if not args.skip_build:
        ok, err = acquire.west_build(spec, case_dir.name)
        if not ok:
            log(f"[run] ERROR: build failed: {err}")
            return None

    binpath = _first_bin(case_dir / "build",
                         ["zephyr_flash_bram_xip_*.bin",
                          "zephyr_flash_*.bin", "zephyr.bin"])
    if binpath is None:
        log("[run] ERROR: XIP bin not found under build/zephyr")
        return None

    sers, out, stop = _open_capture([args.tgt_uart])
    try:
        ok, msg = flash_xip([(binpath, XIP_ADDR_TGT)])
        if not ok:
            log(f"[run] ERROR: flash failed: {msg}")
            return None
        if not _wait_for(out, {args.tgt_uart: "PROJECT EXECUTION"},
                         args.case_timeout):
            log(f"[run] WARNING: no PROJECT EXECUTION within "
                f"{args.case_timeout}s")
    finally:
        _close_capture(sers, stop)

    lines = {"TGT": out.get(args.tgt_uart, [])}
    acquire.archive(session, DRIVER_NAME, case_dir.name, lines,
                    board=board, ports={"TGT": args.tgt_uart},
                    timeout=args.case_timeout, script=__file__)
    return acquire.Acquired(ok=True, lines=lines, session=session)


def run_dual_xip(case_dir, board, args, session):
    """case_default: cpu1 XIP image + cpu2 RAM image, both flashed once."""
    bash = acquire.find_git_bash("filtered")
    if not args.skip_build:
        try:
            acquire.build_via_test_sh_raise(case_dir, bash)
        except RuntimeError as exc:
            log(f"[run] ERROR: build failed: {exc}")
            return None

    tgt_bin = _first_bin(case_dir / "build" / "target",
                         ["zephyr_flash_bram_xip_*.bin"])
    ctrl_bin = _first_bin(case_dir / "build" / "controller",
                          ["zephyr_flash_*.bin"], exclude=("bram_xip",))
    if tgt_bin is None or ctrl_bin is None:
        log("[run] ERROR: XIP bins not found "
            f"(cpu1={tgt_bin}, cpu2={ctrl_bin})")
        return None

    sers, out, stop = _open_capture([args.tgt_uart, args.ctrl_uart])
    try:
        ok, msg = flash_xip([(tgt_bin, XIP_ADDR_TGT),
                             (ctrl_bin, XIP_ADDR_CTRL)])
        if not ok:
            log(f"[run] ERROR: flash failed: {msg}")
            return None
        if not _wait_for(out, {args.tgt_uart: "PROJECT EXECUTION",
                               args.ctrl_uart: "PROJECT EXECUTION"},
                         args.case_timeout):
            log(f"[run] WARNING: execution marker missing within "
                f"{args.case_timeout}s")
    finally:
        _close_capture(sers, stop)

    lines = {"TGT": out.get(args.tgt_uart, []),
             "CTRL": out.get(args.ctrl_uart, [])}
    acquire.archive(session, DRIVER_NAME, case_dir.name, lines,
                    board=board,
                    ports={"TGT": args.tgt_uart, "CTRL": args.ctrl_uart},
                    timeout=args.case_timeout, script=__file__)
    return acquire.Acquired(ok=True, lines=lines, session=session)


def main():
    ap = argparse.ArgumentParser(description="perf_test dual-core runner")
    ap.add_argument("--case", default="case_default")
    ap.add_argument("--ctrl-uart", default=None, help="cpu2 控制台（uart5）")
    ap.add_argument("--tgt-uart", default=None, help="cpu1 控制台（uart1）")
    ap.add_argument("--session-dir", default=None)
    ap.add_argument("--skip-build", action="store_true")
    ap.add_argument("--no-archive", action="store_true")
    ap.add_argument("--build-only", action="store_true")
    ap.add_argument("--case-timeout", type=int, default=180)
    args = ap.parse_args()

    tgt_uart = args.tgt_uart or os.environ.get("I3C_TGT_UART")
    ctrl_uart = args.ctrl_uart or os.environ.get("I3C_CTRL_UART")
    if not tgt_uart:
        tgt_uart = acquire.find_tgt_uart()
    args.tgt_uart = tgt_uart
    args.ctrl_uart = ctrl_uart

    case_dir = SAMPLE_ROOT / "tests" / args.case
    if not case_dir.is_dir():
        log(f"ERROR: case not found: {case_dir}")
        return 1

    meta = read_case_meta(case_dir)
    board = meta["board"] or "lsqsh_evb@2os（cpu1 / cpu2）"

    if meta["single"]:
        if not tgt_uart:
            log("ERROR: no target UART found")
            return 1
        log(f"Target UART (cpu1): {tgt_uart}")
    else:
        if not ctrl_uart or not tgt_uart:
            log("ERROR: --ctrl-uart/--tgt-uart required（双核脚本不支持自动发现）")
            return 1
        log(f"Controller UART (cpu2): {ctrl_uart}")
        log(f"Target UART (cpu1):     {tgt_uart}")
    log(f"Case timeout: {args.case_timeout}s")
    log(f"Case mode: {'single' if meta['single'] else 'dual'} / "
        f"{'XIP flash' if meta['xip'] else 'RAM load'} / board={board}")

    date_str = datetime.now().strftime("%Y-%m-%d")
    session_dir = Path(args.session_dir) if args.session_dir else None

    def _session():
        nonlocal session_dir
        if session_dir is None:
            session_dir = allocate_session_dir(REPORTS_ROOT, date_str)
        return session_dir

    if args.build_only:
        bash = acquire.find_git_bash("filtered")
        try:
            acquire.build_via_test_sh_raise(case_dir, bash)
        except RuntimeError as exc:
            log(f"ERROR: {exc}")
            return 1
        log("Build-only requested; skipping run phase.")
        return 0

    if meta["single"]:
        session = _session()
        if meta["xip"]:
            acq = run_single_xip(case_dir, board, args, session)
        else:
            acq = run_single_ram(case_dir, board, args, session)
        lines = acq.lines if acq is not None else {"TGT": []}
        if acq is None:
            log("[run] ERROR: single-core capture failed")
        l2 = l2_spec(board=board, single=True)
        results = [process.judge(l2, process.L2Input(
            case=case_dir.name, lines=lines))]
        print_report(results)
        if args.no_archive:
            return 0 if all(r["result"] == "PASS" for r in results) else 1
        process.emit(l2, results, session, case_label=args.case)
        return process.rc(l2, results)

    if meta["xip"]:
        session = _session()
        acq = run_dual_xip(case_dir, board, args, session)
        if acq is None:
            return 1
        l2 = l2_spec(board=board)
        results = [process.judge(l2, process.L2Input(
            case=case_dir.name, lines=acq.lines))]
    else:
        bash = acquire.find_git_bash("filtered")
        try:
            acquire.build_via_test_sh_raise(case_dir, bash)
        except RuntimeError as exc:
            log(f"ERROR: {exc}")
            return 1

        session = _session()
        spec = acquire.DualRunSpec(
            driver=DRIVER_NAME, root=SAMPLE_ROOT,
            tests_dir=SAMPLE_ROOT / "tests", case=args.case,
            board=board, ctrl_uart=ctrl_uart, tgt_uart=tgt_uart,
            case_timeout=args.case_timeout, skip_build=True,
            archive=not args.no_archive, script=__file__,
            ctrl_banners=CTRL_BANNERS, tgt_banners=TGT_BANNERS,
            abort_on_load_fail=True, session=session)

        acquire.preflight_gdb(style="d3")
        acq = acquire.dual_run(spec, case_dir)
        if acq.rc:
            return acq.rc
        if not acq.ok:
            return 1
        session = acq.session
        session_dir = session

        l2 = l2_spec(board=board)
        lines = split_ctrl_relay(acq.lines)
        results = [process.judge(l2, process.L2Input(
            case=case_dir.name, lines=lines, mem=acq.mem))]

    print_report(results)

    if args.no_archive:
        return 0 if all(r["result"] == "PASS" for r in results) else 1

    process.emit(l2, results, session_dir, case_label=args.case)
    return process.rc(l2, results)


if __name__ == "__main__":
    sys.exit(main())
