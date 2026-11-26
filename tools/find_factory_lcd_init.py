#!/usr/bin/env python3
"""Recover esp_lcd ST77916 init tables from an ESP32-S3 app image (e.g. the factory
firmware backup): find known gamma bytes, find the 16-byte init records pointing at
them, walk each table and print it as CMD:datahex[/Nms] tokens.

  .venv/bin/python tools/find_factory_lcd_init.py backups/factory/0x010000_factory.bin > tools/ref/factory_lcd_init.txt
"""
import struct
import sys

img = open(sys.argv[1], "rb").read()
nseg = img[1]
off = 24
segs = []
for _ in range(nseg):
    addr, ln = struct.unpack("<II", img[off:off + 8])
    segs.append((addr, off + 8, ln))
    off += 8 + ln
for a, fo, ln in segs:
    print(f"segment load=0x{a:08x} file=0x{fo:06x} len=0x{ln:06x}")


def to_addr(fo):
    for a, sfo, ln in segs:
        if sfo <= fo < sfo + ln:
            return a + fo - sfo
    return None


def resolve(addr, n):
    for a, fo, ln in segs:
        if a <= addr and addr + n <= a + ln:
            return img[fo + addr - a: fo + addr - a + n]
    return None


def rec(fo):
    cmd, ptr, nb, dly = struct.unpack("<IIII", img[fo:fo + 16])
    if cmd > 0xFF or nb > 64 or dly > 2000:
        return None
    data = resolve(ptr, nb) if nb else b""
    if data is None and 0x3FC88000 <= ptr < 0x3FD00000:
        data = b"\x00" * nb  # zero-initialized (.bss) literal, not stored in the image
    if data is None:
        return None
    return cmd, data, dly


needles = {
    "V1-E0": bytes.fromhex("7009120c0b2738544e1915152c2f"),
    "V2-E0": bytes.fromhex("f00a1009093635334a2915152e34"),
}
seen = set()
for name, nd in needles.items():
    start = 0
    while True:
        i = img.find(nd, start)
        if i < 0:
            break
        start = i + 1
        addr = to_addr(i)
        print(f"\n{name} bytes at file 0x{i:06x} -> addr 0x{addr:08x}")
        ptr = struct.pack("<I", addr)
        k = 0
        while True:
            k = img.find(ptr, k)
            if k < 0:
                break
            fo = k - 4  # record starts 4 bytes before the data pointer
            k += 1
            if not rec(fo):
                continue
            s = fo
            while s - 16 >= 0 and rec(s - 16):
                s -= 16
            e = fo
            while e + 16 <= len(img) and rec(e + 16):
                e += 16
            if s in seen:
                continue
            seen.add(s)
            run = [rec(x) for x in range(s, e + 16, 16)]
            print(f"  table at file 0x{s:06x} (addr 0x{to_addr(s):08x}), {len(run)} commands:")
            print("  " + " ".join(f"{c:02X}:{d.hex()}" + (f"/{dl}ms" if dl else "") for c, d, dl in run))
