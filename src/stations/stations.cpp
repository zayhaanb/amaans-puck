#include "stations/stations.h"

#include <algorithm>
#include <cstring>
#include <sstream>

namespace stations {

static const char* kFeedBase = "https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/";

const Station* findStation(const std::string& id) {
  for (int i = 0; i < kStationCount; i++)
    if (id == kStations[i].id) return &kStations[i];
  return nullptr;
}

const Route* findRoute(const std::string& id) {
  std::string base = baseRoute(id);
  for (int i = 0; i < kRouteCount; i++)
    if (base == kRoutes[i].id) return &kRoutes[i];
  return nullptr;
}

std::string baseRoute(const std::string& r) {
  if (r == "6X") return "6";
  if (r == "7X") return "7";
  if (r == "FX") return "F";
  return r;
}

std::vector<std::string> routesAt(const Station& s) {
  std::vector<std::string> out;
  std::istringstream in(s.routes);
  std::string r;
  while (in >> r) out.push_back(r);
  return out;
}

bool stationServes(const Station& s, const std::string& route) {
  auto rs = routesAt(s);
  return std::find(rs.begin(), rs.end(), baseRoute(route)) != rs.end();
}

const char* directionLabel(const Station& s, char dir) {
  return dir == 'N' ? s.north : s.south;
}

std::vector<int> feedsFor(const Station& s, const std::string& route) {
  std::vector<int> out;
  for (auto& r : routesAt(s)) {
    if (!route.empty() && r != baseRoute(route)) continue;
    const Route* rt = findRoute(r);
    if (rt && std::find(out.begin(), out.end(), rt->feed) == out.end()) out.push_back(rt->feed);
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::string feedUrl(int feed) {
  std::string path = kFeeds[feed];
  std::string enc;
  for (char c : path) enc += (c == '/') ? std::string("%2F") : std::string(1, c);
  return kFeedBase + enc;
}

}  // namespace stations
