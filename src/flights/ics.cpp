#include "flights/ics.h"

#include <cstdlib>
#include <cstring>
#include <map>

namespace ics {

int64_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = unsigned(y - era * 400);
  const unsigned doy = (153 * unsigned(m + (m > 2 ? -3 : 9)) + 2) / 5 + unsigned(d) - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + int64_t(doe) - 719468;
}

void civilFromDays(int64_t z, int& y, int& m, int& d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = unsigned(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = int(doy - (153 * mp + 2) / 5 + 1);
  m = int(mp < 10 ? mp + 3 : mp - 9);
  y = int(int64_t(yoe) + era * 400 + (m <= 2));
}

namespace {

struct Prop {
  std::string name;
  std::map<std::string, std::string> params;
  std::string value;
};

// Unfolds continuation lines (CRLF/LF + space or tab) and splits into lines.
std::vector<std::string> unfold(const std::string& text) {
  std::vector<std::string> lines;
  std::string cur;
  size_t i = 0, n = text.size();
  while (i < n) {
    size_t e = text.find('\n', i);
    if (e == std::string::npos) e = n;
    size_t len = e - i;
    if (len && text[i + len - 1] == '\r') len--;
    std::string line = text.substr(i, len);
    if (!line.empty() && (line[0] == ' ' || line[0] == '\t')) {
      cur += line.substr(1);
    } else {
      if (!cur.empty()) lines.push_back(cur);
      cur = line;
    }
    i = e + 1;
  }
  if (!cur.empty()) lines.push_back(cur);
  return lines;
}

std::string upper(std::string s) {
  for (auto& c : s) c = char(toupper(static_cast<unsigned char>(c)));
  return s;
}

bool parseProp(const std::string& line, Prop& p) {
  // NAME *(;PARAM=value) : VALUE, where param values may be "quoted".
  size_t i = 0;
  while (i < line.size() && line[i] != ';' && line[i] != ':') i++;
  if (i >= line.size()) return false;
  p.name = upper(line.substr(0, i));
  p.params.clear();
  while (i < line.size() && line[i] == ';') {
    size_t k = ++i;
    while (i < line.size() && line[i] != '=') i++;
    std::string key = upper(line.substr(k, i - k));
    std::string val;
    if (i < line.size()) i++;
    if (i < line.size() && line[i] == '"') {
      size_t q = line.find('"', i + 1);
      if (q == std::string::npos) return false;
      val = line.substr(i + 1, q - i - 1);
      i = q + 1;
    } else {
      size_t s = i;
      while (i < line.size() && line[i] != ';' && line[i] != ':') i++;
      val = line.substr(s, i - s);
    }
    p.params[key] = val;
  }
  if (i >= line.size() || line[i] != ':') return false;
  p.value = line.substr(i + 1);
  return true;
}

std::string unescape(const std::string& v) {
  std::string out;
  out.reserve(v.size());
  for (size_t i = 0; i < v.size(); i++) {
    if (v[i] == '\\' && i + 1 < v.size()) {
      char c = v[++i];
      out += (c == 'n' || c == 'N') ? '\n' : c;
    } else {
      out += v[i];
    }
  }
  return out;
}

// "YYYYMMDD[THHMMSS[Z]]" -> wall-clock seconds since epoch (as if UTC). Returns false if malformed.
bool parseDateTime(const std::string& v, int64_t& wall, bool& utc, bool& dateOnly) {
  if (v.size() < 8) return false;
  for (int k = 0; k < 8; k++)
    if (!isdigit(static_cast<unsigned char>(v[k]))) return false;
  int y = atoi(v.substr(0, 4).c_str()), mo = atoi(v.substr(4, 2).c_str()), d = atoi(v.substr(6, 2).c_str());
  int h = 0, mi = 0, s = 0;
  dateOnly = v.size() == 8;
  utc = false;
  if (!dateOnly) {
    if (v.size() < 15 || v[8] != 'T') return false;
    h = atoi(v.substr(9, 2).c_str());
    mi = atoi(v.substr(11, 2).c_str());
    s = atoi(v.substr(13, 2).c_str());
    utc = v.size() > 15 && v[15] == 'Z';
  }
  wall = daysFromCivil(y, mo, d) * 86400 + h * 3600 + mi * 60 + s;
  return true;
}

int parseOffset(const std::string& v) {  // "+0530", "-0400", "-072818"
  if (v.size() < 5) return 0;
  int sign = v[0] == '-' ? -1 : 1;
  int h = atoi(v.substr(1, 2).c_str()), m = atoi(v.substr(3, 2).c_str());
  int s = v.size() >= 7 ? atoi(v.substr(5, 2).c_str()) : 0;
  return sign * (h * 3600 + m * 60 + s);
}

// One STANDARD/DAYLIGHT observance of a VTIMEZONE.
struct Observance {
  int64_t startWall = 0;  // DTSTART (local wall time in the "from" offset)
  int offsetFrom = 0, offsetTo = 0;
  std::string name;
  std::vector<int64_t> rdates;  // extra onsets (wall)
  // RRULE (yearly only)
  bool yearly = false;
  int byMonth = 0;
  int byDayN = 0;        // 1..5, -1..-5; 0 = none
  int byDayWd = -1;      // 0=SU..6=SA
  std::vector<int> byMonthDay;
  int64_t untilUtc = INT64_MAX;
};

struct Zone {
  std::vector<Observance> obs;
};

int64_t floorDiv(int64_t a, int64_t b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0))); }

