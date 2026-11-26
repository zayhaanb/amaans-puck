#!/usr/bin/env python3
"""Back up the parts of the ESP32-S3 flash that hold data, then print a restore command.

A full 16MB read over the board's built-in USB serial port runs at ~11 KB/s (~25 min),
so this reads only:
  - 0x0..0x10000: bootloader, partition table, NVS, phy_init
  - each app partition, up to the end of the app image (parsed from its segment headers)
  - each data partition, skipping 64KB blocks whose first 4KB is erased (0xFF)

  .venv/bin/python tools/backup_flash.py --port /dev/cu.usbmodem14101 [--out backups/factory]

Restore (prints the exact command at the end):
  .venv/bin/esptool --chip esp32s3 --port PORT write-flash 0x0 head.bin 0x10000 app.bin ...
"""
import argparse
import json
import os
import struct
import subprocess
import sys
import time

ESPTOOL = os.path.join(os.path.dirname(sys.executable), "esptool")


def read(port, addr, size, path):
    subprocess.run([ESPTOOL, "--chip", "esp32s3", "--port", port, "read-flash", hex(addr), hex(size), path],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    with open(path, "rb") as f:
        return f.read()


def app_image_size(port, base, tmp):
    hdr = read(port, base, 24, tmp)
    if hdr[0] != 0xE9:
        return 0
    nseg = hdr[1]
    off = 24
    for _ in range(nseg):
        seg = read(port, base + off, 8, tmp)
        _, ln = struct.unpack("<II", seg)
        off += 8 + ln
    # 1-byte checksum padded to 16, then a 32-byte SHA-256 appended by ESP-IDF.
    off = (off + 1 + 15) & ~15
    return off + 32


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", required=True)
    ap.add_argument("--out", default="backups/factory")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    tmp = os.path.join(a.out, ".tmp")
    t0 = time.time()
    parts = []

    def log(msg):
        print(f"[{time.time() - t0:6.0f}s] {msg}", flush=True)

    head = read(a.port, 0x0, 0x10000, os.path.join(a.out, "0x000000_head.bin"))
    parts.append({"offset": 0, "file": "0x000000_head.bin", "size": len(head)})
    log("read bootloader + partition table + NVS (64 KB)")

    table = head[0x8000:0x8C00]
    entries = []
    for i in range(0, len(table), 32):
        e = table[i:i + 32]
        if e[:2] != b"\xaa\x50":
            break
        typ, sub, off, size = struct.unpack("<BBII", e[2:12])
        entries.append((e[12:28].rstrip(b"\0").decode(), typ, sub, off, size))

    for name, typ, sub, off, size in entries:
        if off < 0x10000:
            continue  # already in head
        if typ == 0:  # app
            n = app_image_size(a.port, off, tmp)
            log(f"{name}: app image is {n // 1024} KB of a {size // 1024} KB partition; reading...")
            fn = f"0x{off:06x}_{name}.bin"
            read(a.port, off, n, os.path.join(a.out, fn))
            parts.append({"offset": off, "file": fn, "size": n})
            log(f"{name}: done")
        else:
            log(f"{name}: scanning {size // 0x10000} blocks for data...")
            used = []
            for blk in range(off, off + size, 0x10000):
                probe = read(a.port, blk, 0x1000, tmp)
                if probe != b"\xff" * len(probe):
                    used.append(blk)
            log(f"{name}: {len(used)} of {size // 0x10000} blocks hold data; reading...")
            # Merge consecutive blocks into runs.
            runs = []
            for blk in used:
                if runs and runs[-1][0] + runs[-1][1] == blk:
                    runs[-1][1] += 0x10000
                else:
                    runs.append([blk, 0x10000])
            for start, ln in runs:
                fn = f"0x{start:06x}_{name}.bin"
                read(a.port, start, ln, os.path.join(a.out, fn))
                parts.append({"offset": start, "file": fn, "size": ln})
                log(f"{name}: saved {ln // 1024} KB at 0x{start:06x}")

    if os.path.exists(tmp):
        os.remove(tmp)
    with open(os.path.join(a.out, "manifest.json"), "w") as f:
        json.dump({"chip": "esp32s3", "partitions": [e[0] for e in entries], "regions": parts}, f, indent=2)
    args = " ".join(f"0x{p['offset']:x} {os.path.join(a.out, p['file'])}" for p in parts)
    total = sum(p["size"] for p in parts)
    log(f"backup complete: {total // 1024} KB in {len(parts)} files")
    print("\nTo restore the factory firmware (erase first so skipped blocks are blank):")
    print(f"  .venv/bin/esptool --chip esp32s3 --port {a.port} erase-flash")
    print(f"  .venv/bin/esptool --chip esp32s3 --port {a.port} write-flash {args}")


if __name__ == "__main__":
    main()
