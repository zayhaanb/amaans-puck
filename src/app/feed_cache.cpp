#include "app/feed_cache.h"

#include <climits>

namespace app {

FeedCache::FeedCache(int feedCount) : feeds_(size_t(feedCount)) {}

void FeedCache::setWanted(const std::vector<int>& visible, const std::vector<int>& all) {
  visible_ = std::set<int>(visible.begin(), visible.end());
  all_ = std::set<int>(all.begin(), all.end());
  for (int f : visible_) all_.insert(f);
}

int64_t FeedCache::dueAt(int feed) const {
  if (!all_.count(feed)) return INT64_MAX;
  const FeedState& s = feeds_[feed];
  if (s.inFlight) return INT64_MAX;
  if (s.lastAttempt == 0) return 0;
  bool vis = visible_.count(feed) > 0;
  int64_t interval = vis ? kVisibleIntervalS : kBackgroundIntervalS;
  if (s.failures > 0 && s.lastSuccess == 0) interval = kFirstLoadRetryS;  // every view must load
  else if (s.failures > 0 && vis) interval = kRetryIntervalS;
  return s.lastAttempt + interval;
}

int FeedCache::nextDue(int64_t now) const {
  int best = -1;
  int64_t bestDue = INT64_MAX;
  bool bestVis = false;
  for (int f : all_) {
    int64_t d = dueAt(f);
    if (d > now) continue;
    bool vis = visible_.count(f) > 0;
    // Visible feeds win; then the most overdue.
    if (best < 0 || (vis && !bestVis) || (vis == bestVis && d < bestDue)) {
      best = f;
      bestDue = d;
      bestVis = vis;
    }
  }
  return best;
}

void FeedCache::markStarted(int feed, int64_t now) {
  feeds_[feed].inFlight = true;
  feeds_[feed].lastAttempt = now;
}

void FeedCache::markSuccess(int feed, int64_t now, std::vector<gtfs::Arrival>&& arrivals) {
  FeedState& s = feeds_[feed];
  s.inFlight = false;
  s.arrivals = std::move(arrivals);
  s.lastSuccess = now;
  s.lastAttempt = now;
  s.failures = 0;
  s.lastError.clear();
}

void FeedCache::markFailure(int feed, int64_t now, const std::string& error) {
  FeedState& s = feeds_[feed];
  s.inFlight = false;
  s.lastAttempt = now;
  s.failures++;
  s.lastError = error;
}

void FeedCache::expedite() {
  for (auto& s : feeds_)
    if (!s.inFlight) s.lastAttempt = 0;
}

DataStatus FeedCache::status(const std::vector<int>& feeds, int64_t now, int64_t* ageS) const {
  if (feeds.empty()) return DataStatus::Loading;
  bool anyMissing = false, anyFailed = false;
  int64_t oldest = INT64_MAX;
  for (int f : feeds) {
    const FeedState& s = feeds_[f];
    if (s.lastSuccess == 0) {
      anyMissing = true;
      if (s.failures > 0) anyFailed = true;
    } else if (s.lastSuccess < oldest) {
      oldest = s.lastSuccess;
    }
  }
  if (oldest == INT64_MAX) return anyFailed ? DataStatus::Unreachable : DataStatus::Loading;
  int64_t age = now - oldest;
  if (ageS) *ageS = age;
  // Partial data (one of two feeds missing and failing) counts as stale so the
  // screen says something is off instead of silently showing half the trains.
  if (age > kStaleAfterS || (anyMissing && anyFailed)) return DataStatus::Stale;
  return DataStatus::Fresh;
}

int64_t FeedCache::lastSuccessAny() const {
  int64_t best = 0;
  for (auto& s : feeds_)
    if (s.lastSuccess > best) best = s.lastSuccess;
  return best;
}

}  // namespace app
