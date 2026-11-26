#pragma once
// Weather from Open-Meteo (https://open-meteo.com, no API key): current conditions,
// hourly forecast and daily highs/lows, plus WMO weather-code descriptions/icons.
#include <cstdint>
#include <string>
#include <vector>

namespace weather {

struct Current {
  float temp = 0, feels = 0;
  int code = 0;          // WMO weather code
  bool isDay = true;
  float wind = 0;        // mph or km/h, per units
  int humidity = 0;      // %
};

struct Hour {
  int64_t time = 0;      // UTC epoch seconds (start of the hour)
  float temp = 0;
  int code = 0;
  int precipProb = 0;    // %
  bool isDay = true;
};

struct Day {
  int64_t time = 0;      // UTC epoch of local midnight
  float hi = 0, lo = 0;
  int code = 0;
  int precipProb = 0;    // max over the day, %
};

struct Forecast {
  Current now;
  std::vector<Hour> hours;
  std::vector<Day> days;
  int utcOffsetS = 0;    // the location's offset (local = utc + offset)
};

// Forecast request for a location (timezone=auto, unix times, 4 days).
std::string forecastUrl(double lat, double lon, bool fahrenheit);
bool parseForecast(const std::string& json, Forecast& out, std::string& error);

struct Place {
  std::string name, region, country;
  double lat = 0, lon = 0;
};
std::string geocodeUrl(const std::string& query);  // Open-Meteo geocoding search
bool parseGeocode(const std::string& json, std::vector<Place>& out, std::string& error);

enum class Icon { Clear, PartlyCloudy, Cloudy, Fog, Drizzle, Rain, Snow, Thunder };
Icon iconFor(int wmoCode);
const char* describe(int wmoCode);  // "Partly cloudy"

// Hours from `now` on (the current hour first), at most `n`.
std::vector<Hour> nextHours(const Forecast& f, int64_t now, size_t n);
// Day labels: "Today", "Tomorrow" is avoided (long); weekday "Thu" otherwise.
std::string dayLabel(const Forecast& f, const Day& d, int64_t now);
std::string hourLabel(const Forecast& f, const Hour& h, int64_t now, bool clock24);  // "Now", "3PM", "15"

std::string urlEncode(const std::string& s);

}  // namespace weather
