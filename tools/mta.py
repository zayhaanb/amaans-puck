"""Shared MTA constants for the Python tools.

Feed URLs verified 2026-10-28: no API key required (plain GET returns protobuf).
"""

FEED_BASE = "https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/"

# Feed path -> routes it carries. Verified against live feeds with
# `tools/feed_parser.py --survey` on 2026-10-28: the 7 is in nyct/gtfs (nyct/gtfs-7
# returns S3 NoSuchKey) and the Franklin Av shuttle (FS) is in nyct/gtfs-bdfm.
FEEDS = {
    "nyct/gtfs": ["1", "2", "3", "4", "5", "6", "6X", "7", "7X", "GS"],
    "nyct/gtfs-ace": ["A", "C", "E", "H"],
    "nyct/gtfs-bdfm": ["B", "D", "F", "FX", "M", "FS"],
    "nyct/gtfs-g": ["G"],
    "nyct/gtfs-jz": ["J", "Z"],
    "nyct/gtfs-nqrw": ["N", "Q", "R", "W"],
    "nyct/gtfs-l": ["L"],
    "nyct/gtfs-si": ["SI"],
}

ROUTE_TO_FEED = {r: f for f, rs in FEEDS.items() for r in rs}

# Express variants share a bullet (and a favorite) with their base route.
ROUTE_ALIAS = {"6X": "6", "7X": "7", "FX": "F"}

# Canonical display order for route chips / bullets.
ROUTE_ORDER = ["1", "2", "3", "4", "5", "6", "7", "A", "C", "E", "B", "D", "F", "M",
               "G", "J", "Z", "L", "N", "Q", "R", "W", "GS", "FS", "H", "SI"]

# Letter shown inside the bullet.
ROUTE_LABEL = {"GS": "S", "FS": "S", "H": "S", "SI": "SIR"}


def base_route(route_id: str) -> str:
    return ROUTE_ALIAS.get(route_id, route_id)


def feed_url(feed: str) -> str:
    return FEED_BASE + feed.replace("/", "%2F")
