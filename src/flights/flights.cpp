#include "flights/flights.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <set>

namespace flights {
namespace {

const char* kArrow = "\xE2\x86\x92";     // →
const char* kBullet = "\xE2\x80\xA2";    // •
const char* kDepMark = "\xE2\x86\x97";   // ↗
const char* kArrMark = "\xE2\x86\x98";   // ↘
const char* kPlane = "\xE2\x9C\x88";     // ✈

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && isspace(static_cast<unsigned char>(s[a]))) a++;
  while (b > a && isspace(static_cast<unsigned char>(s[b - 1]))) b--;
  return s.substr(a, b - a);
}

// Removes zero-width characters (U+200B/C/D, U+FEFF) and the ✈ glyph, and turns
// Apple's typographic spaces (NBSP "United 1218", narrow NBSP "7:25 PM", thin
// spaces) into plain spaces.
std::string clean(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); i++) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c == 0xC2 && i + 1 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0xA0) {
      out += ' ';
      i += 1;
      continue;
    }
    if (c == 0xE2 && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0x80) {
      unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
      if (c2 == 0x8B || c2 == 0x8C || c2 == 0x8D) {  // zero-width
        i += 2;
        continue;
      }
      if (c2 == 0xAF || (c2 >= 0x80 && c2 <= 0x8A)) {  // U+202F, U+2000..U+200A spaces
        out += ' ';
        i += 2;
        continue;
      }
    }
    if (c == 0xEF && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0xBB &&
        static_cast<unsigned char>(s[i + 2]) == 0xBF) {
      i += 2;
      continue;
    }
    if (s.compare(i, 3, kPlane) == 0) {
      i += 2;
      // also drop a variation selector (U+FE0F, EF B8 8F) after ✈
      if (i + 3 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0xEF &&
          static_cast<unsigned char>(s[i + 2]) == 0xB8 && static_cast<unsigned char>(s[i + 3]) == 0x8F)
        i += 3;
      continue;
    }
    out += char(c);
  }
  return out;
}

std::string upper(std::string s) {
  for (auto& c : s) c = char(toupper(static_cast<unsigned char>(c)));
  return s;
}

bool isCode(const std::string& s) {
  if (s.size() != 3) return false;
  for (char c : s)
    if (!isupper(static_cast<unsigned char>(c))) return false;
  return true;
}

// "7:25 PM MST" -> {1165, "MST"}
LocalTime parseLocal(const std::string& text) {
  LocalTime t;
  int h = 0, m = 0;
  char ampm[3] = {0};
  char zone[24] = {0};
  int n = sscanf(text.c_str(), "%d:%d %2s %23s", &h, &m, ampm, zone);
  if (n < 3) return t;
  std::string ap = upper(ampm);
  if (ap != "AM" && ap != "PM") return t;
  if (h == 12) h = 0;
  if (ap == "PM") h += 12;
  t.minutes = h * 60 + m;
  if (n >= 4) t.zone = zone;
  return t;
}

std::vector<std::string> splitLines(const std::string& s) {
  std::vector<std::string> out;
  size_t i = 0;
  while (i <= s.size()) {
    size_t e = s.find('\n', i);
    if (e == std::string::npos) e = s.size();
    out.push_back(trim(s.substr(i, e - i)));
    i = e + 1;
  }
  return out;
}

int64_t floorDiv(int64_t a, int64_t b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0))); }

std::string durationText(int64_t s) {
  int64_t m = (s + 59) / 60;  // round up: "in 1 min" until it's actually time
  char buf[32];
  if (m < 60) snprintf(buf, sizeof buf, "%lld min", (long long)m);
  else snprintf(buf, sizeof buf, "%lldh %02lldm", (long long)(m / 60), (long long)(m % 60));
  return buf;
}

}  // namespace

