#pragma once
// Fetch scheduling and last-good-data cache, per feed (not per favorite).
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "gtfs/gtfs_rt.h"

namespace app {

struct FeedState {
  std::vector<gtfs::Arrival> arrivals;  // last good decode
  int64_t lastSuccess = 0;  // epoch s of last good fetch (0 = never)
  int64_t lastAttempt = 0;  // epoch s
  int failures = 0;         // consecutive failures
  std::string lastError;
  bool inFlight = false;
};

// Data freshness for what's on screen.
enum class DataStatus {
  Loading,      // nothing fetched yet, no error yet
  Fresh,        // data younger than kStaleAfterS
  Stale,        // have data, but older: show "updated X min ago"
  Unreachable,  // never got data and fetches are failing
};

constexpr int64_t kVisibleIntervalS = 30;
constexpr int64_t kBackgroundIntervalS = 180;
constexpr int64_t kRetryIntervalS = 15;   // after a failed fetch of a visible feed that has data
constexpr int64_t kFirstLoadRetryS = 3;   // a feed that has never loaded: keep trying until it does
constexpr int64_t kStaleAfterS = 90;

class FeedCache {
 public:
  explicit FeedCache(int feedCount);

  // Feeds needed by the visible favorite / by any favorite.
  void setWanted(const std::vector<int>& visible, const std::vector<int>& all);

  // Next feed due for a fetch at `now`, or -1. Visible feeds first.
  int nextDue(int64_t now) const;
  int64_t dueAt(int feed) const;  // epoch s when `feed` is next due (INT64_MAX if unwanted)

  void markStarted(int feed, int64_t now);
  void markSuccess(int feed, int64_t now, std::vector<gtfs::Arrival>&& arrivals);
  void markFailure(int feed, int64_t now, const std::string& error);
  // Make every wanted feed due immediately (e.g. after Wi-Fi reconnects).
  void expedite();

  const FeedState& state(int feed) const { return feeds_[feed]; }
  int feedCount() const { return int(feeds_.size()); }

  // Combined status for a set of feeds; `ageS` = age of the oldest data.
  DataStatus status(const std::vector<int>& feeds, int64_t now, int64_t* ageS = nullptr) const;
  int64_t lastSuccessAny() const;

 private:
  std::vector<FeedState> feeds_;
  std::set<int> visible_, all_;
};

}  // namespace app
