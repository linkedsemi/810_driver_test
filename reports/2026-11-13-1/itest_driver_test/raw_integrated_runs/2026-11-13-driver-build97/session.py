#!/usr/bin/env python3
"""build97 driver itest acceptance session.

Steps: flash both cores in one session -> boot -> wait peer ready ->
`itest run all` -> `itest summary` (new layout: leading + trailing
separator lines) -> `itest run i3c`.

Byte-exact capture; completion judged by each command's own closing
line, never by the shell prompt (log lines can split the prompt).
"""
import hashlib
import os
import re
import subprocess
import sys
import threading
import time

import serial

RUN = os.path.dirname(os.path.abspath(__file__))
ROOT = "D:/zephyr4_0/810_driver_test"
PORTS = {"cpu1": "COM16", "cpu2": "COM18"}
ANSI = re.compile(rb"\x1b\[[0-9;?]*[A-Za-z]")
BANNER = b"*** Booting Zephyr OS"
PROMPT = b":~$"
PEER_READY = b"[itest-cpu2] peer ready"

RUN_ALL_TIMEOUT = 900
SUMMARY_TIMEOUT = 240
RUN_I3C_TIMEOUT = 720

BINS = {
    "cpu1": "tmp/itest_build/driver/build/cpu1/zephyr/"
            "zephyr_flash_bram_xip_lsqsh_evb_2os_cpu1_xip_lsqsh_cpu1.bin@0x08000000",
    "cpu2": "tmp/itest_build/driver/build/cpu2/zephyr/"
            "zephyr_flash_lsqsh_evb_2os_lsqsh_cpu2.bin@0x08100000",
}


def log(msg):
    line = "[%s] %s" % (time.strftime("%H:%M:%S"), msg)
    print(line, flush=True)
    with open(os.path.join(RUN, "events.log"), "a", encoding="utf-8") as f:
        f.write(line + "\n")


def bin_md5(tag):
    out = []
    for label in ("cpu1", "cpu2"):
        path = os.path.join(ROOT, BINS[label].split("@")[0])
        with open(path, "rb") as f:
            h = hashlib.md5(f.read()).hexdigest()
        out.append("%s %s %s" % (label, h, os.path.getsize(path)))
    log("MD5 %s: %s" % (tag, " | ".join(out)))
    with open(os.path.join(RUN, "bin_md5_%s.txt" % tag), "w") as f:
        f.write("\n".join(out) + "\n")


class Cap:
    def __init__(self, name, port):
        self.name = name
        self.path = os.path.join(RUN, "raw_%s.log" % name)
        self.raw = bytearray()
        self.lock = threading.Lock()
        self.ser = serial.Serial(port, 115200, timeout=0.05)
        try:
            self.ser.reset_input_buffer()
        except Exception:
            pass
        self.stop = False
        open(self.path, "wb").close()
        self.thread = threading.Thread(target=self._reader, daemon=True)
        self.thread.start()

    def _reader(self):
        while not self.stop:
            try:
                data = self.ser.read(4096)
            except Exception:
                time.sleep(0.05)
                continue
            if data:
                with self.lock:
                    self.raw += data
                try:
                    with open(self.path, "ab") as f:
                        f.write(data)
                except Exception:
                    pass

    def mark(self):
        with self.lock:
            return len(self.raw)

    def size(self):
        with self.lock:
            return len(self.raw)

    def find(self, needle, start=0):
        with self.lock:
            return bytes(self.raw).find(needle, start)

    def between(self, start, end=None):
        with self.lock:
            return bytes(self.raw[start:end])

    def wait_for(self, needle, timeout, start=0, tag=""):
        t0 = time.time()
        last = t0
        while time.time() - t0 < timeout:
            pos = self.find(needle, start)
            if pos >= 0:
                return pos
            now = time.time()
            if now - last >= 15.0:
                log("  [wait %s] %s +%.1fs size=%d" %
                    (self.name, tag or needle.decode("utf-8", "replace"),
                     now - t0, self.size()))
                last = now
            time.sleep(0.05)
        return -1

    def wait_quiet(self, timeout, start=0, settle=3.0, min_bytes=1):
        t0 = time.time()
        last = self.size()
        last_change = time.time()
        while time.time() - t0 < timeout:
            cur = self.size()
            if cur != last:
                last = cur
                last_change = time.time()
            elif cur > start and (cur - start) >= min_bytes and (time.time() - last_change) >= settle:
                return cur
            time.sleep(0.05)
        return -1

    def send(self, cmd):
        self.ser.write(cmd.encode() + b"\r\n")
        self.ser.flush()

    def close(self):
        self.stop = True
        try:
            self.thread.join(1.0)
        except Exception:
            pass
        try:
            self.ser.close()
        except Exception:
            pass


def dump(name, data):
    with open(os.path.join(RUN, name), "wb") as f:
        f.write(ANSI.sub(b"", data))
    log("wrote %s (%d bytes)" % (name, len(data)))


def send_and_confirm_echo(cap, cmd, echo_wait=12.0):
    """Send cmd; if the command text is not echoed back, resend once on a
    clean prompt (KNOWN_ISSUES #184: no echo == command never entered shell)."""
    m = cap.mark()
    cap.send(cmd)
    pos = cap.wait_for(cmd.encode(), echo_wait, m, "echo:" + cmd)
    if pos >= 0:
        log("cmd echoed: %r (byte %d)" % (cmd, pos))
        return m
    log("!! NO ECHO for %r within %.0fs -- resending once" % (cmd, echo_wait))
    time.sleep(1.0)
    m = cap.mark()
    cap.send(cmd)
    pos = cap.wait_for(cmd.encode(), echo_wait, m, "re-echo:" + cmd)
    log("resend echo %s" % ("ok byte %d" % pos if pos >= 0 else "STILL MISSING"))
    return m


