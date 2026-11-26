#!/usr/bin/env python3
"""Build test/fixtures/flighty_sample.ics: a small, anonymized calendar in the exact
format of a real Flighty export published via iCloud (real VTIMEZONE blocks, CRLF,
75-octet folding, zero-width spaces around the arrow, Apple's no-break spaces).

  .venv/bin/python tools/make_flighty_fixture.py path/to/real_export.ics

The real export is only read for its VTIMEZONE blocks; no personal data is copied.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "test", "fixtures", "flighty_sample.ics")
ZW = "\u200b"
NB = "\u00a0"
NNB = "\u202f"


def fold(line):
    b = line.encode("utf-8")
    out, first = [], True
    while b:
        n = 75 if first else 74
        cut = min(n, len(b))
        while cut < len(b) and (b[cut] & 0xC0) == 0x80:  # don't split UTF-8 sequences
            cut -= 1
        out.append((b"" if first else b" ") + b[:cut])
        b = b[cut:]
        first = False
    return b"\r\n".join(out)


def esc(s):
    return s.replace("\\", "\\\\").replace(",", "\\,").replace(";", "\\;").replace("\n", "\\n")


def event(uid, summary, desc, start, end, location, extra=()):
    lines = ["BEGIN:VEVENT", f"DESCRIPTION:{esc(desc)}", end, start, f"LOCATION:{location}",
             f"SUMMARY:{summary}", f"UID:{uid}", "X-APPLE-CREATOR-IDENTITY:com.flightyapp.flighty"]
    lines += list(extra)
    lines.append("END:VEVENT")
    return lines


def friend_desc(airline, num, cities, dep, arr, dur):
    return (f"{airline}{NB}{num}\n{cities}\n\u2197 {dep}\n\u2198 {arr}\nFlight time {dur}\n\n"
            "Open in Flighty flighty://flight/00000000-0000-0000-0000-000000000000\n\nSynced by Flighty\nwww.flighty.app")


def mine_desc(seat, airline, num, cities):
    return (f"Booking Code: TEST01\nSeat: {seat}\n\n{airline}{NB}{num}\n{cities}\n"
            f"\u2197 10:51{NNB}AM EST\n\u2198 12:29{NNB}PM EST\nFlight time 1 hr, 38 min\n\nSynced by Flighty")


def main():
    real = open(sys.argv[1], encoding="utf-8").read().replace("\r\n", "\n")
    zones = re.findall(r"BEGIN:VTIMEZONE\n.*?END:VTIMEZONE\n", real, re.S)
    keep = [z for z in zones if re.search(r"TZID:(America/New_York|America/Chicago|Asia/Kolkata)\n", z)]
    assert len(keep) == 3, len(keep)

    ev = []
    # 1. My flight (EST, November).
    ev += event("T-1", f"\u2708 BUF{ZW}\u2192{ZW}EWR \u2022 UA 3715", mine_desc("17A", "United", 3715, "Buffalo to Newark"),
                "DTSTART;TZID=America/New_York:20261114T105100", "DTEND;TZID=America/New_York:20261114T122900",
                "Buffalo Niagara Intl.")
    # 2. Same slot, canceled (replaced by #1).
    ev += event("T-2", f"FLIGHT CANCELED: BUF{ZW}\u2192{ZW}EWR \u2022 UA 4475",
                mine_desc("17A", "United", 4475, "Buffalo to Newark"),
                "DTSTART;TZID=America/New_York:20261114T105100", "DTEND;TZID=America/New_York:20261114T122700",
                "Buffalo Niagara Intl.")
    # 3. Friend's flight, Chicago (CST), with a nested VALARM.
    ev += event("T-3", f"Jordan: \u2708 ORD{ZW}\u2192{ZW}PHX \u2022 UA 455",
                friend_desc("United", 455, "Chicago to Phoenix", f"12:55{NNB}PM CST", f"3:57{NNB}PM MST", "4 hr, 2 min"),
                "DTSTART;TZID=America/Chicago:20261108T125500", "DTEND;TZID=America/Chicago:20261108T165700",
                "Chicago O'Hare", ["BEGIN:VALARM", "ACTION:DISPLAY", "DESCRIPTION:Reminder",
                                   "TRIGGER:-PT1H", "END:VALARM"])
    # 4. Friend's flight in summer (EDT) to test DST.
    ev += event("T-4", f"amaan: \u2708 JFK{ZW}\u2192{ZW}BOM \u2022 AI 116",
                friend_desc("Air India", 116, "New York to Mumbai", f"8:30{NNB}PM EDT", f"9:05{NNB}PM GMT+5:30",
                            "15 hr, 5 min"),
                "DTSTART;TZID=America/New_York:20270715T203000", "DTEND;TZID=America/New_York:20270716T113500",
                "John F. Kennedy Intl.")
    # 5. Friend's flight departing India (no DST, +05:30).
    ev += event("T-5", f"Priya: \u2708 BOM{ZW}\u2192{ZW}FRA \u2022 LH 757",
                friend_desc("Lufthansa", 757, "Mumbai to Frankfurt", f"2:50{NNB}AM GMT+5:30", f"7:35{NNB}AM GMT+1",
                            "9 hr, 15 min"),
                "DTSTART;TZID=Asia/Kolkata:20270106T025000", "DTEND;TZID=Asia/Kolkata:20270106T120500",
                "Chhatrapati Shivaji Maharaj Intl.")
    # 6. A friend's canceled flight.
    ev += event("T-6", f"Casey: FLIGHT CANCELED: BUF{ZW}\u2192{ZW}ORD \u2022 AA 2306",
                friend_desc("American Airlines", 2306, "Buffalo to Chicago", f"6:49{NNB}PM EST", f"7:59{NNB}PM CST",
                            "2 hr, 10 min"),
                "DTSTART;TZID=America/New_York:20261211T184900", "DTEND;TZID=America/New_York:20261211T205900",
                "Buffalo Niagara Intl.")
    # 7. A UTC-timed flight event (other exporters do this).
    ev += event("T-7", f"\u2708 LGA{ZW}\u2192{ZW}ORD \u2022 AA 321", "American Airlines 321\nNew York to Chicago",
                "DTSTART:20261201T130000Z", "DTEND:20261201T153000Z", "LaGuardia")
    # 8. Not a flight.
    ev += event("T-8", "Dinner with Casey", "Somewhere nice", "DTSTART;TZID=America/New_York:20261120T190000",
                "DTEND;TZID=America/New_York:20261120T210000", "Brooklyn")

    lines = ["BEGIN:VCALENDAR", "VERSION:2.0", "PRODID:-//caldav.icloud.com//CALDAVJ 2642B1319//EN",
             "X-WR-CALNAME:Flighty"] + ev
    body = b"\r\n".join(fold(l) for l in lines) + b"\r\n"
    for z in keep:  # iCloud puts the VTIMEZONEs after the events
        body += b"\r\n".join(fold(l) for l in z.strip().split("\n")) + b"\r\n"
    body += b"END:VCALENDAR\r\n"
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    open(OUT, "wb").write(body)
    print(f"wrote {OUT} ({len(body)} bytes, {body.count(b'BEGIN:VEVENT')} events)")


if __name__ == "__main__":
    main()
