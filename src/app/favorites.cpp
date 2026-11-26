#include "app/favorites.h"

#include <algorithm>

#include "stations/stations.h"

namespace app {

std::vector<View> validViews(const Favorite&) {
  return {View::BigBullet, View::CountdownRing, View::DepartureBoard};
}

const char* viewId(View v) {
  switch (v) {
    case View::BigBullet: return "big";
    case View::CountdownRing: return "ring";
    case View::DepartureBoard: return "board";
  }
  return "big";
}

const char* viewName(View v) {
  switch (v) {
    case View::BigBullet: return "Big Bullet";
    case View::CountdownRing: return "Countdown Ring";
    case View::DepartureBoard: return "Departure Board";
  }
  return "";
}

bool viewFromId(const std::string& id, View& out) {
  for (View v : {View::BigBullet, View::CountdownRing, View::DepartureBoard}) {
    if (id == viewId(v)) {
      out = v;
      return true;
    }
  }
  return false;
}

View initialView(const Favorite& f) {
  auto views = validViews(f);
  View v;
  if (viewFromId(f.view, v) && std::find(views.begin(), views.end(), v) != views.end()) return v;
  return views.front();
}

View nextView(const Favorite& f, View current) {
  auto views = validViews(f);
  auto it = std::find(views.begin(), views.end(), current);
  if (it == views.end() || ++it == views.end()) return views.front();
  return *it;
}

bool isValid(const Favorite& f) {
  const stations::Station* s = stations::findStation(f.station);
  if (!s) return false;
  if (!f.route.empty() && !stations::stationServes(*s, f.route)) return false;
  if (f.dir != 0 && f.dir != 'N' && f.dir != 'S') return false;
  return f.walkMin >= 0 && f.walkMin <= 60;
}

std::string describe(const Favorite& f) {
  const stations::Station* s = stations::findStation(f.station);
  std::string out = s ? s->name : f.station;
  out += " \xC2\xB7 ";
  out += f.route.empty() ? "All lines" : f.route;
  if (f.dir && s) {
    out += " \xC2\xB7 ";
    out += stations::directionLabel(*s, f.dir);
  }
  return out;
}

}  // namespace app
