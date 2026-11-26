#include "gtfs/filter.h"

#include <algorithm>
#include <cstring>

namespace gtfs {

bool matches(const Arrival& a, const Query& q, int64_t now) {
  size_t n = strlen(a.stop);
  if (n < 2 || n - 1 != q.station.size()) return false;
  char suffix = a.stop[n - 1];
  if (suffix != 'N' && suffix != 'S') return false;
  if (strncmp(a.stop, q.station.c_str(), n - 1) != 0) return false;
  if (q.dir && suffix != q.dir) return false;
  if (!q.route.empty() && q.route != a.route) return false;
  if (q.walkMin > 0) return a.time - now >= int64_t(q.walkMin) * 60;
  return a.time >= now - kDepartedGraceS;
}

std::vector<Departure> select(const std::vector<const std::vector<Arrival>*>& sources,
                              const Query& q, int64_t now, size_t max) {
  std::vector<Departure> out;
  for (auto* src : sources) {
    if (!src) continue;
    for (auto& a : *src)
      if (matches(a, q, now)) out.push_back({a.route, a.stop[strlen(a.stop) - 1], a.time});
  }
  std::sort(out.begin(), out.end(), [](const Departure& x, const Departure& y) {
    if (x.time != y.time) return x.time < y.time;
    if (x.route != y.route) return x.route < y.route;
    return x.dir < y.dir;
  });
  out.erase(std::unique(out.begin(), out.end(),
                        [](const Departure& x, const Departure& y) {
                          return x.time == y.time && x.route == y.route && x.dir == y.dir;
                        }),
            out.end());
  if (out.size() > max) out.resize(max);
  return out;
}

int minutesUntil(int64_t t, int64_t now) {
  int64_t d = t - now;
  return d <= 0 ? 0 : int(d / 60);
}

}  // namespace gtfs
