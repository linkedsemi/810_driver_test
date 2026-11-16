#!/usr/bin/env python3
"""Fresh-boot isolated `itest run dma` repetition (flaky vs deterministic probe).

Phase 1: erase+flash build84 cpu1/cpu2 in one session, reset-and-run (fresh boot).
         Run `itest run dma` three times on that same boot.
Phase 2 (only if all three failed): reflash (fresh boot) and run dma once more,
         to separate "dma is broken" from "earlier groups poisoned the DMA state".

Raw bytes are streamed to per-run files from byte 0; progress to progress.jsonl.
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
PEER_READY_A = b"[itest] peer READY"
PEER_READY_B = b"[itest-cpu2] peer ready"
PROMPT = b":~$"
DMA_DONE = b"===== cpu2 dma: "

SCRIPTS = r"D:/zephyr4_0/810_driver_test/scripts/flash_program.py"
CPU1 = r"D:/zephyr4_0/810_driver_test/tmp/itest_build/driver/build/cpu1/zephyr/zephyr_flash_bram_xip_lsqsh_evb_2os_cpu1_xip_lsqsh_cpu1.bin"
CPU2 = r"D:/zephyr4_0/810_driver_test/tmp/itest_build/driver/build/cpu2/zephyr/zephyr_flash_lsqsh_evb_2os_lsqsh_cpu2.bin"


def md5(path):
    h = hashlib.md5()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--a", default="COM16")   # cpu1 shell
    ap.add_argument("--b", default="COM18")   # cpu2 console
    ap.add_argument("--outdir", default=".")
    ap.add_argument("--boot-timeout", type=float, default=180)
    ap.add_argument("--dma-timeout", type=float, default=180)
    args = ap.parse_args()

    os.makedirs(args.outdir, exist_ok=True)
    ts = time.strftime("%H%M%S")
    prog_path = os.path.join(args.outdir, "progress.jsonl")

    def emit(ev):
        ev["t"] = time.strftime("%H:%M:%S")
        line = json.dumps(ev, ensure_ascii=False)
        print(line, flush=True)
        with open(prog_path, "a", encoding="utf-8") as f:
            f.write(line + "\n")
            f.flush()

    if os.path.exists(prog_path):
        os.remove(prog_path)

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
    files = {}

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
    ta = threading.Thread(target=pump, args=("A", sa, path_a), daemon=True)
    tb = threading.Thread(target=pump, args=("B", sb, path_b), daemon=True)
    ta.start()
    tb.start()
    emit({"ev": "ports_open", "a": args.a, "b": args.b, "out_a": path_a, "out_b": path_b})

    def flash_and_boot(tag):
        anchor_a = len(buf["A"])
        anchor_b = len(buf["B"])
        emit({"ev": "anchor", "tag": tag, "a": anchor_a, "b": anchor_b})
        cmd = [sys.executable, SCRIPTS,
               "--bin", CPU1 + "@0x08000000",
               "--bin", CPU2 + "@0x08100000",
               "--erase", "0", "--verify", "--reset-and-run"]
        flog = os.path.join(args.outdir, f"flash_{tag}_{ts}.log")
        emit({"ev": "flash_start", "tag": tag, "cmd": " ".join(cmd)})
        t0 = time.time()
        with open(flog, "w", encoding="utf-8", errors="replace") as fh:
            rc = subprocess.call(cmd, stdout=fh, stderr=subprocess.STDOUT)
        emit({"ev": "flash_done", "tag": tag, "rc": rc,
              "elapsed": round(time.time() - t0, 1), "log": flog})
        if rc != 0:
            emit({"ev": "abort", "why": f"flash rc={rc}"})
            return False
        deadline = time.time() + args.boot_timeout
        banner_a = banner_b = -1
        ready_a = ready_b = False
        while time.time() < deadline:
            if not ready_a:
                seg = bytes(buf["A"][anchor_a:])
                if banner_a < 0:
                    p = seg.find(BANNER)
                    if p >= 0:
                        banner_a = anchor_a + p
                if banner_a >= 0 and PEER_READY_A in bytes(buf["A"][banner_a:]):
                    ready_a = True
            if not ready_b:
                seg = bytes(buf["B"][anchor_b:])
                if banner_b < 0:
                    p = seg.find(BANNER)
                    if p >= 0:
                        banner_b = anchor_b + p
                if banner_b >= 0 and PEER_READY_B in bytes(buf["B"][banner_b:]):
                    ready_b = True
            if ready_a and ready_b:
                break
            time.sleep(0.25)
        emit({"ev": "boot", "tag": tag, "ready_a": ready_a, "ready_b": ready_b,
              "banner_a": banner_a, "banner_b": banner_b,
              "cpu1_len": len(buf["A"]), "cpu2_len": len(buf["B"])})
        if not (ready_a and ready_b):
            emit({"ev": "abort", "why": "boot/peer-ready timeout"})
            return False
        time.sleep(3.0)
        return True

    def send_settle(cmd, timeout, phase):
        mark = len(buf["A"])
        sa.write(b"\r")
        time.sleep(0.2)
        sa.write(cmd.encode() + b"\r")
        sa.flush()
        t0 = time.time()
        emit({"ev": "send", "phase": phase, "cmd": cmd, "mark": mark})
        last_len = -1
        last_change = time.time()
        got = 0
        while time.time() - t0 < timeout:
            cur = len(buf["A"])
            if cur != last_len:
                if cur > mark:
                    got = cur - mark
                last_len = cur
                last_change = time.time()
            elif got > 0 and time.time() - last_change > 1.2:
                break
            time.sleep(0.1)
        time.sleep(0.4)
        seg = bytes(buf["A"][mark:])
        emit({"ev": "done_settle", "phase": phase, "cmd": cmd,
              "elapsed": round(time.time() - t0, 1), "bytes": got})
        return seg

    def run_dma(tag):
        """Send `itest run dma`; capture both consoles until the cpu1 verdict line."""
        mark_a = len(buf["A"])
        mark_b = len(buf["B"])
        sa.write(b"\r")
        time.sleep(0.2)
        sa.write(b"itest run dma\r")
        sa.flush()
        t0 = time.time()
        emit({"ev": "send", "phase": tag, "cmd": "itest run dma", "mark_a": mark_a, "mark_b": mark_b})
        hit = False
        while time.time() - t0 < args.dma_timeout:
            seg = bytes(buf["A"][mark_a:])
            if DMA_DONE in seg:
                hit = True
                break
            if b"busy: another run" in seg:
                emit({"ev": "busy", "phase": tag})
                break
            time.sleep(0.1)
        time.sleep(2.0)  # let both tails flush
        seg_a = bytes(buf["A"][mark_a:])
        seg_b = bytes(buf["B"][mark_b:])
        fa = os.path.join(args.outdir, f"dma_{tag}_cpu1.bin")
        fb = os.path.join(args.outdir, f"dma_{tag}_cpu2.bin")
        with open(fa, "wb") as f:
            f.write(seg_a)
        with open(fb, "wb") as f:
            f.write(seg_b)
        elapsed = round(time.time() - t0, 1)
        emit({"ev": "dma_done", "phase": tag, "hit": hit, "elapsed": elapsed,
              "cpu1_bytes": len(seg_a), "cpu2_bytes": len(seg_b),
              "file_cpu1": fa, "file_cpu2": fb})
        return hit, seg_a, seg_b

    if not flash_and_boot("boot1"):
        stop.set(); time.sleep(0.5); sa.close(); sb.close(); return

    # uptime proof: fresh boot starts near 0
    uptime_seg = send_settle("kernel uptime", 30, "uptime_pre")
    with open(os.path.join(args.outdir, "uptime_pre.bin"), "wb") as f:
        f.write(uptime_seg)

    results = []
    for i in range(1, 4):
        up = send_settle("kernel uptime", 30, f"uptime_r{i}")
        with open(os.path.join(args.outdir, f"uptime_r{i}.bin"), "wb") as fh:
            fh.write(up)
        hit, seg_a, seg_b = run_dma(f"r{i}")
        results.append({"tag": f"r{i}", "hit": hit})
        time.sleep(1.0)

    all_failed = all(not r["hit"] for r in results)
    # decide by verdict strings
    def verdict_of(seg):
        idx = seg.rfind(b"===== cpu2 dma: ")
        if idx < 0:
            return None
        tail = seg[idx + len(b"===== cpu2 dma: "):]
        return tail.split(b"=====")[0].strip().decode("ascii", "replace")

    verdicts = []
    for i in range(1, 4):
        with open(os.path.join(args.outdir, f"dma_r{i}_cpu1.bin"), "rb") as fh:
            verdicts.append(verdict_of(fh.read()))
    emit({"ev": "phase1_verdicts", "verdicts": verdicts})
    all_failed = all(v != "PASS" for v in verdicts)

    if all_failed:
        emit({"ev": "phase2_start", "why": "three consecutive non-PASS on same boot"})
        if flash_and_boot("boot2"):
            up = send_settle("kernel uptime", 30, "uptime_boot2")
            with open(os.path.join(args.outdir, "uptime_boot2.bin"), "wb") as fh:
                fh.write(up)
            hit, seg_a, seg_b = run_dma("solo_after_freshboot")
            with open(os.path.join(args.outdir, "dma_solo_after_freshboot_cpu1.bin"), "rb") as fh:
                emit({"ev": "phase2_verdict", "verdict": verdict_of(fh.read())})
        else:
            emit({"ev": "phase2_abort", "why": "second fresh boot failed"})
    else:
        emit({"ev": "phase2_skipped", "why": "at least one run PASSed"})

    stop.set()
    time.sleep(0.5)
    sa.close()
    sb.close()

    # post-run md5 (concurrency guard)
    try:
        n1, n2 = md5(CPU1), md5(CPU2)
        with open(os.path.join(args.outdir, "image_md5_post.txt"), "w") as f:
            f.write(f"cpu1 {n1}\ncpu2 {n2}\n")
        emit({"ev": "images_post", "cpu1_md5": n1, "cpu2_md5": n2,
              "unchanged": (n1 == m1 and n2 == m2)})
    except Exception as e:
        emit({"ev": "images_post_error", "why": str(e)})

    emit({"ev": "final", "out_a": path_a, "out_b": path_b})


if __name__ == "__main__":
    main()
