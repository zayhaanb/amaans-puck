#!/usr/bin/env python3
"""Timestamped serial log from the clock (doesn't reset the board; survives replugs).

  .venv/bin/python tools/serial_log.py /dev/cu.usbmodem14101 build/device_serial.log [minutes]
"""
import sys
import time

import serial

port, out = sys.argv[1], sys.argv[2]
minutes = float(sys.argv[3]) if len(sys.argv) > 3 else 30
end = time.time() + minutes * 60
with open(out, "a", buffering=1) as f:
    f.write(f"--- log start {time.strftime('%H:%M:%S')}\n")
    s = None
    pending = b""
    while time.time() < end:
        try:
            if s is None:
                s = serial.Serial(port, 115200, timeout=0.5)
                s.dtr = False
                s.rts = False
            pending += s.read(4096)
            *lines, pending = pending.split(b"\n")
            for line in lines:
                f.write(time.strftime("%H:%M:%S ") + line.decode("utf-8", "replace").rstrip("\r") + "\n")
        except Exception as e:  # unplugged / re-enumerating
            if s is not None:
                f.write(f"{time.strftime('%H:%M:%S')} --- port lost ({e.__class__.__name__}), retrying\n")
            s = None
            time.sleep(1)
    f.write(f"--- log end {time.strftime('%H:%M:%S')}\n")
