#!/usr/bin/env python3
"""build86 verification (DMA shared-interrupt fix).

One fresh boot:
  flash cpu1 XIP @0x08000000 + cpu2 RAM @0x08100000 in ONE erase-0 session,
  reset-and-run, then on that same boot:
    phase dma  : `itest run dma` x3
    phase spif : `itest run spi_spif` x1
    phase all  : `itest run all` x1

Byte-level capture from both consoles (COM16=cpu1 shell, COM18=cpu2 console)
from byte 0; every command window is saved raw. Discipline per qsh-test-run §3:
  * capture threads open BEFORE flash, anchor at flash start, trust only the NEW
    banner after the anchor;
  * byte-level matching only;
  * completion judged by the command's own closing line, not the prompt.
"""
import argparse
import hashlib
import json
import os
import subprocess
import sys
import threading
import time

import serial

BANNER = b"*** Booting Zephyr OS"
PEER_READY_B = b"[itest-cpu2] peer ready"
DMA_MARK = b"[itest] ===== cpu2 dma: "
SPI_MARK = b"[itest] ===== 'spi_spif' done -> "
ALL_MARK = b"[itest] ===== batch done -> "
BUSY = b"busy: another run"

SCRIPTS = r"D:/zephyr4_0/810_driver_test/scripts/flash_program.py"
CPU1 = r"D:/zephyr4_0/810_driver_test/tmp/itest_build/serial/build86_verify/cpu1_flashd.bin"
CPU2 = r"D:/zephyr4_0/810_driver_test/tmp/itest_build/serial/build86_verify/cpu2_flashd.bin"


