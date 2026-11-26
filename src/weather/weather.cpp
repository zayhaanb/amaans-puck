#include "weather/weather.h"

#include <ArduinoJson.h>

#include <cctype>
#include <cmath>
#include <cstdio>

namespace weather {

static int64_t floorDiv(int64_t a, int64_t b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0))); }

std::string forecastUrl(double lat, double lon, bool fahrenheit) {
  char buf[512];
  snprintf(buf, sizeof buf,
           "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,apparent_temperature,weather_code,is_day,wind_speed_10m,relative_humidity_2m"
           "&hourly=temperature_2m,weather_code,precipitation_probability,is_day"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
           "&temperature_unit=%s&wind_speed_unit=%s&timezone=auto&timeformat=unixtime&forecast_days=4",
           lat, lon, fahrenheit ? "fahrenheit" : "celsius", fahrenheit ? "mph" : "kmh");
  return buf;
}

bool parseForecast(const std::string& json, Forecast& out, std::string& error) {
  JsonDocument doc;
  DeserializationError e = deserializeJson(doc, json);
  if (e) {
    error = std::string("bad forecast JSON: ") + e.c_str();
    return false;
  }
  if (doc["error"] | false) {
    error = std::string("Open-Meteo: ") + (doc["reason"] | "error");
    return false;
  }
  JsonObjectConst cur = doc["current"], hourly = doc["hourly"], daily = doc["daily"];
  if (cur.isNull() || hourly.isNull() || daily.isNull()) {
    error = "forecast is missing current/hourly/daily";
    return false;
  }
  Forecast f;
  f.utcOffsetS = doc["utc_offset_seconds"] | 0;
  f.now.temp = cur["temperature_2m"] | 0.0f;
  f.now.feels = cur["apparent_temperature"] | f.now.temp;
  f.now.code = cur["weather_code"] | 0;
  f.now.isDay = (cur["is_day"] | 1) != 0;
  f.now.wind = cur["wind_speed_10m"] | 0.0f;
  f.now.humidity = cur["relative_humidity_2m"] | 0;

  JsonArrayConst ht = hourly["time"], htemp = hourly["temperature_2m"], hcode = hourly["weather_code"],
                 hpp = hourly["precipitation_probability"], hday = hourly["is_day"];
  for (size_t i = 0; i < ht.size(); i++) {
    Hour h;
    h.time = ht[i] | int64_t(0);
    h.temp = htemp[i] | 0.0f;
    h.code = hcode[i] | 0;
    h.precipProb = hpp[i] | 0;  // null (unknown) -> 0
    h.isDay = (hday[i] | 1) != 0;
    if (h.time) f.hours.push_back(h);
  }
  JsonArrayConst dt = daily["time"], dmax = daily["temperature_2m_max"], dmin = daily["temperature_2m_min"],
                 dcode = daily["weather_code"], dpp = daily["precipitation_probability_max"];
  for (size_t i = 0; i < dt.size(); i++) {
    Day d;
    d.time = dt[i] | int64_t(0);
    d.hi = dmax[i] | 0.0f;
    d.lo = dmin[i] | 0.0f;
    d.code = dcode[i] | 0;
    d.precipProb = dpp[i] | 0;
    if (d.time) f.days.push_back(d);
  }
  if (f.hours.empty() || f.days.empty()) {
    error = "forecast has no hours/days";
    return false;
  }
  out = f;
  return true;
}

std::string urlEncode(const std::string& s) {
  static const char* hexd = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += char(c);
    } else {
      out += '%';
      out += hexd[c >> 4];
      out += hexd[c & 15];
    }
  }
  return out;
}

std::string geocodeUrl(const std::string& q) {
  return "https://geocoding-api.open-meteo.com/v1/search?count=6&language=en&format=json&name=" + urlEncode(q);
}

