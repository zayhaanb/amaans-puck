#pragma once
// Select departures for a favorite from decoded arrivals.
#include <cstdint>
#include <string>
#include <vector>

#include "gtfs/gtfs_rt.h"

namespace gtfs {

struct Query {
  std::string station;  // parent stop id, e.g. "M14"
  std::string route;    // "" = all lines
  char dir = 0;         // 0 = both, 'N' or 'S'
  int walkMin = 0;      // hide trains arriving sooner than this
};

struct Departure {
  std::string route;
  char dir;
  int64_t time;
};

// A train counts as "now" until this many seconds after its arrival time.
constexpr int64_t kDepartedGraceS = 20;

bool matches(const Arrival& a, const Query& q, int64_t now);

// Matching departures across all inputs, soonest first, deduplicated, at most `max`.
std::vector<Departure> select(const std::vector<const std::vector<Arrival>*>& sources,
                              const Query& q, int64_t now, size_t max = 20);

// Whole minutes until `t` (never negative).
int minutesUntil(int64_t t, int64_t now);

}  // namespace gtfs
