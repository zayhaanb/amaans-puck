#pragma once
// Station + route lookup over the generated table (stations_data.cpp).
#include <cstdint>
#include <string>
#include <vector>

namespace stations {

struct Route {
  const char* id;     // GTFS route_id after aliasing (6X -> 6), e.g. "M", "GS"
  const char* label;  // text inside the bullet, e.g. "S" for GS
  uint32_t color;     // 0xRRGGBB bullet color (routes.txt route_color)
  uint32_t text;      // 0xRRGGBB letter color (routes.txt route_text_color)
  int feed;           // index into kFeeds
};

struct Station {
  const char* id;      // GTFS parent stop id, e.g. "M14"; platforms are id+"N"/"S"
  const char* name;    // "Hewes St"
  const char* routes;  // space separated, canonical order: "M J"
  const char* north;   // MTA North Direction Label, e.g. "Outbound"
  const char* south;   // MTA South Direction Label, e.g. "Manhattan"
};

extern const char* const kFeeds[];
extern const int kFeedCount;
extern const Route kRoutes[];
extern const int kRouteCount;
extern const Station kStations[];
extern const int kStationCount;

const Station* findStation(const std::string& id);
const Route* findRoute(const std::string& id);

// Express variants share a bullet with their base route ("6X" -> "6").
std::string baseRoute(const std::string& routeId);

std::vector<std::string> routesAt(const Station& s);
bool stationServes(const Station& s, const std::string& route);

// 'N' or 'S' -> MTA label for that station.
const char* directionLabel(const Station& s, char dir);

// Feed indices needed for a station, optionally narrowed to one route.
std::vector<int> feedsFor(const Station& s, const std::string& route);

// Full feed URL for a feed index.
std::string feedUrl(int feed);

}  // namespace stations
