#!/usr/bin/env python3
"""Fresh boot of the recovered build86 pair, then run the groups that the
`itest run all` batch never reached (it latched on the spi_flash deadline).

Groups: spid, trng, uart, adc_temper, app_iwdg, dma, i2cf, qspi_flash.
closing line differs by group side:
  cpu1 group : [itest] ===== '<g>' done -> <V> =====
  cpu2 group : [itest] ===== cpu2 <g>: <V> =====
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
BUSY = b"busy: another run"
LATCH = b"RESET REQUIRED"
SCRIPTS = r"D:/zephyr4_0/810_driver_test/scripts/flash_program.py"
CPU1 = r"D:/zephyr4_0/810_driver_test/tmp/itest_build/serial/build86_verify/cpu1_flashd.bin"
CPU2 = r"D:/zephyr4_0/810_driver_test/tmp/itest_build/serial/build86_verify/cpu2_flashd.bin"

GROUPS = ["spid", "trng", "uart", "adc_temper", "app_iwdg", "dma", "i2cf",
          "qspi_flash"]


def md5(path):
    h = hashlib.md5()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--a", default="COM16")
    ap.add_argument("--b", default="COM18")
    ap.add_argument("--outdir", required=True)
    ap.add_argument("--boot-timeout", type=float, default=180)
    ap.add_argument("--group-timeout", type=float, default=300)
    ap.add_argument("--groups", default=",".join(GROUPS))
    args = ap.parse_args()
    groups = [g.strip() for g in args.groups.split(",") if g.strip()]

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
    emit({"ev": "images_pre", "cpu1_md5": m1, "cpu2_md5": m2})
    with open(os.path.join(args.outdir, "image_md5_pre.txt"), "w") as f:
        f.write(f"cpu1 {m1}\ncpu2 {m2}\n")

    sa = serial.Serial(args.a, 115200, timeout=0.1)
    sb = serial.Serial(args.b, 115200, timeout=0.1)
    time.sleep(0.5)
    sa.reset_input_buffer(); sb.reset_input_buffer()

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
    emit({"ev": "ports_open", "out_a": path_a, "out_b": path_b})

    anchor_a = len(buf["A"]); anchor_b = len(buf["B"])
    cmd = [sys.executable, SCRIPTS,
           "--bin", CPU1 + "@0x08000000", "--bin", CPU2 + "@0x08100000",
           "--erase", "0", "--verify", "--reset-and-run"]
    flog = os.path.join(args.outdir, f"flash_{ts}.log")
    emit({"ev": "flash_start"})
    t0 = time.time()
    with open(flog, "w", encoding="utf-8", errors="replace") as fh:
        rc = subprocess.call(cmd, stdout=fh, stderr=subprocess.STDOUT)
    emit({"ev": "flash_done", "rc": rc, "elapsed": round(time.time() - t0, 1)})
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
          "peer_ready_b": ready_b})
    if not (banner_a >= 0 and ready_b):
        emit({"ev": "abort", "why": "boot timeout"})
        stop.set(); time.sleep(0.5); sa.close(); sb.close()
        return 3
    time.sleep(3.0)

    def settle(cmdstr, phase, timeout=30):
        mark = len(buf["A"])
        sa.write(b"\r"); time.sleep(0.2)
        sa.write(cmdstr.encode() + b"\r"); sa.flush()
        t0 = time.time(); last_len, last_change = -1, time.time()
        while time.time() - t0 < timeout:
            cur = len(buf["A"])
            if cur != last_len:
                last_len, last_change = cur, time.time()
            elif cur > mark and time.time() - last_change > 1.2:
                break
            time.sleep(0.1)
        time.sleep(0.3)
        seg = bytes(buf["A"][mark:])
        emit({"ev": "settle", "phase": phase, "bytes": len(seg)})
        return seg

    up = settle("kernel uptime", "uptime_pre")
    with open(os.path.join(args.outdir, "uptime_pre.bin"), "wb") as f:
        f.write(up)
    emit({"ev": "uptime", "text": up[-160:].decode("utf-8", "replace")})

    lst = settle("itest list", "itest_list", timeout=40)
    with open(os.path.join(args.outdir, "itest_list.bin"), "wb") as f:
        f.write(lst)

    results = {}
    for g in groups:
        c1 = f"[itest] ===== '{g}' done -> ".encode()
        c2 = f"[itest] ===== cpu2 {g}: ".encode()
        mark_a = len(buf["A"]); mark_b = len(buf["B"])
        sa.write(b"\r"); time.sleep(0.2)
        sa.write(f"itest run {g}".encode() + b"\r"); sa.flush()
        emit({"ev": "send", "group": g, "mark_a": mark_a})
        t0 = time.time()
        hit = busy = latched = False
        used = None
        while time.time() - t0 < args.group_timeout:
            seg = bytes(buf["A"][mark_a:])
            if c1 in seg:
                hit = True; used = c1; break
            if c2 in seg:
                hit = True; used = c2; break
            if BUSY in seg:
                busy = True; break
            if LATCH in seg:
                latched = True; break
            time.sleep(0.1)
        time.sleep(2.0)
        seg_a = bytes(buf["A"][mark_a:]); seg_b = bytes(buf["B"][mark_b:])
        fa = os.path.join(args.outdir, f"grp_{g}_cpu1_raw.bin")
        fb = os.path.join(args.outdir, f"grp_{g}_cpu2_raw.bin")
        with open(fa, "wb") as f:
            f.write(seg_a)
        with open(fb, "wb") as f:
            f.write(seg_b)
        v = None
        if hit and used:
            idx = seg_a.rfind(used)
            tail = seg_a[idx + len(used):]
            v = tail.split(b"=====")[0].strip().decode("ascii", "replace")
        results[g] = {"verdict": v, "hit": hit, "busy": busy, "latched": latched,
                      "elapsed": round(time.time() - t0, 1)}
        emit({"ev": "group_done", "group": g, **results[g],
              "file_cpu1": fa, "file_cpu2": fb})
        if latched or (not hit):
            emit({"ev": "abort", "why": f"group {g} did not close; stopping"})
            break
        up = settle("kernel uptime", f"uptime_after_{g}")
        with open(os.path.join(args.outdir, f"uptime_after_{g}.bin"), "wb") as f:
            f.write(up)
        time.sleep(0.5)

    stop.set(); time.sleep(0.5); sa.close(); sb.close()
    emit({"ev": "final", "results": results, "out_a": path_a, "out_b": path_b})
    return 0


if __name__ == "__main__":
    sys.exit(main())