bool fromEvent(const ics::Event& e, Flight& f) {
  f = Flight{};
  std::string s = clean(e.summary);

  // "FLIGHT CANCELED:" (or CANCELLED) may follow a friend's "Name:" prefix.
  for (const char* marker : {"FLIGHT CANCELED:", "FLIGHT CANCELLED:"}) {
    size_t k = upper(s).find(marker);
    if (k != std::string::npos) {
      f.canceled = true;
      s.erase(k, strlen(marker));
    }
  }

  size_t arrow = s.find(kArrow);
  if (arrow == std::string::npos) return false;
  std::string before = trim(s.substr(0, arrow));
  std::string after = trim(s.substr(arrow + 3));
  if (before.size() < 3 || after.size() < 3) return false;
  f.from = before.substr(before.size() - 3);
  f.to = after.substr(0, 3);
  if (!isCode(f.from) || !isCode(f.to)) return false;

  std::string prefix = trim(before.substr(0, before.size() - 3));
  if (!prefix.empty() && prefix.back() == ':') prefix.pop_back();
  f.who = trim(prefix);

  size_t bullet = after.find(kBullet);
  f.number = trim(bullet != std::string::npos ? after.substr(bullet + 3) : after.substr(3));

  // Description details.
  std::string digits;
  for (char c : f.number)
    if (isdigit(static_cast<unsigned char>(c))) digits += c;
  for (auto& line : splitLines(clean(e.description))) {
    if (line.compare(0, 3, kDepMark) == 0) {
      f.dep = parseLocal(trim(line.substr(3)));
    } else if (line.compare(0, 3, kArrMark) == 0) {
      f.arr = parseLocal(trim(line.substr(3)));
    } else if (line.compare(0, 5, "Seat:") == 0) {
      f.seat = trim(line.substr(5));
    } else if (f.fromCity.empty() && line.find(" to ") != std::string::npos && line.find(':') == std::string::npos) {
      size_t k = line.find(" to ");
      f.fromCity = trim(line.substr(0, k));
      f.toCity = trim(line.substr(k + 4));
    } else if (f.airline.empty() && !digits.empty() && line.size() > digits.size() + 1 &&
               line.compare(line.size() - digits.size(), digits.size(), digits) == 0 &&
               line[line.size() - digits.size() - 1] == ' ') {
      f.airline = trim(line.substr(0, line.size() - digits.size() - 1));  // "United 3715" -> "United"
    }
  }

  f.uid = e.uid;
  f.depart = e.start;
  f.arrive = e.end > e.start ? e.end : e.start;
  f.depOffsetS = e.startOffsetS;
  // Departure local time from the event itself (authoritative); zone name from the
  // description if it has one, else the calendar's TZNAME.
  int64_t local = e.start + e.startOffsetS;
  int64_t mins = (local - floorDiv(local, 86400) * 86400) / 60;
  std::string zone = !f.dep.zone.empty() ? f.dep.zone : e.startZone;
  f.dep.minutes = int(mins);
  f.dep.zone = zone;
  return true;
}

std::vector<Flight> fromEvents(const std::vector<ics::Event>& events) {
  std::vector<Flight> out;
  for (auto& e : events) {
    Flight f;
    if (fromEvent(e, f)) out.push_back(f);
  }
  return out;
}

std::vector<Flight> upcoming(const std::vector<Flight>& all, int64_t now, bool includeFriends) {
  std::vector<Flight> out;
  std::set<std::string> seen;
  for (auto& f : all) {
    if (f.canceled) continue;
    if (!includeFriends && !f.who.empty()) continue;
    if (f.arrive + kLandedGraceS < now) continue;
    if (!f.uid.empty() && !seen.insert(f.uid).second) continue;
    out.push_back(f);
  }
  std::sort(out.begin(), out.end(), [](const Flight& a, const Flight& b) {
    if (a.depart != b.depart) return a.depart < b.depart;
    return a.number < b.number;
  });
  return out;
}

std::string displayName(const std::string& who) {
  std::string s = who;
  if (!s.empty()) s[0] = char(toupper(static_cast<unsigned char>(s[0])));
  return s;
}

std::string airlineCode(const Flight& f) {
  std::string code;
  for (char c : f.number) {
    if (c == ' ') break;
    if (!isalnum(static_cast<unsigned char>(c))) return "";
    code += char(toupper(static_cast<unsigned char>(c)));
  }
  return code.size() >= 2 && code.size() <= 3 ? code : "";
}

std::string dateLabel(const Flight& f) {
  static const char* wd[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  static const char* mo[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  int64_t day = floorDiv(f.depart + f.depOffsetS, 86400);
  int y, m, d;
  ics::civilFromDays(day, y, m, d);
  int w = int(((day + 4) % 7 + 7) % 7);
  char buf[24];
  snprintf(buf, sizeof buf, "%s, %s %d", wd[w], mo[m - 1], d);
  return buf;
}

std::string formatLocal(const LocalTime& t, bool clock24) {
  if (t.minutes < 0) return "";
  int h = t.minutes / 60, m = t.minutes % 60;
  char buf[32];
  if (clock24) snprintf(buf, sizeof buf, "%02d:%02d", h, m);
  else snprintf(buf, sizeof buf, "%d:%02d %s", h % 12 == 0 ? 12 : h % 12, m, h < 12 ? "AM" : "PM");
  std::string s = buf;
  if (!t.zone.empty()) s += " " + t.zone;
  return s;
}

Phase phase(const Flight& f, int64_t now) {
  if (now < f.depart) return Phase::Upcoming;
  if (now < f.arrive) return Phase::Airborne;
  return Phase::Landed;
}

std::string statusText(const Flight& f, int64_t now) {
  switch (phase(f, now)) {
    case Phase::Airborne: return "Lands in " + durationText(f.arrive - now);
    case Phase::Landed: return "Landed";
    case Phase::Upcoming: break;
  }
  int64_t left = f.depart - now;
  if (left < 18 * 3600) return "Departs in " + durationText(left);
  // Calendar days in the departure airport's zone.
  int64_t today = floorDiv(now + f.depOffsetS, 86400), depDay = floorDiv(f.depart + f.depOffsetS, 86400);
  int64_t days = depDay - today;
  if (days <= 0) return "Departs in " + durationText(left);
  if (days == 1) return "Tomorrow";
  return "In " + std::to_string(days) + " days";
}

float progress(const Flight& f, int64_t now) {
  if (now <= f.depart || f.arrive <= f.depart) return 0.0f;
  if (now >= f.arrive) return 1.0f;
  return float(now - f.depart) / float(f.arrive - f.depart);
}

}  // namespace flights