bool parseGeocode(const std::string& json, std::vector<Place>& out, std::string& error) {
  // Results carry long postcode lists; keep only what's needed.
  JsonDocument filter;
  JsonObject r = filter["results"][0].to<JsonObject>();
  for (const char* k : {"name", "admin1", "country", "latitude", "longitude"}) r[k] = true;
  filter["error"] = true;
  filter["reason"] = true;
  JsonDocument doc;
  DeserializationError e = deserializeJson(doc, json, DeserializationOption::Filter(filter));
  if (e) {
    error = std::string("bad search JSON: ") + e.c_str();
    return false;
  }
  if (doc["error"] | false) {
    error = std::string("Open-Meteo: ") + (doc["reason"] | "error");
    return false;
  }
  out.clear();
  for (JsonObjectConst o : doc["results"].as<JsonArrayConst>()) {
    Place p;
    p.name = o["name"] | "";
    p.region = o["admin1"] | "";
    p.country = o["country"] | "";
    p.lat = o["latitude"] | 0.0;
    p.lon = o["longitude"] | 0.0;
    if (!p.name.empty()) out.push_back(p);
  }
  return true;
}

Icon iconFor(int c) {
  if (c == 0) return Icon::Clear;
  if (c == 1 || c == 2) return Icon::PartlyCloudy;
  if (c == 3) return Icon::Cloudy;
  if (c == 45 || c == 48) return Icon::Fog;
  if (c >= 51 && c <= 57) return Icon::Drizzle;
  if ((c >= 61 && c <= 67) || (c >= 80 && c <= 82)) return Icon::Rain;
  if ((c >= 71 && c <= 77) || c == 85 || c == 86) return Icon::Snow;
  if (c >= 95) return Icon::Thunder;
  return Icon::Cloudy;
}

const char* describe(int c) {
  switch (c) {
    case 0: return "Clear";
    case 1: return "Mostly clear";
    case 2: return "Partly cloudy";
    case 3: return "Cloudy";
    case 45: return "Fog";
    case 48: return "Freezing fog";
    case 51: return "Light drizzle";
    case 53: return "Drizzle";
    case 55: return "Heavy drizzle";
    case 56:
    case 57: return "Freezing drizzle";
    case 61: return "Light rain";
    case 63: return "Rain";
    case 65: return "Heavy rain";
    case 66:
    case 67: return "Freezing rain";
    case 71: return "Light snow";
    case 73: return "Snow";
    case 75: return "Heavy snow";
    case 77: return "Snow grains";
    case 80: return "Showers";
    case 81: return "Rain showers";
    case 82: return "Heavy showers";
    case 85:
    case 86: return "Snow showers";
    case 95: return "Thunderstorm";
    case 96:
    case 99: return "Thunderstorm, hail";
  }
  return "";
}

std::vector<Hour> nextHours(const Forecast& f, int64_t now, size_t n) {
  std::vector<Hour> out;
  for (auto& h : f.hours) {
    if (h.time + 3600 <= now) continue;  // hour already over
    out.push_back(h);
    if (out.size() >= n) break;
  }
  return out;
}

std::string dayLabel(const Forecast& f, const Day& d, int64_t now) {
  static const char* wd[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  int64_t day = floorDiv(d.time + f.utcOffsetS + 43200, 86400);  // +12 h: robust to DST-shifted midnights
  int64_t today = floorDiv(now + f.utcOffsetS, 86400);
  if (day == today) return "Today";
  return wd[((day + 4) % 7 + 7) % 7];
}

std::string hourLabel(const Forecast& f, const Hour& h, int64_t now, bool clock24) {
  if (h.time <= now && now < h.time + 3600) return "Now";
  int64_t local = h.time + f.utcOffsetS;
  int hr = int(((local / 3600) % 24 + 24) % 24);
  char buf[8];
  if (clock24) snprintf(buf, sizeof buf, "%02d", hr);
  else snprintf(buf, sizeof buf, "%d%s", hr % 12 == 0 ? 12 : hr % 12, hr < 12 ? "AM" : "PM");
  return buf;
}

}  // namespace weather
