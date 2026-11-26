#pragma once
// Minimal GTFS-realtime decoder: just the fields needed for arrival times.
//
// Hand-rolled protobuf wire-format reader instead of nanopb (see DECISIONS.md):
// FeedMessage.header.timestamp and each trip_update's route_id plus its
// stop_time_updates (stop_id, arrival/departure time). Unknown fields (including
// the NYCT extensions) are skipped.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gtfs {

struct Arrival {
  char route[4];  // base route id, e.g. "M", "GS" (6X -> 6)
  char stop[8];   // platform stop id incl. N/S suffix, e.g. "M14S"
  int64_t time;   // epoch seconds (arrival time, falling back to departure)
};

struct Feed {
  int64_t headerTime = 0;
  std::vector<Arrival> arrivals;
};

// Optional filter: return true to keep a stop_time_update for this stop id.
using StopFilter = std::function<bool(const char* stopId)>;

// Returns false on malformed input. `out` is cleared first.
bool decodeFeed(const uint8_t* data, size_t len, Feed& out, const StopFilter& keep = nullptr);

// Shift every time by `delta` seconds (used by the simulator's --mock replay).
void shiftFeed(Feed& f, int64_t delta);

}  // namespace gtfs
