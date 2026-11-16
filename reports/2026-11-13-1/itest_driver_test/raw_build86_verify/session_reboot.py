#!/usr/bin/env python3
"""Continue build86 verification after the itest RESET REQUIRED latch.

The flash content still holds build86 (cpu1 XIP + cpu2 RAM).  A software
`kernel reboot cold` on cpu1 resets the SoC; cpu1 boots from flash and stages
cpu2 again, giving a fresh boot of the SAME firmware (no reflash, no build-dir
dependency).

Phases on the rebooted boot:
  sanity  : kernel uptime
  dma     : itest run dma  (1x, identity/health)
  spi_spif: itest run spi_spif
  all     : itest run all  (only if spi_spif closed normally)
"""
import argparse
import json
import os
import sys
import threading
import time

import serial

BANNER = b"*** Booting Zephyr OS"
PEER_READY_B = b"[itest-cpu2] peer ready"
DMA_MARK = b"[itest] ===== cpu2 dma: "
SPI_MARK = b"[itest] ===== 'spi_spif' done -> "
ALL_MARK = b"[itest] ===== batch done -> "
LATCH = b"RESET REQUIRED"
BUSY = b"busy: another run"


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
    ap.add_argument("--mode", default="task",
                    choices=["task", "all"], help="task=reboot+dma+spi+all; all=reboot+all")
    ap.add_argument("--boot-timeout", type=float, default=180)
    ap.add_argument("--dma-timeout", type=float, default=240)
    ap.add_argument("--spi-timeout", type=float, default=400)
    ap.add_argument("--all-timeout", type=float, default=900)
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

    # --- prove shell is alive before reboot ---
    mark = len(buf["A"])
    sa.write(b"\ritest summary\r")
    time.sleep(2.0)
    emit({"ev": "pre_probe", "text": bytes(buf["A"][mark:])[-500:].decode("utf-8", "replace")})

    anchor_a = len(buf["A"])
    anchor_b = len(buf["B"])
    emit({"ev": "anchor", "a": anchor_a, "b": anchor_b})

    sa.write(b"\rkernel reboot cold\r")
    sa.flush()
    emit({"ev": "reboot_sent", "cmd": "kernel reboot cold"})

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
        emit({"ev": "abort", "why": "reboot did not produce banner+peer ready"})
        stop.set(); time.sleep(0.5); sa.close(); sb.close()
        return 3
    time.sleep(3.0)

    # record identity lines the firmware prints at boot
    bootseg = bytes(buf["A"][banner_a:]) + bytes(buf["B"][banner_b:])
    idents = [ln for ln in bootseg.decode("utf-8", "replace").split("\n")
              if "image:" in ln or "cpu1 boot" in ln or "cpu2 boot" in ln]
    emit({"ev": "identity", "lines": [i.strip()[:160] for i in idents]})

    def settle(cmdstr, phase, timeout=30):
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
        emit({"ev": "settle", "phase": phase, "elapsed": round(time.time() - t0, 1),
              "bytes": len(seg)})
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
        hit = busy = latched = False
        while time.time() - t0 < timeout:
            seg = bytes(buf["A"][mark_a:])
            if mark_bytes in seg:
                hit = True
                break
            if BUSY in seg:
                busy = True
                break
            if LATCH in seg and LATCH not in bytes(buf["A"][max(0, mark_a - 4000):mark_a]):
                # a latch line appearing inside this window means the group died
                if LATCH in bytes(buf["A"][mark_a:]):
                    latched = True
                    break
            time.sleep(0.1)
        time.sleep(2.5)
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
              "busy": busy, "latched": latched, "verdict": v,
              "elapsed": round(time.time() - t0, 1),
              "cpu1_bytes": len(seg_a), "cpu2_bytes": len(seg_b),
              "file_cpu1": fa, "file_cpu2": fb})
        return v, hit, latched

    results = {"dma": None, "spi_spif": None, "all": None}

    up = settle("kernel uptime", "uptime_after_reboot")
    with open(os.path.join(args.outdir, "uptime_after_reboot.bin"), "wb") as f:
        f.write(up)
    emit({"ev": "uptime", "text": up[-160:].decode("utf-8", "replace")})

    if args.mode == "task":
        v, hit, latched = run_cmd("itest run dma", DMA_MARK, args.dma_timeout, "dma_r1")
        results["dma"] = v
        up = settle("kernel uptime", "uptime_after_dma")
        with open(os.path.join(args.outdir, "uptime_after_dma.bin"), "wb") as f:
            f.write(up)
        if latched:
            emit({"ev": "note", "why": "latch during dma; stopping"})
            stop.set(); time.sleep(0.5); sa.close(); sb.close()
            emit({"ev": "final", "results": results})
            return 0

        v, hit, latched = run_cmd("itest run spi_spif", SPI_MARK, args.spi_timeout, "spi_spif")
        results["spi_spif"] = v
        up = settle("kernel uptime", "uptime_after_spi")
        with open(os.path.join(args.outdir, "uptime_after_spi.bin"), "wb") as f:
            f.write(up)
        if latched or not hit:
            emit({"ev": "note", "why": "spi_spif did not close normally; skipping run all"})
            stop.set(); time.sleep(0.5); sa.close(); sb.close()
            emit({"ev": "final", "results": results})
            return 0

    v, hit, latched = run_cmd("itest run all", ALL_MARK, args.all_timeout, "all")
    results["all"] = v
    up = settle("kernel uptime", "uptime_after_all")
    with open(os.path.join(args.outdir, "uptime_after_all.bin"), "wb") as f:
        f.write(up)

    stop.set()
    time.sleep(0.5)
    sa.close(); sb.close()
    emit({"ev": "final", "results": results, "out_a": path_a, "out_b": path_b})
    return 0


if __name__ == "__main__":
    sys.exit(main())