int weekday(int64_t days) {  // 0 = Sunday
  int64_t w = (days + 4) % 7;  // 1970-01-01 was a Thursday
  return int(w < 0 ? w + 7 : w);
}

// Onset (wall) of `o`'s yearly rule in year `y`, or INT64_MIN if none.
int64_t ruleOnset(const Observance& o, int y) {
  int sy, sm, sd;
  int64_t startDay = floorDiv(o.startWall, 86400);
  civilFromDays(startDay, sy, sm, sd);
  if (y < sy || !o.byMonth) return INT64_MIN;
  int64_t tod = o.startWall - startDay * 86400;
  int64_t first = daysFromCivil(y, o.byMonth, 1);
  int64_t next = o.byMonth == 12 ? daysFromCivil(y + 1, 1, 1) : daysFromCivil(y, o.byMonth + 1, 1);
  int64_t day = INT64_MIN;
  if (!o.byMonthDay.empty() && o.byDayWd >= 0) {  // e.g. BYMONTHDAY=8..14;BYDAY=SU
    for (int md : o.byMonthDay) {
      int64_t d = first + md - 1;
      if (d < next && weekday(d) == o.byDayWd) {
        day = d;
        break;
      }
    }
  } else if (o.byDayWd >= 0 && o.byDayN > 0) {
    int64_t d = first + ((o.byDayWd - weekday(first)) + 7) % 7;
    day = d + 7 * (o.byDayN - 1);
    if (day >= next) return INT64_MIN;
  } else if (o.byDayWd >= 0 && o.byDayN < 0) {
    int64_t last = next - 1;
    int64_t d = last - ((weekday(last) - o.byDayWd) + 7) % 7;
    day = d - 7 * (-o.byDayN - 1);
    if (day < first) return INT64_MIN;
  } else if (!o.byMonthDay.empty()) {
    day = first + o.byMonthDay[0] - 1;
  } else {
    day = daysFromCivil(y, o.byMonth, sd);
  }
  if (day == INT64_MIN) return INT64_MIN;
  int64_t onset = day * 86400 + tod;
  if (onset < o.startWall) return INT64_MIN;
  if (onset - o.offsetFrom > o.untilUtc) return INT64_MIN;  // UNTIL is UTC
  return onset;
}

// Finds the observance in effect at local wall time `wall`.
const Observance* observanceAt(const Zone& z, int64_t wall) {
  const Observance* best = nullptr;
  int64_t bestOnset = INT64_MIN;
  int y, m, d;
  civilFromDays(floorDiv(wall, 86400), y, m, d);
  for (auto& o : z.obs) {
    auto consider = [&](int64_t onset) {
      if (onset != INT64_MIN && onset <= wall && onset > bestOnset) {
        bestOnset = onset;
        best = &o;
      }
    };
    consider(o.startWall);
    for (int64_t r : o.rdates) consider(r);
    if (o.yearly) {
      consider(ruleOnset(o, y - 1));
      consider(ruleOnset(o, y));
    }
  }
  return best;
}

void parseRrule(const std::string& v, Observance& o) {
  size_t i = 0;
  while (i < v.size()) {
    size_t e = v.find(';', i);
    if (e == std::string::npos) e = v.size();
    std::string part = v.substr(i, e - i);
    size_t eq = part.find('=');
    if (eq != std::string::npos) {
      std::string k = upper(part.substr(0, eq)), val = part.substr(eq + 1);
      if (k == "FREQ") o.yearly = upper(val) == "YEARLY";
      else if (k == "BYMONTH") o.byMonth = atoi(val.c_str());
      else if (k == "BYDAY") {
        static const char* names[] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
        std::string wd = upper(val.size() >= 2 ? val.substr(val.size() - 2) : val);
        for (int k2 = 0; k2 < 7; k2++)
          if (wd == names[k2]) o.byDayWd = k2;
        std::string num = val.substr(0, val.size() >= 2 ? val.size() - 2 : 0);
        o.byDayN = num.empty() ? 0 : atoi(num.c_str());
      } else if (k == "BYMONTHDAY") {
        size_t j = 0;
        while (j < val.size()) {
          size_t c = val.find(',', j);
          if (c == std::string::npos) c = val.size();
          o.byMonthDay.push_back(atoi(val.substr(j, c - j).c_str()));
          j = c + 1;
        }
      } else if (k == "UNTIL") {
        int64_t w;
        bool utc, dateOnly;
        if (parseDateTime(val, w, utc, dateOnly)) o.untilUtc = w;
      }
    }
    i = e + 1;
  }
}

}  // namespace

