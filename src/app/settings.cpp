#include "app/settings.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace app {

std::vector<AppEntry> defaultApps() { return {{kAppSubway, true}, {kAppWeather, true}, {kAppFlighty, true}}; }

bool isKnownApp(const std::string& id) { return id == kAppSubway || id == kAppFlighty || id == kAppWeather; }

bool validCalendarUrl(const std::string& u) {
  if (u.empty()) return true;
  if (u.size() > kMaxUrlLength) return false;
  for (const char* scheme : {"https://", "http://", "webcal://", "webcals://"})
    if (u.rfind(scheme, 0) == 0 && u.size() > strlen(scheme)) return true;
  return false;
}

std::string calendarFetchUrl(const std::string& u) {
  if (u.rfind("webcals://", 0) == 0) return "https://" + u.substr(10);
  if (u.rfind("webcal://", 0) == 0) return "https://" + u.substr(9);
  return u;
}

Settings defaultSettings() {
  Settings s;
  s.apps = defaultApps();
  // Hewes St (M14), all lines, both directions: Big Bullet and Countdown Ring.
  s.favorites.push_back({"M14", "", 0, 0, "big"});
  s.favorites.push_back({"M14", "", 0, 0, "ring"});
  return s;
}

bool isOldDefaultFavorites(const std::vector<Favorite>& favs) {
  auto same = [&](const std::vector<Favorite>& seed) {
    if (favs.size() != seed.size()) return false;
    for (size_t i = 0; i < seed.size(); i++) {
      const Favorite &a = favs[i], &b = seed[i];
      if (a.station != b.station || a.route != b.route || a.dir != b.dir || a.walkMin != b.walkMin) return false;
      if (!a.view.empty() && a.view != b.view && !b.view.empty()) return false;
    }
    return true;
  };
  // 2026-10-28 seeds (one per favorite type, no views) and the 2026-11-05 seeds.
  return same({{"M14", "", 0, 0, ""}, {"M14", "", 'S', 0, ""}, {"M14", "M", 0, 0, ""}, {"M14", "M", 'S', 0, ""}}) ||
         same({{"M14", "M", 'S', 0, "big"}, {"M14", "M", 'S', 0, "ring"}, {"M14", "", 0, 0, "board"}});
}

std::string formatHHMM(int m) {
  char buf[8];
  snprintf(buf, sizeof buf, "%02d:%02d", (m / 60) % 24, m % 60);
  return buf;
}

bool parseHHMM(const std::string& s, int& m) {
  int h = 0, mi = 0;
  char extra;
  if (sscanf(s.c_str(), "%d:%d%c", &h, &mi, &extra) != 2) return false;
  if (h < 0 || h > 23 || mi < 0 || mi > 59) return false;
  m = h * 60 + mi;
  return true;
}

std::string toJson(const Settings& s) {
  JsonDocument doc;
  JsonArray apps = doc["apps"].to<JsonArray>();
  for (auto& a : s.apps) {
    JsonObject o = apps.add<JsonObject>();
    o["id"] = a.id;
    o["on"] = a.enabled;
    o["screens"] = a.rotateScreens;
  }
  JsonObject rot = doc["rotate"].to<JsonObject>();
  rot["on"] = s.rotate.enabled;
  rot["seconds"] = s.rotate.seconds;
  JsonObject fl = doc["flighty"].to<JsonObject>();
  fl["url"] = s.flighty.calendarUrl;
  fl["friends"] = s.flighty.showFriends;
  JsonObject wx = doc["weather"].to<JsonObject>();
  wx["place"] = s.weather.place;
  wx["lat"] = s.weather.lat;
  wx["lon"] = s.weather.lon;
  wx["units"] = s.weather.fahrenheit ? "f" : "c";
  JsonArray favs = doc["favorites"].to<JsonArray>();
  for (auto& f : s.favorites) {
    JsonObject o = favs.add<JsonObject>();
    o["station"] = f.station;
    o["route"] = f.route;
    o["dir"] = f.dir ? std::string(1, f.dir) : std::string();
    o["walk"] = f.walkMin;
    o["view"] = f.view;
  }
  doc["startup"] = s.startup;
  JsonObject d = doc["display"].to<JsonObject>();
  d["brightness"] = s.brightness;
  d["clock24"] = s.clock24;
  JsonObject n = d["night"].to<JsonObject>();
  n["enabled"] = s.night.enabled;
  n["start"] = formatHHMM(s.night.startMin);
  n["end"] = formatHHMM(s.night.endMin);
  n["mode"] = s.night.off ? "off" : "dim";
  n["dimLevel"] = s.night.dimLevel;
  std::string out;
  serializeJson(doc, out);
  return out;
}

