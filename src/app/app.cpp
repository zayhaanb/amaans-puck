#include "app/app.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <ctime>

#include "flights/ics.h"
#include "gtfs/filter.h"
#include "stations/stations.h"
#include "api_keys.h"
#include "version.h"

namespace app {

using platform::ConnectResult;
using platform::WifiState;
using Lock = std::lock_guard<std::recursive_mutex>;

static const char* kKeySettings = "settings";
static const char* kSetupSsid = DEVICE_SETUP_SSID;

int localUtcOffset(int64_t epoch) {
  time_t t = time_t(epoch);
  struct tm lt;
  localtime_r(&t, &lt);
  int64_t wall = ics::daysFromCivil(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday) * 86400 + lt.tm_hour * 3600 +
                 lt.tm_min * 60 + lt.tm_sec;
  return int(wall - epoch);
}

static int localOffsetForIcs(int64_t epoch) { return localUtcOffset(epoch); }

App::App(const platform::Platform& p) : p_(p), cache_(stations::kFeedCount), mockDelta_(stations::kFeedCount, 0) {}

int64_t App::now() { return p_.system->epochNow(); }

int App::minuteOfDay() {
  time_t t = time_t(now());
  struct tm lt;
  localtime_r(&t, &lt);
  return lt.tm_hour * 60 + lt.tm_min;
}

void App::loadSettings() {
  std::string json, err;
  Settings s;
  if (p_.storage->get(kKeySettings, json) && fromJson(json, s, err) && !s.favorites.empty()) {
    settings_ = s;
    if (isOldDefaultFavorites(settings_.favorites)) {  // never customized: move to the new defaults
      settings_.favorites = defaultSettings().favorites;
      settings_.startup = 0;
      p_.storage->set(kKeySettings, toJson(settings_));
    }
  } else {
    settings_ = defaultSettings();
    p_.storage->set(kKeySettings, toJson(settings_));
  }
}

// NVS key for the Logostream key. Survives reflashing and factory reset (see api_keys.h).
static const char* kKeyTailKey = "logo_key";

void App::begin() {
  Lock l(mu_);
  loadSettings();
  {
    std::string built = LOGOSTREAM_API_KEY, saved;
    p_.storage->get(kKeyTailKey, saved);
    if (!built.empty() && built != saved) p_.storage->set(kKeyTailKey, built);
    tailKey_ = built.empty() ? saved : built;
  }
  // Boot shows the defaults: the first app in the user's order, and Subway's
  // default (starred) favorite.
  auto apps = enabledApps();
  curApp_ = apps.empty() ? kAppSubway : apps.front();
  cur_ = settings_.startup;
  if (cur_ < 0 || cur_ >= int(settings_.favorites.size())) cur_ = 0;
  flightIdx_ = 0;
  updateWanted();

  p_.wifi->begin();
  lastWifi_ = p_.wifi->info().state;
  if (lastWifi_ == WifiState::NotConfigured) {
    p_.wifi->startHotspot(kSetupSsid, "");
    setupHotspot_ = true;
    screen_ = Screen::FirstBoot;
  } else {
    screen_ = Screen::Main;
  }
  bump();
}

void App::setScreen(Screen s) {
  if (screen_ != s) {
    screen_ = s;
    bump();
  }
}

std::vector<std::string> App::enabledApps() const {
  std::vector<std::string> out;
  for (auto& a : settings_.apps)
    if (a.enabled) out.push_back(a.id);
  return out;
}

bool App::appEnabled(const std::string& id) const {
  for (auto& a : settings_.apps)
    if (a.id == id) return a.enabled;
  return false;
}

View App::currentView() const {
  return settings_.favorites.empty() ? View::BigBullet : initialView(settings_.favorites[cur_]);
}

std::vector<int> App::feedsForFav(const Favorite& f) const {
  const stations::Station* st = stations::findStation(f.station);
  return st ? stations::feedsFor(*st, f.route) : std::vector<int>{};
}

void App::updateWanted() {
  std::vector<int> all, visible;
  if (appEnabled(kAppSubway)) {
    for (auto& f : settings_.favorites)
      for (int x : feedsForFav(f)) all.push_back(x);
    if (curApp_ == kAppSubway && cur_ < int(settings_.favorites.size())) visible = feedsForFav(settings_.favorites[cur_]);
  }
  cache_.setWanted(visible, all);
}

// ---------------------------------------------------------------- calendar (Flighty)

bool App::calendarDue(int64_t t) const {
  if (!appEnabled(kAppFlighty) || settings_.flighty.calendarUrl.empty() || cal_.inFlight) return false;
  if (cal_.lastAttempt == 0) return true;
  int64_t interval = curApp_ == kAppFlighty ? kCalendarVisibleIntervalS : kCalendarIntervalS;
  if (cal_.failures > 0) interval = cal_.lastSuccess == 0 ? kCalendarFirstRetryS : kCalendarRetryS;
  return t >= cal_.lastAttempt + interval;
}

std::vector<flights::Flight> App::upcomingFlights(int64_t t) const {
  return flights::upcoming(cal_.flights, t, settings_.flighty.showFriends);
}

void App::resetCalendar() {
  bool busy = cal_.inFlight;
  cal_ = CalendarState{};
  cal_.inFlight = busy;  // a fetch for the old URL may still return; its result is dropped
  cal_.url = settings_.flighty.calendarUrl;
  flightIdx_ = 0;
}

void App::handleWifi(int64_t t) {
  (void)t;
  platform::WifiInfo info = p_.wifi->info();
  uint64_t ms = p_.system->uptimeMs();

  if (!pendingSsid_.empty() && !wifiResultDone_) {
    ConnectResult r = p_.wifi->connectResult();
    if (r == ConnectResult::Ok || r == ConnectResult::Failed) {
      wifiResultDone_ = true;
      wifiResultOk_ = r == ConnectResult::Ok;
      wifiResultUntilMs_ = ms + 6000;
      joinState_ = wifiResultOk_ ? 2 : 3;
      bump();
    }
  }

  if (info.state != lastWifi_) {
    WifiState prev = lastWifi_;
    lastWifi_ = info.state;
    if (info.state == WifiState::Connected) {
      // Joined from first-boot setup: keep the setup hotspot a few seconds so the
      // phone page can show "Connected", then shut it off.
      if (setupHotspot_ && !setupStopAtMs_) setupStopAtMs_ = (ms + 5000) | 1;
      if (prev != WifiState::Connected) cache_.expedite();
    } else if (info.state == WifiState::NotConfigured && !setupHotspot_) {
      if (session_) endPhoneSession();
      p_.wifi->startHotspot(kSetupSsid, "");
      setupHotspot_ = true;
      if (screen_ != Screen::WifiResult && screen_ != Screen::Message) setScreen(Screen::FirstBoot);
      beforeWifiResult_ = Screen::FirstBoot;
    }
    bump();
  }

  if (setupStopAtMs_ && ms >= setupStopAtMs_) {
    setupStopAtMs_ = 0;
    if (setupHotspot_ && p_.wifi->info().state == WifiState::Connected) {
      p_.wifi->stopHotspot();
      setupHotspot_ = false;
      if (screen_ == Screen::FirstBoot) setScreen(Screen::Main);
      beforeWifiResult_ = Screen::Main;
      bump();
    }
  }

  if (screen_ == Screen::WifiResult && wifiResultDone_ && ms >= wifiResultUntilMs_ && !setupStopAtMs_) {
    pendingSsid_.clear();
    Screen back = beforeWifiResult_;
    if (back == Screen::PhoneSettings && !session_) back = Screen::Main;
    if (setupHotspot_) back = Screen::FirstBoot;
    setScreen(back);
  }
}

void App::loop() {
  Lock l(mu_);
  int64_t t = now();
  // A restart is pending (Restart / Reset Wi-Fi / Factory reset): show the message, then
  // reboot. Skip Wi-Fi handling meanwhile: after Reset Wi-Fi it would start the setup hotspot
  // seconds before the reboot.
  if (restartAtMs_) {
    if (p_.system->uptimeMs() >= restartAtMs_) {
      restartAtMs_ = 0;
      p_.system->restart();
    }
    return;
  }
  p_.wifi->loop();
  handleWifi(t);

  if (session_ && t - sessionLastActivity_ > kPhoneSessionIdleS) endPhoneSession();
  if (sessionEndAtMs_ && p_.system->uptimeMs() >= sessionEndAtMs_) endPhoneSession();

  int b = brightness();
  if (b != appliedBrightness_) {
    appliedBrightness_ = b;
    p_.system->setBrightness(b);
  }

  // Auto rotate: only on the main pages with the screen lit.
  uint64_t ms = p_.system->uptimeMs();
  uint64_t interval = uint64_t(settings_.rotate.seconds) * 1000;
  if (settings_.rotate.enabled && screen_ == Screen::Main && b > 0) {
    if (rotateDueMs_ == 0) {
      rotateDueMs_ = ms + interval;
    } else if (ms >= rotateDueMs_) {
      rotateStep(t);
      rotateDueMs_ = ms + interval;
    }
  } else {
    rotateDueMs_ = 0;  // restarts a full interval when we come back
  }
}

// ---------------------------------------------------------------- auto rotate

int App::screensIn(const std::string& app, int64_t t) const {
  if (app == kAppSubway) return int(settings_.favorites.size());
  if (app == kAppFlighty) return settings_.flighty.calendarUrl.empty() ? 0 : int(upcomingFlights(t).size());
  if (app == kAppWeather) return wx_.lastSuccess ? 3 : 1;  // current / hourly / 3-day
  return 0;
}

int App::rotateLimit(const AppEntry& a, int64_t t) const {
  int n = screensIn(a.id, t);
  return a.rotateScreens > 0 ? std::min(n, a.rotateScreens) : n;
}

void App::rotateStep(int64_t t) {
  std::vector<const AppEntry*> apps;
  for (auto& a : settings_.apps)
    if (a.enabled) apps.push_back(&a);
  if (apps.empty()) return;
  size_t ci = 0;
  for (size_t k = 0; k < apps.size(); k++)
    if (apps[k]->id == curApp_) ci = k;
  int limit = rotateLimit(*apps[ci], t);
  int n = screensIn(curApp_, t);
  int pos = curApp_ == kAppSubway ? cur_ : curApp_ == kAppWeather ? weatherView_ % 3 : (n > 0 ? flightIdx_ % n : 0);

  auto setPos = [&](const std::string& app, int p) {
    if (app == kAppSubway) cur_ = p;
    else if (app == kAppWeather) weatherView_ = p;
    else flightIdx_ = p;
  };
  if (limit > 0 && pos + 1 < limit) {  // next screen in this app
    setPos(curApp_, pos + 1);
    lastNav_ = 0;
  } else {
    // First screen of the next app that has something to show (empty apps are skipped).
    const AppEntry* next = nullptr;
    for (size_t k = 1; k <= apps.size() && !next; k++) {
      const AppEntry* e = apps[(ci + k) % apps.size()];
      if (rotateLimit(*e, t) > 0) next = e;
    }
    if (!next) return;  // nothing anywhere
    if (next->id == curApp_ && pos == 0) return;  // a single screen in total
    lastNav_ = next->id == curApp_ ? 0 : 1;
    curApp_ = next->id;
    setPos(curApp_, 0);
  }
  updateWanted();
  bump();
}

void App::pauseRotation() {
  if (!settings_.rotate.enabled) return;
  uint64_t interval = uint64_t(settings_.rotate.seconds) * 1000;
  rotateDueMs_ = p_.system->uptimeMs() + std::max(interval, kRotatePauseMs);
}

// ---------------------------------------------------------------- fetching

std::string App::nextTailToFetch(int64_t t) const {
  if (!appEnabled(kAppFlighty) || tailKey_.empty()) return "";
  auto list = upcomingFlights(t);
  if (list.empty()) return "";
  // The flight on screen first, then the ones after it.
  size_t start = size_t(flightIdx_) % list.size();
  for (size_t k = 0; k < std::min(list.size(), kTailPrefetch); k++) {
    std::string code = flights::airlineCode(list[(start + k) % list.size()]);
    if (code.empty()) continue;
    auto it = tails_.find(code);
    if (it == tails_.end()) return code;
    const TailState& ts = it->second;
    if (!ts.png.empty() || ts.inFlight) continue;
    if (t >= ts.lastAttempt + std::min<int64_t>(3600, kTailRetryS * ts.failures)) return code;
  }
  return "";
}

std::string App::weatherUrl() const {
  return weather::forecastUrl(settings_.weather.lat, settings_.weather.lon, settings_.weather.fahrenheit);
}

bool App::weatherDue(int64_t t) const {
  if (!appEnabled(kAppWeather) || wx_.inFlight) return false;
  if (wx_.lastAttempt == 0) return true;
  int64_t interval = curApp_ == kAppWeather ? kWeatherVisibleIntervalS : kWeatherIntervalS;
  if (wx_.failures > 0) interval = wx_.lastSuccess == 0 ? kWeatherFirstRetryS : kWeatherRetryS;
  return t >= wx_.lastAttempt + interval;
}

bool App::fetchWorkerStep() {
  FetchJob job;
  std::string calUrl;  // settings URL for a calendar job
  {
    Lock l(mu_);
    if (p_.wifi->info().state != WifiState::Connected) return false;
    int64_t t = now();
    if (t <= 0) return false;  // clock not set yet
    int feed = cache_.nextDue(t);
    bool cal = calendarDue(t);
    bool wx = weatherDue(t);
    std::string tail = nextTailToFetch(t);
    // The app on screen goes first, then the others: trains, weather, calendar, tails.
    std::vector<FetchJob::Kind> order;
    if (curApp_ == kAppFlighty) order = {FetchJob::Kind::Calendar, FetchJob::Kind::Tail};
    else if (curApp_ == kAppWeather) order = {FetchJob::Kind::Weather};
    for (auto k : {FetchJob::Kind::Feed, FetchJob::Kind::Weather, FetchJob::Kind::Calendar, FetchJob::Kind::Tail})
      if (std::find(order.begin(), order.end(), k) == order.end()) order.push_back(k);
    bool picked = false;
    for (auto k : order) {
      if (k == FetchJob::Kind::Feed && feed >= 0) {
        job.kind = k;
        job.feed = feed;
        cache_.markStarted(job.feed, t);
        job.url = stations::feedUrl(job.feed);
        for (auto& f : settings_.favorites) job.stations.insert(f.station);
      } else if (k == FetchJob::Kind::Weather && wx) {
        job.kind = k;
        job.url = weatherUrl();
        wx_.inFlight = true;
        wx_.lastAttempt = t;
      } else if (k == FetchJob::Kind::Calendar && cal) {
        job.kind = k;
        calUrl = settings_.flighty.calendarUrl;
        job.url = calendarFetchUrl(calUrl);
        cal_.inFlight = true;
        cal_.lastAttempt = t;
      } else if (k == FetchJob::Kind::Tail && !tail.empty()) {
        job.kind = k;
        job.tail = tail;
        job.url = std::string(LOGOSTREAM_TAIL_URL) + tail + "?variant=tail&key=" + tailKey_;
        TailState& ts = tails_[tail];
        ts.inFlight = true;
        ts.lastAttempt = t;
      } else {
        continue;
      }
      picked = true;
      break;
    }
    if (!picked) return false;
  }

  platform::HttpResult r = p_.http->get(job.url);
  bool ok = r.status == 200 && !r.body.empty();
  std::string error = r.error;
  if (!ok && error.empty()) error = "HTTP " + std::to_string(r.status);

  if (job.kind == FetchJob::Kind::Weather) {
    weather::Forecast fc;
    if (ok) ok = weather::parseForecast(std::string(r.body.begin(), r.body.end()), fc, error);
    Lock l(mu_);
    int64_t t = now();
    wx_.inFlight = false;
    if (job.url != weatherUrl()) return true;  // location/units changed mid-fetch
    wx_.lastAttempt = t;
    if (ok) {
      wx_.fc = std::move(fc);
      wx_.url = job.url;
      wx_.lastSuccess = t;
      wx_.failures = 0;
      wx_.error.clear();
    } else {
      wx_.failures++;
      wx_.error = error;
    }
    return true;
  }

  if (job.kind == FetchJob::Kind::Tail) {
    static const uint8_t kPngSig[] = {0x89, 'P', 'N', 'G'};
    bool png = ok && r.body.size() > 8 && r.body.size() < 512 * 1024 && memcmp(r.body.data(), kPngSig, 4) == 0;
    Lock l(mu_);
    TailState& ts = tails_[job.tail];
    ts.inFlight = false;
    if (png) {
      ts.png = std::move(r.body);
      ts.failures = 0;
      bump();  // the page may be waiting for it
    } else {
      ts.failures++;
    }
    return true;
  }

  if (job.kind == FetchJob::Kind::Calendar) {
    std::vector<flights::Flight> fl;
    if (ok) {
      std::string text(r.body.begin(), r.body.end());
      r.body.clear();
      r.body.shrink_to_fit();
      if (text.find("BEGIN:VCALENDAR") == std::string::npos) {
        ok = false;
        error = "not a calendar (check the link)";
      } else {
        fl = flights::fromEvents(ics::parse(text, localOffsetForIcs));
      }
    }
    Lock l(mu_);
    int64_t t = now();
    cal_.inFlight = false;
    if (calUrl != settings_.flighty.calendarUrl) return true;  // link changed mid-fetch
    cal_.lastAttempt = t;
    if (ok) {
      // Keep only flights that haven't long since landed.
      fl.erase(std::remove_if(fl.begin(), fl.end(), [t](const flights::Flight& f) { return f.arrive < t - 86400; }),
               fl.end());
      cal_.flights = std::move(fl);
      cal_.lastSuccess = t;
      cal_.failures = 0;
      cal_.error.clear();
    } else {
      cal_.failures++;
      cal_.error = error;
    }
    return true;
  }

  gtfs::Feed feed;
  if (ok) {
    auto keep = [&job](const char* stop) {
      std::string s(stop);
      return s.size() > 1 && job.stations.count(s.substr(0, s.size() - 1)) > 0;
    };
    ok = gtfs::decodeFeed(r.body.data(), r.body.size(), feed, keep);
    if (!ok) error = "could not decode feed";
  }

  Lock l(mu_);
  int64_t t = now();
  if (ok) {
    if (mockFeeds_) {
      int64_t last = feed.headerTime;
      for (auto& a : feed.arrivals) last = std::max(last, a.time);
      int64_t& d = mockDelta_[job.feed];
      if (d == 0 || last + d < t) d = t - feed.headerTime;  // restart the replay when it runs out
      gtfs::shiftFeed(feed, d);
    }
    cache_.markSuccess(job.feed, t, std::move(feed.arrivals));
  } else {
    cache_.markFailure(job.feed, t, error);
  }
  return true;
}

// ---------------------------------------------------------------- UI state

Screen App::screen() {
  Lock l(mu_);
  return screen_;
}

uint32_t App::revision() {
  Lock l(mu_);
  return rev_;
}

int App::lastNav() {
  Lock l(mu_);
  return lastNav_;
}

bool App::tailPng(const std::string& airline, std::vector<uint8_t>& out) {
  Lock l(mu_);
  auto it = tails_.find(airline);
  if (it == tails_.end() || it->second.png.empty()) return false;
  out = it->second.png;
  return true;
}

std::string App::message() {
  Lock l(mu_);
  return message_;
}

platform::HotspotInfo App::hotspot() {
  Lock l(mu_);
  return p_.wifi->hotspot();
}

platform::WifiInfo App::wifi() {
  Lock l(mu_);
  return p_.wifi->info();
}

int App::brightness() {
  Lock l(mu_);
  int b = effectiveBrightness(settings_, minuteOfDay());
  if (b == 0 && now() < wakeUntil_) b = settings_.night.dimLevel > 0 ? std::max(settings_.night.dimLevel, 20) : 20;
  return b;
}

std::string App::wifiResultText(bool* done, bool* ok) {
  Lock l(mu_);
  if (done) *done = wifiResultDone_;
  if (ok) *ok = wifiResultOk_;
  if (!wifiResultDone_) return "Connecting to\n" + pendingSsid_ + "...";
  if (wifiResultOk_) return "Connected to\n" + pendingSsid_;
  return "Couldn't join\n" + pendingSsid_ + "\nCheck the password";
}

ViewModel App::viewModel() {
  Lock l(mu_);
  ViewModel vm;
  int64_t t = now();
  auto apps = enabledApps();
  vm.app = curApp_;
  vm.appCount = int(apps.size());
  for (size_t i = 0; i < apps.size(); i++)
    if (apps[i] == curApp_) vm.appIndex = int(i);
  vm.wifiDown = p_.wifi->info().state != WifiState::Connected;
  vm.clock24 = settings_.clock24;
  time_t tt = time_t(t);
  struct tm lt;
  localtime_r(&tt, &lt);
  char buf[8];
  if (settings_.clock24) {
    snprintf(buf, sizeof buf, "%02d:%02d", lt.tm_hour, lt.tm_min);
  } else {
    int h = lt.tm_hour % 12;
    snprintf(buf, sizeof buf, "%d:%02d", h == 0 ? 12 : h, lt.tm_min);
    vm.ampm = lt.tm_hour < 12 ? "AM" : "PM";
  }
  vm.clock = buf;

  if (curApp_ == kAppWeather) {
    WeatherPage& wp = vm.weather;
    wp.place = settings_.weather.place;
    wp.fahrenheit = settings_.weather.fahrenheit;
    wp.view = WeatherView(weatherView_ % 3);
    if (wx_.lastSuccess == 0) {
      wp.status = wx_.failures > 0 ? DataStatus::Unreachable : DataStatus::Loading;
    } else {
      wp.ageS = t - wx_.lastSuccess;
      wp.status = wp.ageS > kWeatherStaleS ? DataStatus::Stale : DataStatus::Fresh;
      wp.fc = wx_.fc;
    }
    return vm;
  }

  if (curApp_ == kAppFlighty) {
    FlightPage& fp = vm.flights;
    fp.configured = !settings_.flighty.calendarUrl.empty();
    if (!fp.configured) {
      // The how-to is served by the Puck itself on the home network (web::isPublicPath).
      if (p_.simulator) {
        std::string base = p_.wifi->hotspot().url;
        if (!base.empty()) fp.helpUrl = base + (base.back() == '/' ? "" : "/") + "flighty";
      } else {
        platform::WifiInfo w = p_.wifi->info();
        if (w.state == WifiState::Connected && !w.ip.empty()) fp.helpUrl = "http://" + w.ip + "/flighty";
      }
    }
    fp.showFriends = settings_.flighty.showFriends;
    if (cal_.lastSuccess == 0) {
      fp.status = cal_.failures > 0 ? DataStatus::Unreachable : DataStatus::Loading;
    } else {
      fp.ageS = t - cal_.lastSuccess;
      fp.status = fp.ageS > kCalendarStaleS ? DataStatus::Stale : DataStatus::Fresh;
    }
    auto list = upcomingFlights(t);
    fp.count = int(list.size());
    if (fp.count) {
      fp.index = flightIdx_ % fp.count;
      fp.flight = list[size_t(fp.index)];
      fp.tail = flights::airlineCode(fp.flight);
      auto it = tails_.find(fp.tail);
      fp.tailReady = it != tails_.end() && !it->second.png.empty();
    }
    return vm;
  }

  vm.favIndex = cur_;
  vm.favCount = int(settings_.favorites.size());
  if (settings_.favorites.empty()) return vm;
  const Favorite& f = settings_.favorites[cur_];
  vm.fav = f;
  vm.view = initialView(f);
  const stations::Station* st = stations::findStation(f.station);
  if (st) {
    vm.stationName = st->name;
    vm.northLabel = st->north;
    vm.southLabel = st->south;
  }
  auto feeds = feedsForFav(f);
  std::vector<const std::vector<gtfs::Arrival>*> sources;
  for (int x : feeds) sources.push_back(&cache_.state(x).arrivals);
  gtfs::Query q{f.station, f.route, f.dir, f.walkMin};
  for (auto& d : gtfs::select(sources, q, t, 24)) {
    Row r{d.route, d.dir, d.time, gtfs::minutesUntil(d.time, t)};
    vm.rows.push_back(r);
    (d.dir == 'N' ? vm.north : vm.south).push_back(r);
  }
  vm.status = cache_.status(feeds, t, &vm.ageS);
  return vm;
}

// ---------------------------------------------------------------- input

void App::onAnyTouch() {
  Lock l(mu_);
  pauseRotation();
  if (effectiveBrightness(settings_, minuteOfDay()) == 0 && now() >= wakeUntil_) swallowGesture_ = true;
  wakeUntil_ = now() + kWakeOnTouchS;
}

void App::onGesture(Gesture g) {
  Lock l(mu_);
  if (swallowGesture_) {
    swallowGesture_ = false;  // this touch only woke the screen
    return;
  }
  if (screen_ != Screen::Main) return;
  pauseRotation();
  switch (g) {
    case Gesture::Tap:  // next item inside the current app
      if (curApp_ == kAppWeather) {
        weatherView_ = (weatherView_ + 1) % 3;
      } else if (curApp_ == kAppFlighty) {
        int n = int(upcomingFlights(now()).size());
        if (n < 2) return;
        flightIdx_ = (flightIdx_ % n + 1) % n;
      } else {
        int n = int(settings_.favorites.size());
        if (n < 2) return;
        cur_ = (cur_ + 1) % n;
        updateWanted();
      }
      lastNav_ = 0;
      break;
    case Gesture::SwipeLeft:
    case Gesture::SwipeRight: {  // next / previous app
      auto apps = enabledApps();
      int n = int(apps.size());
      if (n < 2) return;
      int i = 0;
      for (int k = 0; k < n; k++)
        if (apps[size_t(k)] == curApp_) i = k;
      lastNav_ = g == Gesture::SwipeLeft ? 1 : -1;
      curApp_ = apps[size_t((i + lastNav_ + n) % n)];
      if (curApp_ == kAppFlighty) flightIdx_ = 0;  // always open on the next flight
      if (curApp_ == kAppWeather) weatherView_ = 0;  // current conditions first
      updateWanted();
      break;
    }
    case Gesture::LongPress:
      openMenu();
      return;
    default:
      return;
  }
  bump();
}

// ---------------------------------------------------------------- menu

void App::openMenu() {
  Lock l(mu_);
  if (screen_ == Screen::Main) setScreen(Screen::Menu);
}

void App::closeMenu() {
  Lock l(mu_);
  if (screen_ == Screen::Menu) setScreen(Screen::Main);
}

void App::startPhoneSession() {
  Lock l(mu_);
  session_ = true;
  sessionEndAtMs_ = 0;
  sessionLastActivity_ = now();
  sessionKey_ = p_.system->randomPassword(16);
  sessionHotspot_ = false;
  // The simulator has no home network to test against; it keeps the (simulated) hotspot.
  if (p_.simulator || p_.wifi->info().state != WifiState::Connected) startSessionHotspot();
  setScreen(Screen::PhoneSettings);
  bump();
}

void App::startSessionHotspot() {
  std::string mac = p_.wifi->info().mac;
  std::string suffix;
  for (char c : mac)
    if (c != ':') suffix += char(toupper(c));
  suffix = suffix.size() >= 4 ? suffix.substr(suffix.size() - 4) : "0000";
  p_.wifi->startHotspot(std::string(DEVICE_NAME) + " " + suffix, p_.system->randomPassword(10));
  sessionHotspot_ = true;
}

void App::useSessionHotspot() {
  Lock l(mu_);
  if (!session_ || sessionHotspot_) return;
  startSessionHotspot();
  sessionLastActivity_ = now();
  bump();
}

std::string App::sessionHomeUrl() {
  Lock l(mu_);
  if (!session_ || sessionHotspot_) return "";
  platform::WifiInfo w = p_.wifi->info();
  if (w.state != WifiState::Connected || w.ip.empty()) return "";
  return "http://" + w.ip + "/?k=" + sessionKey_;
}

bool App::sessionUsesHotspot() {
  Lock l(mu_);
  return session_ && sessionHotspot_;
}

bool App::checkSessionKey(const std::string& key) {
  Lock l(mu_);
  return session_ && !sessionEndAtMs_ && !sessionKey_.empty() && key == sessionKey_;
}

void App::finishPhoneSessionSoon() {
  Lock l(mu_);
  if (!session_ || sessionEndAtMs_) return;
  if (!sessionHotspot_) {  // home network: nothing to tear down, the reply still goes out
    endPhoneSession();
    return;
  }
  sessionEndAtMs_ = p_.system->uptimeMs() + 4000;
  if (screen_ == Screen::PhoneSettings) setScreen(Screen::Main);
}

bool App::sessionClosing() {
  Lock l(mu_);
  return session_ && sessionEndAtMs_;
}

void App::endPhoneSession() {
  Lock l(mu_);
  sessionEndAtMs_ = 0;
  if (!session_) return;
  session_ = false;
  sessionKey_.clear();
  if (sessionHotspot_) p_.wifi->stopHotspot();
  sessionHotspot_ = false;
  if (screen_ == Screen::PhoneSettings) setScreen(Screen::Main);
  if (beforeWifiResult_ == Screen::PhoneSettings) beforeWifiResult_ = Screen::Main;
}

bool App::inPhoneSession() {
  Lock l(mu_);
  return session_;
}

void App::touchSession() {
  Lock l(mu_);
  sessionLastActivity_ = now();
}

void App::setBrightness(int pct) {
  Lock l(mu_);
  settings_.brightness = std::max(5, std::min(100, pct));
  p_.storage->set(kKeySettings, toJson(settings_));
  bump();
}

void App::restart() {
  Lock l(mu_);
  message_ = "Restarting...";
  restartAtMs_ = (p_.system->uptimeMs() + 1500) | 1;
  setScreen(Screen::Message);
}

void App::resetWifi() {
  Lock l(mu_);
  if (session_) endPhoneSession();
  p_.wifi->forget();
  restart();
}

void App::factoryReset() {
  Lock l(mu_);
  if (session_) endPhoneSession();
  std::string key;
  p_.storage->get(kKeyTailKey, key);
  p_.storage->clear();
  if (!key.empty()) p_.storage->set(kKeyTailKey, key);  // not a setting: keep the tails working
  p_.wifi->forget();
  restart();
}

void App::setTailKey(const std::string& key) {
  Lock l(mu_);
  tailKey_ = key;
  if (key.empty()) p_.storage->erase(kKeyTailKey);
  else p_.storage->set(kKeyTailKey, key);
  for (auto& kv : tails_) kv.second.failures = 0;  // retry tails that failed for lack of a key
}

bool App::hasTailKey() {
  Lock l(mu_);
  return !tailKey_.empty();
}

// ---------------------------------------------------------------- settings

Settings App::settings() {
  Lock l(mu_);
  return settings_;
}

bool App::applySettings(const Settings& s, std::string& error) {
  Lock l(mu_);
  if (s.favorites.empty()) {
    error = "add at least one favorite";
    return false;
  }
  for (auto& f : s.favorites) {
    if (!isValid(f)) {
      error = "invalid favorite " + describe(f);
      return false;
    }
  }
  bool calChanged = s.flighty.calendarUrl != settings_.flighty.calendarUrl;
  bool wxChanged = s.weather.lat != settings_.weather.lat || s.weather.lon != settings_.weather.lon ||
                   s.weather.fahrenheit != settings_.weather.fahrenheit;
  bool friendsChanged = s.flighty.showFriends != settings_.flighty.showFriends;
  settings_ = s;
  if (settings_.startup < 0 || settings_.startup >= int(s.favorites.size())) settings_.startup = 0;
  if (cur_ >= int(settings_.favorites.size())) cur_ = int(settings_.favorites.size()) - 1;
  auto apps = enabledApps();
  if (!apps.empty() && !appEnabled(curApp_)) curApp_ = apps.front();
  if (calChanged) resetCalendar();
  if (wxChanged) {
    bool busy = wx_.inFlight;
    wx_ = WeatherState{};
    wx_.inFlight = busy;  // its result will be dropped (URL no longer matches)
  }
  if (friendsChanged) flightIdx_ = 0;
  rotateDueMs_ = 0;  // new rotation settings start a fresh interval
  p_.storage->set(kKeySettings, toJson(settings_));
  updateWanted();
  lastNav_ = 0;
  bump();
  return true;
}

void App::changeWifi(const std::string& ssid, const std::string& password) {
  Lock l(mu_);
  pendingSsid_ = ssid;
  wifiResultDone_ = false;
  wifiResultOk_ = false;
  if (screen_ != Screen::WifiResult) beforeWifiResult_ = screen_;
  joinSsid_ = ssid;
  joinState_ = 1;
  p_.wifi->connect(ssid, password);
  setScreen(Screen::WifiResult);
}

std::string App::joinStatusJson() {
  Lock l(mu_);
  static const char* names[] = {"none", "connecting", "connected", "failed"};
  JsonDocument d;
  d["state"] = names[joinState_];
  d["ssid"] = joinSsid_;
  d["setup"] = setupHotspot_;
  std::string out;
  serializeJson(d, out);
  return out;
}

std::string App::statusJson() {
  Lock l(mu_);
  JsonDocument doc;
  platform::WifiInfo w = p_.wifi->info();
  doc["firmware"] = p_.system->firmwareVersion();
  doc["simulator"] = p_.simulator;
  doc["mock"] = mockFeeds_;
  doc["uptimeS"] = p_.system->uptimeMs() / 1000;
  doc["now"] = now();
  doc["lastUpdate"] = cache_.lastSuccessAny();
  const char* ws = "not_configured";
  switch (w.state) {
    case WifiState::Connected: ws = "connected"; break;
    case WifiState::Connecting: ws = "connecting"; break;
    case WifiState::Disconnected: ws = "disconnected"; break;
    default: break;
  }
  JsonObject wj = doc["wifi"].to<JsonObject>();
  wj["state"] = ws;
  wj["ssid"] = w.ssid;
  wj["rssi"] = w.rssi;
  wj["ip"] = w.ip;
  wj["mac"] = w.mac;
  doc["app"] = curApp_;
  doc["screen"] = curApp_ == kAppSubway ? cur_ : curApp_ == kAppWeather ? weatherView_ : flightIdx_;
  JsonObject wxj = doc["weather"].to<JsonObject>();
  wxj["lastSuccess"] = wx_.lastSuccess;
  wxj["error"] = wx_.error;
  wxj["loading"] = wx_.inFlight;
  if (wx_.lastSuccess) {
    wxj["temp"] = wx_.fc.now.temp;
    wxj["code"] = wx_.fc.now.code;
  }
  doc["session"] = session_;
  doc["setup"] = setupHotspot_;
  JsonObject cal = doc["calendar"].to<JsonObject>();
  cal["configured"] = !settings_.flighty.calendarUrl.empty();
  cal["upcoming"] = upcomingFlights(now()).size();
  cal["total"] = cal_.flights.size();
  cal["lastSuccess"] = cal_.lastSuccess;
  cal["loading"] = cal_.inFlight;
  cal["error"] = cal_.error;
  int tailsReady = 0;
  for (auto& kv : tails_) tailsReady += kv.second.png.empty() ? 0 : 1;
  cal["tails"] = tailsReady;
  cal["tailKey"] = !tailKey_.empty();
  JsonArray feeds = doc["feeds"].to<JsonArray>();
  for (int i = 0; i < cache_.feedCount(); i++) {
    const FeedState& s = cache_.state(i);
    if (s.lastAttempt == 0 && s.lastSuccess == 0) continue;
    JsonObject o = feeds.add<JsonObject>();
    o["feed"] = stations::kFeeds[i];
    o["lastSuccess"] = s.lastSuccess;
    o["error"] = s.lastError;
    o["trains"] = s.arrivals.size();
  }
  std::string out;
  serializeJson(doc, out);
  return out;
}

}  // namespace app