std::vector<Event> parse(const std::string& text, int (*localOffset)(int64_t)) {
  std::vector<std::string> lines = unfold(text);
  std::map<std::string, Zone> zones;

  // Pass 1: time zones (they may appear after the events that use them).
  {
    Zone* zone = nullptr;
    Observance* ob = nullptr;
    std::string tzid;
    Zone pending;
    for (auto& line : lines) {
      Prop p;
      if (!parseProp(line, p)) continue;
      if (p.name == "BEGIN" && upper(p.value) == "VTIMEZONE") {
        pending = Zone{};
        zone = &pending;
        tzid.clear();
      } else if (zone && p.name == "END" && upper(p.value) == "VTIMEZONE") {
        if (!tzid.empty()) zones[tzid] = pending;
        zone = nullptr;
      } else if (zone && p.name == "TZID") {
        tzid = p.value;
      } else if (zone && p.name == "BEGIN" && (upper(p.value) == "STANDARD" || upper(p.value) == "DAYLIGHT")) {
        zone->obs.emplace_back();
        ob = &zone->obs.back();
      } else if (zone && p.name == "END" && (upper(p.value) == "STANDARD" || upper(p.value) == "DAYLIGHT")) {
        ob = nullptr;
      } else if (ob) {
        int64_t w;
        bool utc, dateOnly;
        if (p.name == "DTSTART" && parseDateTime(p.value, w, utc, dateOnly)) ob->startWall = w;
        else if (p.name == "TZOFFSETFROM") ob->offsetFrom = parseOffset(p.value);
        else if (p.name == "TZOFFSETTO") ob->offsetTo = parseOffset(p.value);
        else if (p.name == "TZNAME") ob->name = p.value;
        else if (p.name == "RRULE") parseRrule(p.value, *ob);
        else if (p.name == "RDATE") {
          size_t j = 0;
          while (j < p.value.size()) {
            size_t c = p.value.find(',', j);
            if (c == std::string::npos) c = p.value.size();
            if (parseDateTime(p.value.substr(j, c - j), w, utc, dateOnly)) ob->rdates.push_back(w);
            j = c + 1;
          }
        }
      }
    }
  }

  // Resolves a DTSTART/DTEND property to UTC; offset/zone name out-params optional.
  auto resolve = [&](const Prop& p, int64_t& utcOut, int* offOut, std::string* nameOut, bool* allDay) {
    int64_t wall;
    bool utc, dateOnly;
    if (!parseDateTime(p.value, wall, utc, dateOnly)) return false;
    if (allDay) *allDay = dateOnly;
    int off = 0;
    std::string name;
    if (utc) {
      // No airport zone given: show it in the device's own local time.
      off = localOffset ? localOffset(wall) : 0;
      name = localOffset ? "" : "UTC";
      utcOut = wall;
      if (offOut) *offOut = off;
      if (nameOut) *nameOut = name;
      return true;
    } else {
      auto tz = p.params.find("TZID");
      auto z = tz == p.params.end() ? zones.end() : zones.find(tz->second);
      if (z != zones.end()) {
        const Observance* o = observanceAt(z->second, wall);
        if (o) {
          off = o->offsetTo;
          name = o->name;
        }
      } else if (localOffset) {
        off = localOffset(wall);  // floating / unknown zone: device local time
      }
    }
    utcOut = wall - off;
    if (offOut) *offOut = off;
    if (nameOut) *nameOut = name;
    return true;
  };

  // Pass 2: events.
  std::vector<Event> events;
  bool inEvent = false;
  int depth = 0;  // nested components inside VEVENT (e.g. VALARM)
  Event ev;
  bool haveStart = false, haveEnd = false;
  for (auto& line : lines) {
    Prop p;
    if (!parseProp(line, p)) continue;
    if (p.name == "BEGIN") {
      if (upper(p.value) == "VEVENT" && !inEvent) {
        inEvent = true;
        depth = 0;
        ev = Event{};
        haveStart = haveEnd = false;
      } else if (inEvent) {
        depth++;
      }
      continue;
    }
    if (p.name == "END") {
      if (inEvent && depth > 0) {
        depth--;
      } else if (inEvent && upper(p.value) == "VEVENT") {
        inEvent = false;
        if (haveStart) {
          if (!haveEnd) ev.end = ev.start;
          events.push_back(ev);
        }
      }
      continue;
    }
    if (!inEvent || depth > 0) continue;
    if (p.name == "SUMMARY") ev.summary = unescape(p.value);
    else if (p.name == "DESCRIPTION") ev.description = unescape(p.value);
    else if (p.name == "LOCATION") ev.location = unescape(p.value);
    else if (p.name == "UID") ev.uid = p.value;
    else if (p.name == "DTSTART") haveStart = resolve(p, ev.start, &ev.startOffsetS, &ev.startZone, &ev.allDay);
    else if (p.name == "DTEND") haveEnd = resolve(p, ev.end, nullptr, nullptr, nullptr);
  }
  return events;
}

}  // namespace ics
