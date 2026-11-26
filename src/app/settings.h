#pragma once
// User settings: apps (pages), subway favorites, Flighty, display. Serialized as
// JSON (NVS key "settings", the web API, and backup/restore files all use it).
#include <string>
#include <vector>

#include "app/favorites.h"

namespace app {

struct NightSchedule {
  bool enabled = false;
  int startMin = 23 * 60;  // minutes after local midnight
  int endMin = 7 * 60;
  bool off = false;        // true = screen off, false = dim
  int dimLevel = 10;       // brightness % while dimmed
};

// Apps are full-screen pages; swiping moves between enabled apps in this order.
constexpr const char* kAppSubway = "subway";
constexpr const char* kAppFlighty = "flighty";
constexpr const char* kAppWeather = "weather";

struct AppEntry {
  std::string id;
  bool enabled = true;
  int rotateScreens = 0;  // auto rotate: show at most this many of the app's screens (0 = all)
};

// Auto rotate: step through each app's screens, then move to the next app.
struct AutoRotate {
  bool enabled = false;
  int seconds = 10;  // per screen
};
constexpr int kRotateMinS = 5, kRotateMaxS = 300, kRotateMaxScreens = 50;

struct WeatherSettings {
  std::string place = "Williamsburg";  // label shown on the Puck
  double lat = 40.7069, lon = -73.9534;  // default: Hewes St
  bool fahrenheit = true;
};

struct FlightySettings {
  std::string calendarUrl;  // public .ics / webcal:// link to the Flighty calendar
  bool showFriends = true;  // include friends' flights, not just mine
};

struct Settings {
  std::vector<AppEntry> apps;  // every known app exactly once, in page order
  std::vector<Favorite> favorites;  // Subway app
  int startup = 0;         // Subway favorite shown first ("default")
  FlightySettings flighty;
  WeatherSettings weather;
  AutoRotate rotate;
  int brightness = 80;     // 5..100
  bool clock24 = false;
  NightSchedule night;
};

constexpr size_t kMaxFavorites = 12;
constexpr size_t kMaxUrlLength = 512;

// Subway (Hewes St, all lines, both directions) + Flighty (no calendar yet).
Settings defaultSettings();
// True if `favs` is an earlier build's untouched seed list (replaced by today's defaults).
bool isOldDefaultFavorites(const std::vector<Favorite>& favs);
std::vector<AppEntry> defaultApps();
bool isKnownApp(const std::string& id);
bool validCalendarUrl(const std::string& url);  // "", http(s)://, webcal(s)://
std::string calendarFetchUrl(const std::string& url);  // webcal:// -> https://

std::string toJson(const Settings& s);
// Parses + validates. On failure returns false and sets `error`; `out` untouched.
bool fromJson(const std::string& json, Settings& out, std::string& error);

bool inNightWindow(const NightSchedule& n, int minuteOfDay);
// Backlight % for the current local time (0 = off).
int effectiveBrightness(const Settings& s, int minuteOfDay);

std::string formatHHMM(int minuteOfDay);
bool parseHHMM(const std::string& s, int& minuteOfDay);

}  // namespace app