bool fromJson(const std::string& json, Settings& out, std::string& error) {
  JsonDocument doc;
  DeserializationError e = deserializeJson(doc, json);
  if (e) {
    error = std::string("invalid JSON: ") + e.c_str();
    return false;
  }
  Settings s;
  // Apps: known ids once each, in the given order; apps this device hasn't seen
  // before (added by a firmware update) are appended, turned on.
  JsonArrayConst apps = doc["apps"].as<JsonArrayConst>();
  for (JsonObjectConst o : apps) {
    std::string id = o["id"] | "";
    bool dup = false;
    for (auto& a : s.apps) dup |= a.id == id;
    int screens = std::max(0, std::min(kRotateMaxScreens, int(o["screens"] | 0)));
    if (isKnownApp(id) && !dup) s.apps.push_back({id, o["on"] | true, screens});
  }
  for (auto& d : defaultApps()) {
    bool have = false;
    for (auto& a : s.apps) have |= a.id == d.id;
    if (!have) s.apps.push_back({d.id, true, 0});
  }
  bool anyOn = false;
  for (auto& a : s.apps) anyOn |= a.enabled;
  if (!anyOn) {
    error = "turn on at least one app";
    return false;
  }
  JsonObjectConst rot = doc["rotate"];
  s.rotate.enabled = rot["on"] | false;
  s.rotate.seconds = std::max(kRotateMinS, std::min(kRotateMaxS, int(rot["seconds"] | 10)));
  JsonObjectConst wx = doc["weather"];
  if (!wx.isNull()) {
    s.weather.place = wx["place"] | s.weather.place;
    s.weather.lat = wx["lat"] | s.weather.lat;
    s.weather.lon = wx["lon"] | s.weather.lon;
    s.weather.fahrenheit = std::string(wx["units"] | "f") != "c";
    if (s.weather.lat < -90 || s.weather.lat > 90 || s.weather.lon < -180 || s.weather.lon > 180) {
      error = "weather location is out of range";
      return false;
    }
    if (s.weather.place.size() > 40) s.weather.place.resize(40);
  }
  JsonObjectConst fl = doc["flighty"];
  s.flighty.calendarUrl = fl["url"] | "";
  s.flighty.showFriends = fl["friends"] | true;
  while (!s.flighty.calendarUrl.empty() && isspace(static_cast<unsigned char>(s.flighty.calendarUrl.back())))
    s.flighty.calendarUrl.pop_back();
  while (!s.flighty.calendarUrl.empty() && isspace(static_cast<unsigned char>(s.flighty.calendarUrl[0])))
    s.flighty.calendarUrl.erase(0, 1);
  if (!validCalendarUrl(s.flighty.calendarUrl)) {
    error = "calendar link must start with https:// or webcal://";
    return false;
  }

  JsonArrayConst favs = doc["favorites"].as<JsonArrayConst>();
  if (favs.isNull()) {
    error = "missing favorites";
    return false;
  }
  for (JsonObjectConst o : favs) {
    Favorite f;
    f.station = o["station"] | "";
    f.route = o["route"] | "";
    std::string dir = o["dir"] | "";
    f.dir = dir.empty() ? 0 : dir[0];
    f.walkMin = o["walk"] | 0;
    f.view = o["view"] | "";
    if (!isValid(f)) {
      error = "invalid favorite: station '" + f.station + "' route '" + f.route + "'";
      return false;
    }
    View v;
    if (!f.view.empty() && !viewFromId(f.view, v)) f.view.clear();
    s.favorites.push_back(f);
  }
  if (s.favorites.size() > kMaxFavorites) {
    error = "too many favorites (max " + std::to_string(kMaxFavorites) + ")";
    return false;
  }
  s.startup = doc["startup"] | 0;
  if (s.startup < 0 || s.startup >= int(s.favorites.size())) s.startup = 0;

  JsonObjectConst d = doc["display"];
  s.brightness = d["brightness"] | s.brightness;
  if (s.brightness < 5) s.brightness = 5;
  if (s.brightness > 100) s.brightness = 100;
  s.clock24 = d["clock24"] | false;
  JsonObjectConst n = d["night"];
  s.night.enabled = n["enabled"] | false;
  std::string start = n["start"] | "23:00", end = n["end"] | "07:00";
  if (!parseHHMM(start, s.night.startMin) || !parseHHMM(end, s.night.endMin)) {
    error = "night schedule times must be HH:MM";
    return false;
  }
  s.night.off = std::string(n["mode"] | "dim") == "off";
  s.night.dimLevel = n["dimLevel"] | 10;
  if (s.night.dimLevel < 1) s.night.dimLevel = 1;
  if (s.night.dimLevel > 100) s.night.dimLevel = 100;
  out = s;
  return true;
}

bool inNightWindow(const NightSchedule& n, int m) {
  if (!n.enabled || n.startMin == n.endMin) return false;
  if (n.startMin < n.endMin) return m >= n.startMin && m < n.endMin;
  return m >= n.startMin || m < n.endMin;  // wraps midnight
}

int effectiveBrightness(const Settings& s, int m) {
  if (inNightWindow(s.night, m)) return s.night.off ? 0 : std::min(s.night.dimLevel, s.brightness);
  return s.brightness;
}

}  // namespace app
