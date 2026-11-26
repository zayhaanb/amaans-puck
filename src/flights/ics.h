#pragma once
// Minimal iCalendar (RFC 5545) reader: VEVENTs with times resolved to UTC using
// the calendar's own VTIMEZONE definitions (so any airport's zone works without a
// tz database on the device). Only what the Flighty calendar uses is supported.
#include <cstdint>
#include <string>
#include <vector>

namespace ics {

struct Event {
  std::string uid;
  std::string summary;      // unescaped
  std::string description;  // unescaped (real newlines)
  std::string location;
  int64_t start = 0;        // UTC epoch seconds
  int64_t end = 0;
  int startOffsetS = 0;     // UTC offset of the start's zone at `start` (local = start + offset)
  std::string startZone;    // TZNAME at start, e.g. "EST" ("" if unknown)
  bool allDay = false;
};

// Parses a whole .ics document. Events whose start can't be resolved are skipped.
// `localOffset(epoch)` gives the device's own UTC offset, used for floating times.
std::vector<Event> parse(const std::string& text, int (*localOffset)(int64_t) = nullptr);

// Days since 1970-01-01 for a proleptic Gregorian date (exposed for tests/flights).
int64_t daysFromCivil(int y, int m, int d);
void civilFromDays(int64_t z, int& y, int& m, int& d);

}  // namespace ics