def main():
    c1 = Cap("cpu1", PORTS["cpu1"])
    c2 = Cap("cpu2", PORTS["cpu2"])
    log("consoles open: cpu1=%s cpu2=%s" % (PORTS["cpu1"], PORTS["cpu2"]))
    a1, a2 = c1.mark(), c2.mark()
    log("anchors cpu1=%d cpu2=%d" % (a1, a2))

    bin_md5("preflash")
    flash_log = os.path.join(RUN, "flash.log")
    cmd = [sys.executable, os.path.join(ROOT, "scripts", "flash_program.py"),
           "--bin", BINS["cpu1"], "--bin", BINS["cpu2"],
           "--erase", "0", "--verify", "--reset-and-run",
           "--kill-debugserver"]
    log("FLASH START (one session, erase 0, verify, reset-and-run)")
    t0 = time.time()
    with open(flash_log, "wb") as f:
        rc = subprocess.call(cmd, cwd=ROOT, stdout=f, stderr=subprocess.STDOUT)
    bin_md5("postflash")
    log("FLASH DONE rc=%d elapsed=%.1fs" % (rc, time.time() - t0))
    if rc != 0:
        dump("boot_cpu1.log", c1.between(a1))
        dump("boot_cpu2.log", c2.between(a2))
        c1.close(); c2.close()
        return 3

    p1 = c1.wait_for(BANNER, 180, a1, "cpu1 banner")
    if p1 < 0:
        log("ABORT: no cpu1 banner after flash")
        dump("boot_cpu1.log", c1.between(a1))
        dump("boot_cpu2.log", c2.between(a2))
        c1.close(); c2.close()
        return 3
    log("cpu1 banner at +%.1fs (byte %d)" % (time.time() - t0, p1))
    p2 = c2.wait_for(BANNER, 120, a2, "cpu2 banner")
    log("cpu2 banner %s" % ("at +%.1fs" % (time.time() - t0) if p2 >= 0 else "NOT SEEN"))
    pr = c2.wait_for(PEER_READY, 180, a2, "peer ready")
    log("cpu2 peer ready %s" % ("at +%.1fs (byte %d)" % (time.time() - t0, pr)
                                if pr >= 0 else "NOT SEEN"))
    if pr < 0:
        dump("boot_cpu1.log", c1.between(a1))
        dump("boot_cpu2.log", c2.between(a2))
        c1.close(); c2.close()
        return 3
    pp = c1.wait_for(PROMPT, 120, p1, "cpu1 prompt")
    log("cpu1 prompt %s" % ("at byte %d" % pp if pp >= 0 else "NOT SEEN"))
    q1 = c1.wait_quiet(60, p1, settle=3.0)
    q2 = c2.wait_quiet(60, a2, settle=3.0)
    log("boot settled cpu1=%s cpu2=%s" % (q1, q2))
    dump("boot_cpu1.log", c1.between(a1, q1 if q1 > 0 else None))
    dump("boot_cpu2.log", c2.between(a2, q2 if q2 > 0 else None))

    # --- itest run all ----------------------------------------------------
    m1, m2 = send_and_confirm_echo(c1, "itest run all")
    log("SEND 'itest run all'")
    t = time.time()
    pos = c1.wait_for(b"[itest] ===== batch done", RUN_ALL_TIMEOUT, m1, "batch done")
    elapsed = time.time() - t
    if pos < 0:
        log("run all TIMEOUT %.1fs (no [itest] batch-done marker)" % elapsed)
    else:
        log("run all done %.1fs" % elapsed)
    c1.wait_quiet(60, m1, settle=5.0)
    dump("run_all_cpu1.log", c1.between(m1))
    dump("run_all_cpu2.log", c2.between(m2))

    # --- itest summary ----------------------------------------------------
    m1, m2 = send_and_confirm_echo(c1, "itest summary")
    log("SEND 'itest summary'")
    t = time.time()
    spos = c1.wait_for(b"======================================================",
                       SUMMARY_TIMEOUT, m1, "summary trailing sep")
    if spos < 0:
        spos = c1.wait_for(b"[itest] this run ->", 5, m1, "summary last row")
        log("summary done %.1fs end=%s" % (time.time() - t,
                                           "last-row-only" if spos >= 0 else "MISSING"))
    else:
        log("summary done %.1fs end=trailing-sep" % (time.time() - t))
    c1.wait_quiet(20, m1, settle=3.0)
    dump("summary_cpu1.log", c1.between(m1))
    dump("summary_cpu2.log", c2.between(m2))

    # --- itest run i3c ----------------------------------------------------
    m1, m2 = send_and_confirm_echo(c1, "itest run i3c")
    log("SEND 'itest run i3c'")
    t = time.time()
    ipos = c1.wait_for(b"[itest] ===== 'i3c' done ->", RUN_I3C_TIMEOUT, m1, "i3c done")
    if ipos < 0:
        ipos2 = c1.wait_for(b"[itest] group 'i3c'", 5, m1, "i3c group line")
        log("run i3c done %.1fs end=%s" %
            (time.time() - t, "group-line" if ipos2 >= 0 else "MISSING"))
    else:
        log("run i3c done %.1fs" % (time.time() - t))
    c1.wait_quiet(60, m1, settle=5.0)
    dump("run_i3c_cpu1.log", c1.between(m1))
    dump("run_i3c_cpu2.log", c2.between(m2))

    c1.close(); c2.close()
    log("SESSION DONE run_all_elapsed=%.1fs" % elapsed)
    return 0 if (pos >= 0 and spos >= 0 and ipos >= 0) else 4


if __name__ == "__main__":
    sys.exit(main())
