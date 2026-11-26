#!/usr/bin/env python3
"""Prototype GTFS-realtime parser: print live arrivals for a station in all four
favorite combinations (station / +direction / +line / +line+direction).

  .venv/bin/python tools/feed_parser.py                 # Hewes St, defaults
  .venv/bin/python tools/feed_parser.py --station M14 --line M --walk 3
  .venv/bin/python tools/feed_parser.py --survey        # which routes appear in which feed
  .venv/bin/python tools/feed_parser.py --record        # save feeds for the simulator's --mock

Reference implementation for src/gtfs (same filtering rules).
"""
import argparse
import json
import os
import sys
import time
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mta import FEEDS, ROUTE_TO_FEED, base_route, feed_url  # noqa: E402
from google.transit import gtfs_realtime_pb2  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MOCK_DIR = os.path.join(ROOT, "sim", "mock")


def fetch(feed):
    req = urllib.request.Request(feed_url(feed), headers={"User-Agent": "subway-clock/0.1"})
    with urllib.request.urlopen(req, timeout=20) as r:
        return r.read()


def decode(raw):
    msg = gtfs_realtime_pb2.FeedMessage()
    msg.ParseFromString(raw)
    out = []
    for e in msg.entity:
        if not e.HasField("trip_update"):
            continue
        route = base_route(e.trip_update.trip.route_id)
        for stu in e.trip_update.stop_time_update:
            t = stu.arrival.time if stu.HasField("arrival") and stu.arrival.time else stu.departure.time
            if t:
                out.append((route, stu.stop_id, t))
    return msg.header.timestamp, out


def filter_arrivals(arrivals, station, line=None, direction=None, walk_min=0, now=None):
    now = now or time.time()
    res = []
    for route, stop, t in arrivals:
        if stop[:-1] != station or stop[-1] not in "NS":
            continue
        if line and route != line:
            continue
        if direction and stop[-1] != direction:
            continue
        if t - now < walk_min * 60:
            continue
        res.append((t, route, stop[-1]))
    res.sort()
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--station", default="M14")
    ap.add_argument("--line", default="M")
    ap.add_argument("--walk", type=int, default=0)
    ap.add_argument("--survey", action="store_true")
    ap.add_argument("--record", action="store_true")
    a = ap.parse_args()

    if a.survey:
        for feed, expected in FEEDS.items():
            try:
                ts, arr = decode(fetch(feed))
                seen = sorted({r for r, _, _ in arr})
                print(f"{feed:16s} ok  age={int(time.time() - ts)}s  routes={seen}  (expected {expected})")
            except Exception as ex:  # noqa: BLE001
                print(f"{feed:16s} FAIL {ex}")
        return

    stations = json.load(open(os.path.join(ROOT, "data", "stations.json")))["stations"]
    st = next(s for s in stations if s["id"] == a.station)
    labels = {"N": st["n"], "S": st["s"]}
    feeds = sorted({ROUTE_TO_FEED[r] for r in st["routes"]})
    print(f"{st['name']} ({st['id']})  routes={st['routes']}  N='{st['n']}'  S='{st['s']}'  feeds={feeds}")

    arrivals = []
    for feed in feeds:
        raw = fetch(feed)
        ts, arr = decode(raw)
        print(f"  {feed}: {len(raw)} bytes, {len(arr)} stop-time updates, header age {int(time.time() - ts)}s")
        arrivals += arr
        if a.record:
            os.makedirs(MOCK_DIR, exist_ok=True)
            with open(os.path.join(MOCK_DIR, feed.split("/")[1] + ".pb"), "wb") as f:
                f.write(raw)
    if a.record:
        print(f"  recorded to {MOCK_DIR}")

    now = time.time()
    manhattan = next((d for d, l in labels.items() if "Manhattan" in l), "S")
    combos = [
        ("Station only", None, None),
        (f"Station + direction ({labels[manhattan]})", None, manhattan),
        (f"Station + line ({a.line})", a.line, None),
        (f"Station + line + direction ({a.line}, {labels[manhattan]})", a.line, manhattan),
    ]
    for title, line, d in combos:
        res = filter_arrivals(arrivals, st["id"], line, d, a.walk, now)
        print(f"\n== {title}  (walk {a.walk} min) ==")
        if not res:
            print("  no trains scheduled")
        for t, route, dr in res[:8]:
            mins = int((t - now) // 60)
            print(f"  [{route}] {labels[dr]:28s} {mins:3d} min  ({time.strftime('%H:%M', time.localtime(t))})")


if __name__ == "__main__":
    main()
