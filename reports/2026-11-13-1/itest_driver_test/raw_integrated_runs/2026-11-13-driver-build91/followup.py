#!/usr/bin/env python3
"""Follow-up: send one command on cpu1 after the main session, capture both UARTs.

The main session's `itest summary` send was swallowed while the cpu2 RLOG relay
was still draining; the shell was idle afterwards with no echo. Re-send it here
and keep the raw capture as the authoritative post-i3c summary.
"""
import os
import re
import sys
import threading
import time

import serial

RUN = os.path.dirname(os.path.abspath(__file__))
PORTS = {"cpu1": "COM16", "cpu2": "COM18"}
ANSI = re.compile(rb"\x1b\[[0-9;?]*[A-Za-z]")
CMD = sys.argv[1] if len(sys.argv) > 1 else "itest summary"
TAG = sys.argv[2] if len(sys.argv) > 2 else "summary2"
WAIT = float(sys.argv[3]) if len(sys.argv) > 3 else 40.0


def log(msg):
    line = "[%s] %s" % (time.strftime("%H:%M:%S"), msg)
    print(line, flush=True)
    with open(os.path.join(RUN, "events.log"), "a", encoding="utf-8") as f:
        f.write(line + "\n")


class Cap:
    def __init__(self, name, port):
        self.name = name
        self.path = os.path.join(RUN, "%s_cpu1.log" % TAG) if name == "cpu1" \
            else os.path.join(RUN, "%s_cpu2.log" % TAG)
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


def main():
    c1 = Cap("cpu1", PORTS["cpu1"])
    c2 = Cap("cpu2", PORTS["cpu2"])
    log("follow-up consoles open")
    time.sleep(1.0)
    m1 = c1.mark()
    log("SEND %r" % CMD)
    c1.send(CMD)
    t0 = time.time()
    while time.time() - t0 < WAIT:
        time.sleep(0.5)
    log("capture window done %.1fs cpu1=%d bytes cpu2=%d bytes" %
        (time.time() - t0, c1.size() - m1, c2.size()))
    c1.close(); c2.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
