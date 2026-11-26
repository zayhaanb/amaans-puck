#!/usr/bin/env python3
"""Build the simulator's --mock feeds in mock_feeds/.

Starts from feeds recorded by `feed_parser.py --record` and appends synthetic
M trips at Hewes St (M14) in both directions. The recording was made at 3am,
when the M doesn't run, and the mock data has to exercise every view. The
simulator shifts all times by (now - header.timestamp), so the data stays "live".

  .venv/bin/python tools/make_mock.py
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from google.transit import gtfs_realtime_pb2  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MOCK = os.path.join(ROOT, "sim", "mock")


def add_trips(msg, route, stop, first_s, every_s, count, tag):
    ts = msg.header.timestamp
    for i in range(count):
        e = msg.entity.add()
        e.id = f"mock-{tag}-{i}"
        tu = e.trip_update
        tu.trip.trip_id = f"mock_{route}_{tag}_{i}"
        tu.trip.route_id = route
        stu = tu.stop_time_update.add()
        stu.stop_id = stop
        stu.arrival.time = ts + first_s + i * every_s
        stu.departure.time = ts + first_s + i * every_s + 30


def main():
    path = os.path.join(MOCK, "gtfs-bdfm.pb")
    msg = gtfs_realtime_pb2.FeedMessage()
    msg.ParseFromString(open(path, "rb").read())
    if any(e.id.startswith("mock-") for e in msg.entity):
        print("already augmented")
        return
    add_trips(msg, "M", "M14S", 150, 480, 20, "s")   # Manhattan-bound every 8 min
    add_trips(msg, "M", "M14N", 330, 600, 16, "n")   # Outbound every 10 min
    open(path, "wb").write(msg.SerializeToString())

    path = os.path.join(MOCK, "gtfs-jz.pb")
    msg = gtfs_realtime_pb2.FeedMessage()
    msg.ParseFromString(open(path, "rb").read())
    add_trips(msg, "J", "M14S", 420, 600, 14, "s")
    add_trips(msg, "J", "M14N", 60, 720, 12, "n")
    open(path, "wb").write(msg.SerializeToString())
    print("mock feeds augmented in", MOCK)


if __name__ == "__main__":
    main()