def md5(path):
    h = hashlib.md5()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def verdict_of(seg, mark):
    idx = seg.rfind(mark)
    if idx < 0:
        return None
    tail = seg[idx + len(mark):]
    return tail.split(b"=====")[0].strip().decode("ascii", "replace")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--a", default="COM16")
    ap.add_argument("--b", default="COM18")
    ap.add_argument("--outdir", required=True)
    ap.add_argument("--boot-timeout", type=float, default=180)
    ap.add_argument("--dma-timeout", type=float, default=240)
    ap.add_argument("--spi-timeout", type=float, default=420)
    ap.add_argument("--all-timeout", type=float, default=900)
    ap.add_argument("--mode", default="task", choices=["task", "allonly"])
    args = ap.parse_args()

    os.makedirs(args.outdir, exist_ok=True)
    ts = time.strftime("%H%M%S")
    prog_path = os.path.join(args.outdir, "progress.jsonl")
    if os.path.exists(prog_path):
        os.remove(prog_path)

    def emit(ev):
        ev["t"] = time.strftime("%H:%M:%S")
        line = json.dumps(ev, ensure_ascii=False)
        print(line, flush=True)
        with open(prog_path, "a", encoding="utf-8") as f:
            f.write(line + "\n")
            f.flush()

    m1, m2 = md5(CPU1), md5(CPU2)
    with open(os.path.join(args.outdir, "image_md5_pre.txt"), "w") as f:
        f.write(f"cpu1 {m1} {os.path.getmtime(CPU1)}\n")
        f.write(f"cpu2 {m2} {os.path.getmtime(CPU2)}\n")
    emit({"ev": "images_pre", "cpu1_md5": m1, "cpu2_md5": m2})

    sa = serial.Serial(args.a, 115200, timeout=0.1)
    sb = serial.Serial(args.b, 115200, timeout=0.1)
    time.sleep(0.5)
    sa.reset_input_buffer()
    sb.reset_input_buffer()

    stop = threading.Event()
    buf = {"A": bytearray(), "B": bytearray()}

    def pump(name, ser, path):
        with open(path, "wb") as f:
            while not stop.is_set():
                d = ser.read(8192)
                if d:
                    buf[name] += d
                    f.write(d)
                    f.flush()

    path_a = os.path.join(args.outdir, f"console_A_{ts}.log")
    path_b = os.path.join(args.outdir, f"console_B_{ts}.log")
    threading.Thread(target=pump, args=("A", sa, path_a), daemon=True).start()
    threading.Thread(target=pump, args=("B", sb, path_b), daemon=True).start()
    emit({"ev": "ports_open", "a": args.a, "b": args.b,
          "out_a": path_a, "out_b": path_b})

    anchor_a = len(buf["A"])
    anchor_b = len(buf["B"])
    emit({"ev": "anchor", "a": anchor_a, "b": anchor_b})

    cmd = [sys.executable, SCRIPTS,
           "--bin", CPU1 + "@0x08000000",
           "--bin", CPU2 + "@0x08100000",
           "--erase", "0", "--verify", "--reset-and-run"]
    flog = os.path.join(args.outdir, f"flash_{ts}.log")
    emit({"ev": "flash_start", "cmd": " ".join(cmd)})
    t0 = time.time()
    with open(flog, "w", encoding="utf-8", errors="replace") as fh:
        rc = subprocess.call(cmd, stdout=fh, stderr=subprocess.STDOUT)
    emit({"ev": "flash_done", "rc": rc, "elapsed": round(time.time() - t0, 1),
          "log": flog})
    if rc != 0:
        emit({"ev": "abort", "why": f"flash rc={rc}"})
        stop.set(); time.sleep(0.5); sa.close(); sb.close()
        return 3

    deadline = time.time() + args.boot_timeout
    banner_a = banner_b = -1
    ready_b = False
    while time.time() < deadline:
        if banner_a < 0:
            p = bytes(buf["A"][anchor_a:]).find(BANNER)
            if p >= 0:
                banner_a = anchor_a + p
        if banner_b < 0:
            p = bytes(buf["B"][anchor_b:]).find(BANNER)
            if p >= 0:
                banner_b = anchor_b + p
        if banner_b >= 0 and PEER_READY_B in bytes(buf["B"][banner_b:]):
            ready_b = True
        if banner_a >= 0 and ready_b:
            break
        time.sleep(0.2)
    emit({"ev": "boot", "banner_a": banner_a, "banner_b": banner_b,
          "peer_ready_b": ready_b, "cpu1_len": len(buf["A"]),
          "cpu2_len": len(buf["B"])})
    if not (banner_a >= 0 and ready_b):
        emit({"ev": "abort", "why": "boot/peer-ready timeout"})
        stop.set(); time.sleep(0.5); sa.close(); sb.close()
        return 3
    time.sleep(3.0)

    def settle(cmdstr, timeout, phase):
        mark = len(buf["A"])
        sa.write(b"\r")
        time.sleep(0.2)
        sa.write(cmdstr.encode() + b"\r")
        sa.flush()
        t0 = time.time()
        last_len, last_change = -1, time.time()
        while time.time() - t0 < timeout:
            cur = len(buf["A"])
            if cur != last_len:
                last_len, last_change = cur, time.time()
            elif cur > mark and time.time() - last_change > 1.2:
                break
            time.sleep(0.1)
        time.sleep(0.3)
        seg = bytes(buf["A"][mark:])
        emit({"ev": "settle", "phase": phase, "cmd": cmdstr,
              "elapsed": round(time.time() - t0, 1), "bytes": len(seg)})
        return seg

    def run_cmd(cmdstr, mark_bytes, timeout, phase):
        mark_a = len(buf["A"])
        mark_b = len(buf["B"])
        sa.write(b"\r")
        time.sleep(0.2)
        sa.write(cmdstr.encode() + b"\r")
        sa.flush()
        emit({"ev": "send", "phase": phase, "cmd": cmdstr,
              "mark_a": mark_a, "mark_b": mark_b})
        t0 = time.time()
        hit = False
        busy = False
        while time.time() - t0 < timeout:
            seg = bytes(buf["A"][mark_a:])
            if mark_bytes in seg:
                hit = True
                break
            if BUSY in seg:
                busy = True
                break
            time.sleep(0.1)
        time.sleep(2.5)  # flush tails on both consoles
        seg_a = bytes(buf["A"][mark_a:])
        seg_b = bytes(buf["B"][mark_b:])
        fa = os.path.join(args.outdir, f"{phase}_cpu1_raw.bin")
        fb = os.path.join(args.outdir, f"{phase}_cpu2_raw.bin")
        with open(fa, "wb") as f:
            f.write(seg_a)
        with open(fb, "wb") as f:
            f.write(seg_b)
        v = verdict_of(seg_a, mark_bytes) if hit else None
        emit({"ev": "cmd_done", "phase": phase, "cmd": cmdstr, "hit": hit,
              "busy": busy, "verdict": v,
              "elapsed": round(time.time() - t0, 1),
              "cpu1_bytes": len(seg_a), "cpu2_bytes": len(seg_b),
              "file_cpu1": fa, "file_cpu2": fb})
        return v, hit, busy

    uptime_pre = settle("kernel uptime", 30, "uptime_pre")
    with open(os.path.join(args.outdir, "uptime_pre.bin"), "wb") as f:
        f.write(uptime_pre)

    results = {"dma": [], "spi_spif": None, "all": None}

    # ---- phase dma x3 (same boot) ----
    for i in range(1, 4 if args.mode == "task" else 1):
        v, hit, busy = run_cmd("itest run dma", DMA_MARK, args.dma_timeout,
                               f"dma_r{i}")
        results["dma"].append(v)
        up = settle("kernel uptime", 30, f"uptime_after_dma_r{i}")
        with open(os.path.join(args.outdir, f"uptime_after_dma_r{i}.bin"), "wb") as fh:
            fh.write(up)
        emit({"ev": "verdict", "run": i, "value": v})
        if busy:
            emit({"ev": "note", "why": "busy on dma run, retry once"})
            time.sleep(3.0)
            v, hit, busy = run_cmd("itest run dma", DMA_MARK,
                                   args.dma_timeout, f"dma_r{i}b")
            results["dma"][-1] = v
        time.sleep(1.0)

    # ---- phase spi_spif ----
    if args.mode == "task":
        v, hit, busy = run_cmd("itest run spi_spif", SPI_MARK, args.spi_timeout,
                               "spi_spif")
        results["spi_spif"] = v
        up = settle("kernel uptime", 30, "uptime_after_spi")
        with open(os.path.join(args.outdir, "uptime_after_spi.bin"), "wb") as fh:
            fh.write(up)
        if busy:
            time.sleep(3.0)
            v, hit, busy = run_cmd("itest run spi_spif", SPI_MARK,
                                   args.spi_timeout, "spi_spif_b")
            results["spi_spif"] = v
        if not hit:
            emit({"ev": "note", "why": "spi_spif did not close normally (latched); "
                  "skipping run all on this boot"})
            stop.set(); time.sleep(0.5); sa.close(); sb.close()
            emit({"ev": "final", "results": results, "out_a": path_a, "out_b": path_b})
            return 0
        time.sleep(1.0)

    # ---- phase run all ----
    v, hit, busy = run_cmd("itest run all", ALL_MARK, args.all_timeout, "all")
    results["all"] = v
    if busy:
        time.sleep(5.0)
        v, hit, busy = run_cmd("itest run all", ALL_MARK, args.all_timeout, "all_b")
        results["all"] = v
    up = settle("kernel uptime", 30, "uptime_after_all")
    with open(os.path.join(args.outdir, "uptime_after_all.bin"), "wb") as fh:
        fh.write(up)

    stop.set()
    time.sleep(0.5)
    sa.close(); sb.close()

    try:
        n1, n2 = md5(CPU1), md5(CPU2)
        with open(os.path.join(args.outdir, "image_md5_post.txt"), "w") as f:
            f.write(f"cpu1 {n1}\ncpu2 {n2}\n")
        emit({"ev": "images_post", "cpu1_md5": n1, "cpu2_md5": n2,
              "unchanged": (n1 == m1 and n2 == m2)})
    except Exception as e:
        emit({"ev": "images_post_error", "why": str(e)})

    emit({"ev": "final", "results": results, "out_a": path_a, "out_b": path_b})
    return 0


if __name__ == "__main__":
    sys.exit(main())
