// Native unit tests for the shared logic: pio test -e native
#include <unity.h>

#include <cstdio>
#include <cstring>

#include "api_keys.h"
#include "app/app.h"
#include "app/favorites.h"
#include "app/feed_cache.h"
#include "app/gesture.h"
#include "app/settings.h"
#include "fakes.h"
#include "flights/flights.h"
#include "flights/ics.h"
#include "gtfs/filter.h"
#include "weather/weather.h"
#include "gtfs/gtfs_rt.h"
#include "stations/stations.h"
#include "web/api.h"

using namespace testutil;

static const int64_t T0 = 1761600000;

void setUp() {}
void tearDown() {}

// ---------------------------------------------------------------- stations

void test_stations_hewes() {
  const stations::Station* s = stations::findStation("M14");
  TEST_ASSERT_NOT_NULL(s);
  TEST_ASSERT_EQUAL_STRING("Hewes St", s->name);
  TEST_ASSERT_EQUAL_STRING("Manhattan", stations::directionLabel(*s, 'S'));
  TEST_ASSERT_EQUAL_STRING("Outbound", stations::directionLabel(*s, 'N'));
  TEST_ASSERT_TRUE(stations::stationServes(*s, "M"));
  TEST_ASSERT_TRUE(stations::stationServes(*s, "J"));
  TEST_ASSERT_FALSE(stations::stationServes(*s, "L"));
  // J/Z feed + BDFM feed
  auto feeds = stations::feedsFor(*s, "");
  TEST_ASSERT_EQUAL(2, feeds.size());
  auto mOnly = stations::feedsFor(*s, "M");
  TEST_ASSERT_EQUAL(1, mOnly.size());
  TEST_ASSERT_EQUAL_STRING("nyct/gtfs-bdfm", stations::kFeeds[mOnly[0]]);
  TEST_ASSERT_EQUAL_STRING("https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/nyct%2Fgtfs-bdfm",
                           stations::feedUrl(mOnly[0]).c_str());
}

void test_stations_routes() {
  TEST_ASSERT_EQUAL_STRING("6", stations::findRoute("6X")->id);
  TEST_ASSERT_EQUAL_STRING("S", stations::findRoute("GS")->label);
  TEST_ASSERT_EQUAL_HEX32(0xEB6800, stations::findRoute("M")->color);
  TEST_ASSERT_EQUAL_STRING("nyct/gtfs", stations::kFeeds[stations::findRoute("7")->feed]);
  TEST_ASSERT_NULL(stations::findStation("XXX"));
}

// ---------------------------------------------------------------- decode

void test_decode_synthetic() {
  auto bytes = encodeFeed(T0, {
                                  {"M", {{"M14S", T0 + 120, T0 + 150}, {"M13S", T0 + 240, 0}}},
                                  {"6X", {{"601N", 0, T0 + 60}}},  // departure-only, express alias
                                  {"J", {{"M14N", 0, 0}}},         // no times -> dropped
                              });
  gtfs::Feed f;
  TEST_ASSERT_TRUE(gtfs::decodeFeed(bytes.data(), bytes.size(), f));
  TEST_ASSERT_EQUAL_INT64(T0, f.headerTime);
  TEST_ASSERT_EQUAL(3, f.arrivals.size());
  TEST_ASSERT_EQUAL_STRING("M", f.arrivals[0].route);
  TEST_ASSERT_EQUAL_STRING("M14S", f.arrivals[0].stop);
  TEST_ASSERT_EQUAL_INT64(T0 + 120, f.arrivals[0].time);  // arrival preferred over departure
  TEST_ASSERT_EQUAL_STRING("6", f.arrivals[2].route);
  TEST_ASSERT_EQUAL_INT64(T0 + 60, f.arrivals[2].time);
}

void test_decode_filter_and_errors() {
  auto bytes = encodeFeed(T0, {{"M", {{"M14S", T0 + 120, 0}, {"M13S", T0 + 240, 0}}}});
  gtfs::Feed f;
  TEST_ASSERT_TRUE(gtfs::decodeFeed(bytes.data(), bytes.size(), f,
                                    [](const char* s) { return strncmp(s, "M14", 3) == 0; }));
  TEST_ASSERT_EQUAL(1, f.arrivals.size());
  // Truncated input must fail cleanly, not crash.
  TEST_ASSERT_FALSE(gtfs::decodeFeed(bytes.data(), bytes.size() - 3, f));
  const uint8_t junk[] = {'<', '?', 'x', 'm', 'l', ' ', 'v'};
  TEST_ASSERT_FALSE(gtfs::decodeFeed(junk, sizeof junk, f));
  TEST_ASSERT_FALSE(gtfs::decodeFeed(nullptr, 0, f));  // no header
}

void test_decode_recorded_feed() {
  FILE* fp = fopen("mock_feeds/gtfs-jz.pb", "rb");
  if (!fp) TEST_IGNORE_MESSAGE("mock_feeds/gtfs-jz.pb not found (run from project root)");
  std::vector<uint8_t> buf;
  uint8_t tmp[4096];
  size_t n;
  while ((n = fread(tmp, 1, sizeof tmp, fp)) > 0) buf.insert(buf.end(), tmp, tmp + n);
  fclose(fp);
  gtfs::Feed f;
  TEST_ASSERT_TRUE(gtfs::decodeFeed(buf.data(), buf.size(), f));
  TEST_ASSERT_TRUE(f.arrivals.size() > 100);
  bool hewes = false;
  for (auto& a : f.arrivals)
    if (!strcmp(a.stop, "M14S") && !strcmp(a.route, "J")) hewes = true;
  TEST_ASSERT_TRUE(hewes);
}

// ---------------------------------------------------------------- filter

static std::vector<gtfs::Arrival> sampleArrivals() {
  auto mk = [](const char* r, const char* s, int64_t t) {
    gtfs::Arrival a{};
    strcpy(a.route, r);
    strcpy(a.stop, s);
    a.time = t;
    return a;
  };
  return {
      mk("M", "M14S", T0 + 600), mk("J", "M14S", T0 + 120), mk("M", "M14N", T0 + 300),
      mk("J", "M14N", T0 - 300),  // departed
      mk("J", "M14N", T0 - 10),   // within grace
      mk("M", "M13S", T0 + 60),   // other station
      mk("M", "M14", T0 + 60),    // no direction suffix
      mk("M", "M14S", T0 + 600),  // duplicate
  };
}

void test_filter_station_only() {
  auto arr = sampleArrivals();
  auto out = gtfs::select({&arr}, {"M14", "", 0, 0}, T0);
  TEST_ASSERT_EQUAL(4, out.size());
  TEST_ASSERT_EQUAL_INT64(T0 - 10, out[0].time);
  TEST_ASSERT_EQUAL_INT64(T0 + 600, out[3].time);
}

void test_filter_line_direction_walk() {
  auto arr = sampleArrivals();
  auto s = gtfs::select({&arr}, {"M14", "", 'S', 0}, T0);
  TEST_ASSERT_EQUAL(2, s.size());
  auto m = gtfs::select({&arr}, {"M14", "M", 0, 0}, T0);
  TEST_ASSERT_EQUAL(2, m.size());
  auto ms = gtfs::select({&arr}, {"M14", "M", 'S', 0}, T0);
  TEST_ASSERT_EQUAL(1, ms.size());
  TEST_ASSERT_EQUAL('S', ms[0].dir);
  // Walk time 3 min hides the J in 2 min and the departed ones.
  auto walk = gtfs::select({&arr}, {"M14", "", 0, 3}, T0);
  TEST_ASSERT_EQUAL(2, walk.size());
  TEST_ASSERT_EQUAL_INT64(T0 + 300, walk[0].time);
  // Exactly the walk time is still catchable.
  auto edge = gtfs::select({&arr}, {"M14", "", 0, 5}, T0);
  TEST_ASSERT_EQUAL(2, edge.size());
  // Multiple sources merge and sort.
  auto arr2 = sampleArrivals();
  TEST_ASSERT_EQUAL(4, gtfs::select({&arr, &arr2}, {"M14", "", 0, 0}, T0).size());
  TEST_ASSERT_EQUAL(1, gtfs::select({&arr}, {"M14", "", 0, 0}, T0, 1).size());
}

void test_minutes_until() {
  TEST_ASSERT_EQUAL(0, gtfs::minutesUntil(T0 - 5, T0));
  TEST_ASSERT_EQUAL(0, gtfs::minutesUntil(T0 + 59, T0));
  TEST_ASSERT_EQUAL(1, gtfs::minutesUntil(T0 + 60, T0));
  TEST_ASSERT_EQUAL(12, gtfs::minutesUntil(T0 + 12 * 60 + 30, T0));
}

// ---------------------------------------------------------------- favorites

void test_views_per_favorite_type() {
  using app::View;
  // Every favorite type gets Big Bullet -> Countdown Ring -> Departure Board.
  for (app::Favorite f : {app::Favorite{"M14", "", 0}, app::Favorite{"M14", "", 'S'}, app::Favorite{"M14", "M", 0},
                          app::Favorite{"M14", "M", 'S'}}) {
    auto v = app::validViews(f);
    TEST_ASSERT_EQUAL(3, v.size());
    TEST_ASSERT_TRUE(v[0] == View::BigBullet && v[1] == View::CountdownRing && v[2] == View::DepartureBoard);
    TEST_ASSERT_TRUE(app::initialView(f) == View::BigBullet);
  }
}

void test_view_cycle_and_default() {
  using app::View;
  app::Favorite f{"M14", "M", 'S', 0, "board"};
  TEST_ASSERT_TRUE(app::initialView(f) == View::DepartureBoard);
  TEST_ASSERT_TRUE(app::nextView(f, View::DepartureBoard) == View::BigBullet);  // wraps
  TEST_ASSERT_TRUE(app::nextView(f, View::BigBullet) == View::CountdownRing);
  app::Favorite g{"M14", "", 0, 0, "both"};  // removed view in old settings -> default
  TEST_ASSERT_TRUE(app::initialView(g) == View::BigBullet);
  TEST_ASSERT_TRUE(app::nextView(g, View::DepartureBoard) == View::BigBullet);
}

void test_favorite_validity() {
  TEST_ASSERT_TRUE(app::isValid({"M14", "M", 'S', 3}));
  TEST_ASSERT_FALSE(app::isValid({"M14", "L", 0}));
  TEST_ASSERT_FALSE(app::isValid({"NOPE", "", 0}));
  TEST_ASSERT_FALSE(app::isValid({"M14", "", 'X'}));
  TEST_ASSERT_FALSE(app::isValid({"M14", "", 0, -1}));
  TEST_ASSERT_EQUAL_STRING("Hewes St \xC2\xB7 M \xC2\xB7 Manhattan", app::describe({"M14", "M", 'S'}).c_str());
}

// ---------------------------------------------------------------- settings

void test_settings_roundtrip() {
  app::Settings s = app::defaultSettings();
  TEST_ASSERT_EQUAL(2, s.favorites.size());  // Hewes St, all lines, both directions: big + ring
  TEST_ASSERT_EQUAL_STRING("big", s.favorites[0].view.c_str());
  TEST_ASSERT_EQUAL_STRING("ring", s.favorites[1].view.c_str());
  s.favorites.push_back({"M14", "", 'S', 0, "board"});
  s.favorites.push_back({"M14", "M", 'S', 0, ""});
  s.favorites[3].walkMin = 4;
  s.favorites[3].view = "ring";
  s.flighty.calendarUrl = "webcal://p28-caldav.icloud.com/published/2/abc";
  s.flighty.showFriends = false;
  s.apps = {{app::kAppFlighty, true}, {app::kAppSubway, false}};
  s.clock24 = true;
  s.night.enabled = true;
  s.night.startMin = 22 * 60 + 30;
  s.night.off = true;
  std::string json = app::toJson(s);
  app::Settings back;
  std::string err;
  TEST_ASSERT_TRUE_MESSAGE(app::fromJson(json, back, err), err.c_str());
  TEST_ASSERT_EQUAL(4, back.favorites.size());
  TEST_ASSERT_EQUAL('S', back.favorites[3].dir);
  TEST_ASSERT_EQUAL(4, back.favorites[3].walkMin);
  TEST_ASSERT_EQUAL_STRING("ring", back.favorites[3].view.c_str());
  TEST_ASSERT_EQUAL(0, back.favorites[0].dir);  // seed: all lines, both directions
  TEST_ASSERT_TRUE(back.clock24);
  TEST_ASSERT_EQUAL(22 * 60 + 30, back.night.startMin);
  TEST_ASSERT_EQUAL_STRING("webcal://p28-caldav.icloud.com/published/2/abc", back.flighty.calendarUrl.c_str());
  TEST_ASSERT_FALSE(back.flighty.showFriends);
  TEST_ASSERT_EQUAL(3, back.apps.size());  // weather wasn't in the list: appended, on
  TEST_ASSERT_EQUAL_STRING("flighty", back.apps[0].id.c_str());
  TEST_ASSERT_FALSE(back.apps[1].enabled);
  TEST_ASSERT_EQUAL_STRING("weather", back.apps[2].id.c_str());
  TEST_ASSERT_TRUE(back.apps[2].enabled);
  TEST_ASSERT_TRUE(back.night.off);
  back.apps.resize(2);
  TEST_ASSERT_EQUAL_STRING(json.c_str(), app::toJson(back).c_str());
}

void test_settings_rejects_bad_input() {
  app::Settings s;
  std::string err;
  TEST_ASSERT_FALSE(app::fromJson("{nope", s, err));
  TEST_ASSERT_FALSE(app::fromJson("{\"favorites\":[{\"station\":\"M14\",\"route\":\"L\"}]}", s, err));
  TEST_ASSERT_FALSE(app::fromJson(
      "{\"favorites\":[],\"display\":{\"night\":{\"start\":\"25:00\"}}}", s, err));
  TEST_ASSERT_TRUE(app::fromJson("{\"favorites\":[{\"station\":\"M14\"}],\"startup\":9}", s, err));
  TEST_ASSERT_EQUAL(0, s.startup);  // clamped
}

void test_settings_apps_migration_and_validation() {
  app::Settings s;
  std::string err;
  // Settings saved before apps existed: every app on, Subway first.
  TEST_ASSERT_TRUE(app::fromJson("{\"favorites\":[{\"station\":\"M14\"}]}", s, err));
  TEST_ASSERT_EQUAL(3, s.apps.size());
  TEST_ASSERT_EQUAL_STRING("subway", s.apps[0].id.c_str());
  TEST_ASSERT_TRUE(s.apps[0].enabled && s.apps[1].enabled && s.apps[2].enabled);
  TEST_ASSERT_TRUE(s.flighty.showFriends);
  // Unknown and duplicate apps dropped; an app new to this device is appended, on.
  TEST_ASSERT_TRUE(app::fromJson("{\"apps\":[{\"id\":\"clock\"},{\"id\":\"weather\"},{\"id\":\"subway\"},"
                                 "{\"id\":\"subway\",\"on\":false}],\"favorites\":[{\"station\":\"M14\"}]}", s, err));
  TEST_ASSERT_EQUAL(3, s.apps.size());
  TEST_ASSERT_EQUAL_STRING("weather", s.apps[0].id.c_str());
  TEST_ASSERT_TRUE(s.apps[1].enabled);
  TEST_ASSERT_EQUAL_STRING("flighty", s.apps[2].id.c_str());
  TEST_ASSERT_TRUE(s.apps[2].enabled);
  // At least one app must be on; links must look like links.
  TEST_ASSERT_FALSE(app::fromJson("{\"apps\":[{\"id\":\"subway\",\"on\":false},{\"id\":\"flighty\",\"on\":false},"
                                  "{\"id\":\"weather\",\"on\":false}],"
                                  "\"favorites\":[{\"station\":\"M14\"}]}", s, err));
  TEST_ASSERT_FALSE(app::fromJson("{\"flighty\":{\"url\":\"ftp://x\"},\"favorites\":[{\"station\":\"M14\"}]}", s, err));
  TEST_ASSERT_TRUE(app::fromJson("{\"flighty\":{\"url\":\"  https://x.test/c.ics  \"},\"favorites\":[{\"station\":\"M14\"}]}", s, err));
  TEST_ASSERT_EQUAL_STRING("https://x.test/c.ics", s.flighty.calendarUrl.c_str());
  TEST_ASSERT_EQUAL_STRING("https://h/p", app::calendarFetchUrl("webcal://h/p").c_str());
  TEST_ASSERT_EQUAL_STRING("https://h/p", app::calendarFetchUrl("webcals://h/p").c_str());
}

static void connect(FakePlatform& fp);  // defined with the app tests below

void test_old_default_favorites_migrate() {
  // A device still on an earlier build's untouched seed list moves to today's defaults...
  FakePlatform fp;
  connect(fp);
  fp.storage.kv["settings"] =
      "{\"favorites\":[{\"station\":\"M14\"},{\"station\":\"M14\",\"dir\":\"S\"},"
      "{\"station\":\"M14\",\"route\":\"M\"},{\"station\":\"M14\",\"route\":\"M\",\"dir\":\"S\"}],"
      "\"flighty\":{\"url\":\"https://x.test/c.ics\"}}";
  app::App a(fp.p());
  a.begin();
  app::Settings s = a.settings();
  TEST_ASSERT_EQUAL(2, s.favorites.size());
  TEST_ASSERT_TRUE(s.favorites[0].route.empty() && s.favorites[0].dir == 0);
  TEST_ASSERT_EQUAL_STRING("https://x.test/c.ics", s.flighty.calendarUrl.c_str());  // the rest is kept
  // ...but a customized list is left alone.
  std::vector<app::Favorite> mine = {{"M14", "M", 'S', 3, "big"}};
  TEST_ASSERT_FALSE(app::isOldDefaultFavorites(mine));
  TEST_ASSERT_TRUE(app::isOldDefaultFavorites(
      {{"M14", "M", 'S', 0, "big"}, {"M14", "M", 'S', 0, "ring"}, {"M14", "", 0, 0, "board"}}));
}

void test_night_window() {
  app::NightSchedule n;
  n.enabled = true;
  n.startMin = 23 * 60;
  n.endMin = 7 * 60;
  TEST_ASSERT_TRUE(app::inNightWindow(n, 23 * 60));
  TEST_ASSERT_TRUE(app::inNightWindow(n, 2 * 60));
  TEST_ASSERT_FALSE(app::inNightWindow(n, 7 * 60));
  TEST_ASSERT_FALSE(app::inNightWindow(n, 12 * 60));
  n.startMin = 1 * 60;
  n.endMin = 5 * 60;
  TEST_ASSERT_TRUE(app::inNightWindow(n, 3 * 60));
  TEST_ASSERT_FALSE(app::inNightWindow(n, 23 * 60));
  app::Settings s;
  s.brightness = 70;
  s.night = n;
  s.night.dimLevel = 15;
  TEST_ASSERT_EQUAL(15, app::effectiveBrightness(s, 3 * 60));
  TEST_ASSERT_EQUAL(70, app::effectiveBrightness(s, 12 * 60));
  s.night.off = true;
  TEST_ASSERT_EQUAL(0, app::effectiveBrightness(s, 3 * 60));
}

// ---------------------------------------------------------------- scheduler / cache

void test_scheduler_intervals() {
  app::FeedCache c(4);
  c.setWanted({1}, {1, 2});
  TEST_ASSERT_EQUAL(1, c.nextDue(T0));  // visible first
  c.markStarted(1, T0);
  TEST_ASSERT_EQUAL(2, c.nextDue(T0));  // in-flight feed skipped
  c.markStarted(2, T0);
  TEST_ASSERT_EQUAL(-1, c.nextDue(T0));
  c.markSuccess(1, T0, {});
  c.markSuccess(2, T0, {});
  TEST_ASSERT_EQUAL(-1, c.nextDue(T0 + 29));
  TEST_ASSERT_EQUAL(1, c.nextDue(T0 + 30));        // visible every 30 s
  TEST_ASSERT_EQUAL_INT64(T0 + 180, c.dueAt(2));   // background every 3 min
  TEST_ASSERT_EQUAL(-1, c.nextDue(T0 + 0) );
  TEST_ASSERT_TRUE(c.dueAt(0) == INT64_MAX);       // unwanted
  // Failure on a visible feed retries sooner.
  c.markStarted(1, T0 + 30);
  c.markFailure(1, T0 + 30, "timeout");
  TEST_ASSERT_EQUAL_INT64(T0 + 45, c.dueAt(1));
  c.expedite();
  TEST_ASSERT_EQUAL(1, c.nextDue(T0 + 31));
}

void test_first_load_retries_fast() {
  app::FeedCache c(3);
  c.setWanted({0}, {0, 1});
  // Right after boot the MTA is unreachable: both feeds retry every 3 s, visible or not.
  c.markStarted(0, T0);
  c.markFailure(0, T0, "dns");
  c.markStarted(1, T0);
  c.markFailure(1, T0, "dns");
  TEST_ASSERT_EQUAL_INT64(T0 + 3, c.dueAt(0));
  TEST_ASSERT_EQUAL_INT64(T0 + 3, c.dueAt(1));
  TEST_ASSERT_EQUAL(-1, c.nextDue(T0 + 2));
  TEST_ASSERT_EQUAL(0, c.nextDue(T0 + 3));
  // Once a feed has loaded, a later failure falls back to the slower retry.
  c.markStarted(0, T0 + 3);
  c.markSuccess(0, T0 + 3, {});
  c.markStarted(0, T0 + 33);
  c.markFailure(0, T0 + 33, "timeout");
  TEST_ASSERT_EQUAL_INT64(T0 + 33 + app::kRetryIntervalS, c.dueAt(0));
  TEST_ASSERT_EQUAL_INT64(T0 + 3, c.dueAt(1));  // still never loaded
}

void test_cache_status() {
  app::FeedCache c(3);
  c.setWanted({0, 1}, {0, 1});
  TEST_ASSERT_TRUE(c.status({0, 1}, T0) == app::DataStatus::Loading);
  c.markFailure(0, T0, "dns");
  c.markFailure(1, T0, "dns");
  TEST_ASSERT_TRUE(c.status({0, 1}, T0) == app::DataStatus::Unreachable);
  c.markSuccess(0, T0, {});
  TEST_ASSERT_TRUE(c.status({0}, T0 + 10) == app::DataStatus::Fresh);
  TEST_ASSERT_TRUE(c.status({0, 1}, T0 + 10) == app::DataStatus::Stale);  // partial
  c.markSuccess(1, T0, {});
  int64_t age = 0;
  TEST_ASSERT_TRUE(c.status({0, 1}, T0 + 60, &age) == app::DataStatus::Fresh);
  TEST_ASSERT_TRUE(c.status({0, 1}, T0 + 400, &age) == app::DataStatus::Stale);
  TEST_ASSERT_EQUAL_INT64(400, age);
  // Failures after a success keep the cached data (still Stale, not blank).
  c.markFailure(0, T0 + 500, "timeout");
  TEST_ASSERT_TRUE(c.status({0}, T0 + 500) == app::DataStatus::Stale);
}

// ---------------------------------------------------------------- gestures

void test_gestures() {
  using app::Gesture;
  app::GestureRecognizer g;
  // tap
  TEST_ASSERT_TRUE(g.update(true, 100, 100, 0) == Gesture::None);
  TEST_ASSERT_TRUE(g.update(true, 104, 102, 80) == Gesture::None);
  TEST_ASSERT_TRUE(g.update(false, 0, 0, 120) == Gesture::Tap);
  // swipe left
  g.update(true, 250, 180, 1000);
  g.update(true, 200, 185, 1050);
  g.update(true, 120, 190, 1100);
  TEST_ASSERT_TRUE(g.update(false, 0, 0, 1150) == Gesture::SwipeLeft);
  // swipe right
  g.update(true, 100, 180, 2000);
  g.update(true, 220, 170, 2100);
  TEST_ASSERT_TRUE(g.update(false, 0, 0, 2150) == Gesture::SwipeRight);
  // vertical drag = nothing
  g.update(true, 180, 100, 3000);
  g.update(true, 185, 250, 3100);
  TEST_ASSERT_TRUE(g.update(false, 0, 0, 3150) == Gesture::None);
  // long press fires once while held, release does nothing
  g.update(true, 180, 180, 4000);
  TEST_ASSERT_TRUE(g.update(true, 182, 181, 4900) == Gesture::None);
  TEST_ASSERT_TRUE(g.update(true, 182, 181, 5000) == Gesture::LongPress);
  TEST_ASSERT_TRUE(g.update(true, 182, 181, 5200) == Gesture::None);
  TEST_ASSERT_TRUE(g.update(false, 0, 0, 5300) == Gesture::None);
  // slow hold that moved is not a long press
  g.update(true, 180, 180, 6000);
  g.update(true, 210, 180, 6500);
  TEST_ASSERT_TRUE(g.update(true, 210, 180, 7200) == Gesture::None);
  TEST_ASSERT_TRUE(g.update(false, 0, 0, 7300) == Gesture::None);
}

// ---------------------------------------------------------------- app

static void connect(FakePlatform& fp) {
  fp.wifi.i.state = platform::WifiState::Connected;
  fp.wifi.i.ssid = "Home";
  fp.wifi.i.mac = "AA:BB:CC:DD:EE:F1";
}

// ---------------------------------------------------------------- calendar / flights

static std::string readFixture(const char* path) {
  FILE* fp = fopen(path, "rb");
  if (!fp) return "";
  std::string s;
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, fp)) > 0) s.append(buf, n);
  fclose(fp);
  return s;
}

static const flights::Flight* findFlight(const std::vector<flights::Flight>& v, const char* number) {
  for (auto& f : v)
    if (f.number == number) return &f;
  return nullptr;
}

void test_ics_parse_flighty_export() {
  std::string text = readFixture("test/fixtures/flighty_sample.ics");
  if (text.empty()) TEST_IGNORE_MESSAGE("test/fixtures/flighty_sample.ics not found (run from project root)");
  auto events = ics::parse(text);
  TEST_ASSERT_EQUAL(8, events.size());
  auto fl = flights::fromEvents(events);
  TEST_ASSERT_EQUAL(7, fl.size());  // the dinner isn't a flight

  // Mine: 2026-11-14 10:51 EST = 15:51 UTC.
  const flights::Flight* f = findFlight(fl, "UA 3715");
  TEST_ASSERT_NOT_NULL(f);
  TEST_ASSERT_TRUE(f->who.empty());
  TEST_ASSERT_EQUAL_STRING("BUF", f->from.c_str());
  TEST_ASSERT_EQUAL_STRING("EWR", f->to.c_str());
  TEST_ASSERT_EQUAL_STRING("United", f->airline.c_str());
  TEST_ASSERT_EQUAL_STRING("Buffalo", f->fromCity.c_str());
  TEST_ASSERT_EQUAL_STRING("Newark", f->toCity.c_str());
  TEST_ASSERT_EQUAL_STRING("17A", f->seat.c_str());
  TEST_ASSERT_EQUAL_INT64(1794671460, f->depart);
  TEST_ASSERT_EQUAL_INT64(1794671460 + 98 * 60, f->arrive);
  TEST_ASSERT_EQUAL(-5 * 3600, f->depOffsetS);
  TEST_ASSERT_FALSE(f->canceled);
  TEST_ASSERT_EQUAL_STRING("10:51 AM EST", flights::formatLocal(f->dep, false).c_str());
  TEST_ASSERT_EQUAL_STRING("12:29 PM EST", flights::formatLocal(f->arr, false).c_str());
  TEST_ASSERT_EQUAL_STRING("10:51 EST", flights::formatLocal(f->dep, true).c_str());
  TEST_ASSERT_EQUAL_STRING("Sat, Nov 14", flights::dateLabel(*f).c_str());

  // Canceled duplicate.
  TEST_ASSERT_TRUE(findFlight(fl, "UA 4475")->canceled);

  // Friend in Chicago (CST, -6) with a nested VALARM.
  f = findFlight(fl, "UA 455");
  TEST_ASSERT_EQUAL_STRING("Jordan", f->who.c_str());
  TEST_ASSERT_EQUAL_INT64(1794164100, f->depart);  // 2026-11-08 12:55 CST
  TEST_ASSERT_EQUAL_STRING("3:57 PM MST", flights::formatLocal(f->arr, false).c_str());

  // Summer: EDT (-4), and a lowercase friend name.
  f = findFlight(fl, "AI 116");
  TEST_ASSERT_EQUAL(-4 * 3600, f->depOffsetS);
  TEST_ASSERT_EQUAL_INT64(1815697800, f->depart);  // 2027-07-15 20:30 EDT
  TEST_ASSERT_EQUAL_STRING("Amaan", flights::displayName(f->who).c_str());
  TEST_ASSERT_EQUAL_STRING("Air India", f->airline.c_str());

  // India, +05:30, no DST.
  f = findFlight(fl, "LH 757");
  TEST_ASSERT_EQUAL(19800, f->depOffsetS);
  TEST_ASSERT_EQUAL_INT64(1799184000, f->depart);  // 2027-01-06 02:50 IST
  TEST_ASSERT_EQUAL_STRING("2:50 AM GMT+5:30", flights::formatLocal(f->dep, false).c_str());

  // A friend's cancellation keeps the name.
  f = findFlight(fl, "AA 2306");
  TEST_ASSERT_TRUE(f->canceled);
  TEST_ASSERT_EQUAL_STRING("Casey", f->who.c_str());

  // UTC times are taken as UTC.
  TEST_ASSERT_EQUAL_INT64(1796130000, findFlight(fl, "AA 321")->depart);
}

void test_ics_parse_edge_cases() {
  // Bare LF line endings, folded summary, escaped text, missing DTEND, garbage lines.
  std::string text =
      "BEGIN:VCALENDAR\nnot a property line\nBEGIN:VEVENT\nUID:x\nSUMMARY:Pat: \xE2\x9C\x88 SEA\xE2\x86\x92\n"
      "  JFK \xE2\x80\xA2 AS 12\nDESCRIPTION:Alaska 12\\nSeattle to New York\\, NY\nDTSTART:20270301T120000Z\n"
      "END:VEVENT\nBEGIN:VEVENT\nSUMMARY:no start\nEND:VEVENT\nEND:VCALENDAR\n";
  auto ev = ics::parse(text);
  TEST_ASSERT_EQUAL(1, ev.size());
  TEST_ASSERT_EQUAL_INT64(ev[0].start, ev[0].end);
  flights::Flight f;
  TEST_ASSERT_TRUE(flights::fromEvent(ev[0], f));
  TEST_ASSERT_EQUAL_STRING("Pat", f.who.c_str());
  TEST_ASSERT_EQUAL_STRING("JFK", f.to.c_str());
  TEST_ASSERT_EQUAL_STRING("AS 12", f.number.c_str());
  TEST_ASSERT_EQUAL_STRING("New York, NY", f.toCity.c_str());
  TEST_ASSERT_EQUAL_STRING("Alaska", f.airline.c_str());
  // Not flights.
  ics::Event e;
  e.summary = "Lunch \xE2\x86\x92 park";
  TEST_ASSERT_FALSE(flights::fromEvent(e, f));
  e.summary = "Team sync";
  TEST_ASSERT_FALSE(flights::fromEvent(e, f));
  TEST_ASSERT_EQUAL(0, ics::parse("").size());
  TEST_ASSERT_EQUAL(0, ics::parse("BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nDTSTART;TZID=Nowhere/Zone:bad\r\nEND:VEVENT").size());
}

void test_flights_upcoming_and_status() {
  auto mk = [](const char* num, const char* who, int64_t dep, int64_t dur, bool canceled = false) {
    flights::Flight f;
    f.number = num;
    f.uid = num;
    f.who = who;
    f.depart = dep;
    f.arrive = dep + dur;
    f.depOffsetS = -5 * 3600;
    f.canceled = canceled;
    return f;
  };
  const int64_t now = 1794600000;  // 2026-11-13 ~17:20 EST
  std::vector<flights::Flight> all = {
      mk("LATER", "", now + 5 * 86400, 3600), mk("SOON", "", now + 2 * 3600, 3600),
      mk("FRIEND", "Jordan", now + 3600, 3600), mk("AIR", "Riley", now - 1800, 7200),
      mk("GONE", "", now - 7200, 3600), mk("JUSTLANDED", "", now - 3600, 2700),
      mk("CXL", "", now + 2 * 3600, 3600, true)};
  auto up = flights::upcoming(all, now, true);
  TEST_ASSERT_EQUAL(5, up.size());
  TEST_ASSERT_EQUAL_STRING("JUSTLANDED", up[0].number.c_str());  // landed 15 min ago: still shown
  TEST_ASSERT_EQUAL_STRING("AIR", up[1].number.c_str());
  TEST_ASSERT_EQUAL_STRING("FRIEND", up[2].number.c_str());
  TEST_ASSERT_EQUAL_STRING("SOON", up[3].number.c_str());
  TEST_ASSERT_EQUAL_STRING("LATER", up[4].number.c_str());
  auto mine = flights::upcoming(all, now, false);
  TEST_ASSERT_EQUAL(3, mine.size());
  for (auto& f : mine) TEST_ASSERT_TRUE(f.who.empty());

  TEST_ASSERT_EQUAL_STRING("Landed", flights::statusText(up[0], now).c_str());
  TEST_ASSERT_EQUAL_STRING("Lands in 1h 30m", flights::statusText(up[1], now).c_str());
  TEST_ASSERT_TRUE(flights::phase(up[1], now) == flights::Phase::Airborne);
  TEST_ASSERT_TRUE(flights::progress(up[1], now) > 0.24f && flights::progress(up[1], now) < 0.26f);
  TEST_ASSERT_EQUAL_STRING("Departs in 1h 00m", flights::statusText(up[2], now).c_str());
  TEST_ASSERT_EQUAL_STRING("Departs in 25 min", flights::statusText(up[2], now + 35 * 60).c_str());
  TEST_ASSERT_EQUAL_STRING("In 5 days", flights::statusText(up[4], now).c_str());
  flights::Flight tomorrow = mk("T", "", now + 20 * 3600, 3600);  // 13:20 EST the next day
  TEST_ASSERT_EQUAL_STRING("Tomorrow", flights::statusText(tomorrow, now).c_str());
}

void test_app_flighty_page() {
  FakePlatform fp;
  connect(fp);
  std::string cal = readFixture("test/fixtures/flighty_sample.ics");
  if (cal.empty()) TEST_IGNORE_MESSAGE("fixture missing");
  platform::HttpResult r;
  r.status = 200;
  r.body.assign(cal.begin(), cal.end());
  fp.http.responses["icloud.test"] = r;
  fp.system.t = 1794500000;  // 2026-11-12, before every fixture flight but the Nov 8 one
  fp.storage.kv["logo_key"] = "TESTKEY";  // tails need a key (built in or saved)
  app::App a(fp.p());
  a.begin();
  a.onGesture(app::Gesture::SwipeRight);  // Subway -> (wrap) Flighty, the last app
  TEST_ASSERT_EQUAL_STRING("flighty", a.currentApp().c_str());
  app::ViewModel vm = a.viewModel();
  TEST_ASSERT_FALSE(vm.flights.configured);
  // Not set up yet: the screen shows a QR to the how-to, served by the Puck on the home network.
  TEST_ASSERT_TRUE(vm.flights.helpUrl.empty());  // fake Wi-Fi has no IP yet
  fp.wifi.i.ip = "192.168.1.50";
  vm = a.viewModel();
  TEST_ASSERT_EQUAL_STRING("http://192.168.1.50/flighty", vm.flights.helpUrl.c_str());
  TEST_ASSERT_TRUE(web::isPublicPath("GET", "/flighty"));
  TEST_ASSERT_FALSE(web::isPublicPath("POST", "/flighty"));
  TEST_ASSERT_FALSE(web::isPublicPath("GET", "/"));
  TEST_ASSERT_FALSE(web::isPublicPath("GET", "/api/settings"));
  TEST_ASSERT_TRUE(web::isPublicPath("GET", "/flighty/1-profile.jpg"));
  TEST_ASSERT_FALSE(web::isPublicPath("GET", "/flighty/../app.js"));
  TEST_ASSERT_FALSE(web::isPublicPath("GET", "/flighty/x.json"));
  TEST_ASSERT_EQUAL_STRING("<html>flighty how-to</html>", web::handle(a, {"GET", "/flighty", ""}).body.c_str());
  TEST_ASSERT_EQUAL(2, vm.appIndex);
  TEST_ASSERT_EQUAL(3, vm.appCount);

  app::Settings s = a.settings();
  s.flighty.calendarUrl = "webcal://icloud.test/published/2/abc";
  std::string err;
  TEST_ASSERT_TRUE(a.applySettings(s, err));
  vm = a.viewModel();
  TEST_ASSERT_TRUE(vm.flights.configured);
  TEST_ASSERT_TRUE(vm.flights.status == app::DataStatus::Loading);
  TEST_ASSERT_TRUE(vm.flights.helpUrl.empty());
  TEST_ASSERT_TRUE(a.fetchWorkerStep());  // calendar first while Flighty is on screen
  TEST_ASSERT_EQUAL(1, fp.http.calls);
  vm = a.viewModel();
  TEST_ASSERT_TRUE(vm.flights.status == app::DataStatus::Fresh);
  // Upcoming, not canceled, soonest first: UA 3715 (Nov 14), AA 321 (Dec 1), LH 757 (Jan 6), AI 116 (Jul 15).
  TEST_ASSERT_EQUAL(4, vm.flights.count);
  TEST_ASSERT_EQUAL_STRING("UA 3715", vm.flights.flight.number.c_str());
  a.onGesture(app::Gesture::Tap);
  TEST_ASSERT_EQUAL_STRING("AA 321", a.viewModel().flights.flight.number.c_str());
  a.onGesture(app::Gesture::Tap);
  a.onGesture(app::Gesture::Tap);
  a.onGesture(app::Gesture::Tap);  // wraps to the next flight
  TEST_ASSERT_EQUAL(0, a.viewModel().flights.index);
  a.onGesture(app::Gesture::Tap);
  // Leaving and coming back starts on the next flight again.
  a.onGesture(app::Gesture::SwipeLeft);
  a.onGesture(app::Gesture::SwipeRight);
  TEST_ASSERT_EQUAL(0, a.viewModel().flights.index);

  // Tails: one Logostream request per airline, flight on screen first, PNG checked.
  TEST_ASSERT_EQUAL_STRING("UA", vm.flights.tail.c_str());
  TEST_ASSERT_FALSE(vm.flights.tailReady);
  platform::HttpResult png;
  png.status = 200;
  png.body = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13};
  fp.http.responses["logostream.dev/airlines/iata/UA?variant=tail&key="] = png;
  platform::HttpResult notPng;
  notPng.status = 200;
  notPng.body = {'{', '}', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
  fp.http.responses["logostream.dev/airlines/iata/AA"] = notPng;
  while (a.fetchWorkerStep()) {
  }
  vm = a.viewModel();
  TEST_ASSERT_TRUE(vm.flights.tailReady);
  std::vector<uint8_t> got;
  TEST_ASSERT_TRUE(a.tailPng("UA", got));
  TEST_ASSERT_EQUAL(12, got.size());
  TEST_ASSERT_FALSE(a.tailPng("AA", got));      // not a PNG: rejected, retried later
  TEST_ASSERT_EQUAL(4, fp.http.callsTo("logostream"));  // UA, AA, LH, AI once each
  TEST_ASSERT_EQUAL(1, fp.http.callsTo("/iata/UA?"));
  TEST_ASSERT_FALSE(a.fetchWorkerStep());        // nothing due right after
  TEST_ASSERT_EQUAL_STRING("UA", flights::airlineCode(vm.flights.flight).c_str());

  // Just my flights.
  s = a.settings();
  s.flighty.showFriends = false;
  TEST_ASSERT_TRUE(a.applySettings(s, err));
  vm = a.viewModel();
  TEST_ASSERT_EQUAL(2, vm.flights.count);
  TEST_ASSERT_TRUE(vm.flights.flight.who.empty());

  // Refresh schedule: not again right away; a failed refresh keeps the flights.
  fp.http.responses.clear();
  fp.system.t += app::App::kCalendarVisibleIntervalS + 1;
  while (a.fetchWorkerStep()) {
  }
  vm = a.viewModel();
  TEST_ASSERT_EQUAL(2, vm.flights.count);
  TEST_ASSERT_TRUE(vm.flights.status == app::DataStatus::Fresh);

  // A link that isn't a calendar.
  platform::HttpResult html;
  html.status = 200;
  std::string page = "<html>Sign in</html>";
  html.body.assign(page.begin(), page.end());
  fp.http.responses["bad.test"] = html;
  s.flighty.calendarUrl = "https://bad.test/x";
  TEST_ASSERT_TRUE(a.applySettings(s, err));
  while (a.fetchWorkerStep()) {
  }
  vm = a.viewModel();
  TEST_ASSERT_EQUAL(0, vm.flights.count);
  TEST_ASSERT_TRUE(vm.flights.status == app::DataStatus::Unreachable);
  TEST_ASSERT_TRUE(a.statusJson().find("not a calendar") != std::string::npos);
}

void test_auto_rotate() {
  FakePlatform fp;
  connect(fp);
  std::string cal = readFixture("test/fixtures/flighty_sample.ics");
  if (cal.empty()) TEST_IGNORE_MESSAGE("fixture missing");
  platform::HttpResult r;
  r.status = 200;
  r.body.assign(cal.begin(), cal.end());
  fp.http.responses["icloud.test"] = r;
  fp.system.t = 1794500000;  // 4 upcoming fixture flights
  app::App a(fp.p());
  a.begin();
  app::Settings s = a.settings();
  s.favorites = {{"M14", "", 0, 0, "big"}, {"M14", "", 0, 0, "ring"}, {"M14", "", 'S', 0, "board"}};
  s.flighty.calendarUrl = "https://icloud.test/cal.ics";
  s.rotate.enabled = true;
  s.rotate.seconds = 10;
  s.apps = {{app::kAppSubway, true, 0}, {app::kAppFlighty, true, 3}};  // all subway, 3 flights
  std::string err;
  TEST_ASSERT_TRUE(a.applySettings(s, err));
  while (a.fetchWorkerStep()) {
  }

  auto tick = [&](uint64_t ms) {
    fp.system.ms = ms;
    a.loop();
  };
  tick(1000);  // schedules the first step for 11 s
  tick(10999);
  TEST_ASSERT_EQUAL(0, a.currentFavorite());
  tick(11000);
  TEST_ASSERT_EQUAL(1, a.currentFavorite());
  TEST_ASSERT_EQUAL(0, a.lastNav());  // same app: cross-fade
  tick(21000);
  TEST_ASSERT_EQUAL(2, a.currentFavorite());
  tick(31000);  // end of Subway -> Flighty, first flight
  TEST_ASSERT_EQUAL_STRING("flighty", a.currentApp().c_str());
  TEST_ASSERT_EQUAL(0, a.currentFlight());
  TEST_ASSERT_EQUAL(1, a.lastNav());  // slides like a swipe
  tick(41000);
  tick(51000);
  TEST_ASSERT_EQUAL(2, a.currentFlight());
  tick(61000);  // Flighty limited to 3 screens -> back to Subway's first favorite
  TEST_ASSERT_EQUAL_STRING("subway", a.currentApp().c_str());
  TEST_ASSERT_EQUAL(0, a.currentFavorite());

  // A touch pauses rotation for at least 30 s.
  fp.system.ms = 65000;
  a.onAnyTouch();
  tick(71000);
  tick(94999);
  TEST_ASSERT_EQUAL(0, a.currentFavorite());
  tick(95000);
  TEST_ASSERT_EQUAL(1, a.currentFavorite());

  // Not while the menu is open; a full interval after it closes.
  a.openMenu();
  tick(200000);
  TEST_ASSERT_EQUAL(1, a.currentFavorite());
  a.closeMenu();
  tick(200001);
  tick(209999);
  TEST_ASSERT_EQUAL(1, a.currentFavorite());
  tick(210001);
  TEST_ASSERT_EQUAL(2, a.currentFavorite());

  // An app with nothing to show is skipped; a limit above the count shows them all.
  s = a.settings();
  s.flighty.calendarUrl.clear();
  TEST_ASSERT_TRUE(a.applySettings(s, err));
  tick(300000);
  tick(310000);  // fav 2 is Subway's last: Flighty has nothing, so wrap to fav 0
  TEST_ASSERT_EQUAL_STRING("subway", a.currentApp().c_str());
  TEST_ASSERT_EQUAL(0, a.currentFavorite());

  // Off: nothing moves.
  s.rotate.enabled = false;
  TEST_ASSERT_TRUE(a.applySettings(s, err));
  tick(400000);
  tick(500000);
  TEST_ASSERT_EQUAL(0, a.currentFavorite());

  // Settings round-trip and clamping.
  s.rotate = {true, 2};
  s.apps[1].rotateScreens = 3;
  app::Settings back;
  TEST_ASSERT_TRUE(app::fromJson(app::toJson(s), back, err));
  TEST_ASSERT_TRUE(back.rotate.enabled);
  TEST_ASSERT_EQUAL(app::kRotateMinS, back.rotate.seconds);
  TEST_ASSERT_EQUAL(3, back.apps[1].rotateScreens);
}

// ---------------------------------------------------------------- weather

void test_weather_parse_and_labels() {
  std::string json = readFixture("test/fixtures/openmeteo_brooklyn.json");
  if (json.empty()) TEST_IGNORE_MESSAGE("fixture missing");
  weather::Forecast f;
  std::string err;
  TEST_ASSERT_TRUE_MESSAGE(weather::parseForecast(json, f, err), err.c_str());
  TEST_ASSERT_EQUAL(-18000, f.utcOffsetS);
  TEST_ASSERT_EQUAL(96, f.hours.size());
  TEST_ASSERT_EQUAL(4, f.days.size());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 67.2f, f.now.temp);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 71.3f, f.now.feels);
  TEST_ASSERT_EQUAL(80, f.now.code);
  TEST_ASSERT_FALSE(f.now.isDay);
  TEST_ASSERT_EQUAL(95, f.now.humidity);
  TEST_ASSERT_EQUAL(97, f.days[0].precipProb);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 57.7f, f.days[1].hi);

  // Hours from now: the current hour first ("Now"), then local clock hours.
  int64_t now = f.hours[1].time + 600;  // 10 min into the second hour
  auto next = weather::nextHours(f, now, 6);
  TEST_ASSERT_EQUAL(6, next.size());
  TEST_ASSERT_EQUAL_INT64(f.hours[1].time, next[0].time);
  TEST_ASSERT_EQUAL_STRING("Now", weather::hourLabel(f, next[0], now, false).c_str());
  TEST_ASSERT_EQUAL_STRING("2AM", weather::hourLabel(f, next[1], now, false).c_str());  // 1793944800 = 01:00 EST
  TEST_ASSERT_EQUAL_STRING("02", weather::hourLabel(f, next[1], now, true).c_str());
  TEST_ASSERT_EQUAL_STRING("Today", weather::dayLabel(f, f.days[0], now).c_str());
  TEST_ASSERT_EQUAL_STRING("Sat", weather::dayLabel(f, f.days[1], now).c_str());  // 2026-11-07

  // Conditions.
  TEST_ASSERT_TRUE(weather::iconFor(0) == weather::Icon::Clear);
  TEST_ASSERT_TRUE(weather::iconFor(2) == weather::Icon::PartlyCloudy);
  TEST_ASSERT_TRUE(weather::iconFor(48) == weather::Icon::Fog);
  TEST_ASSERT_TRUE(weather::iconFor(53) == weather::Icon::Drizzle);
  TEST_ASSERT_TRUE(weather::iconFor(81) == weather::Icon::Rain);
  TEST_ASSERT_TRUE(weather::iconFor(86) == weather::Icon::Snow);
  TEST_ASSERT_TRUE(weather::iconFor(99) == weather::Icon::Thunder);
  TEST_ASSERT_EQUAL_STRING("Showers", weather::describe(80));
  TEST_ASSERT_FALSE(weather::parseForecast("{\"error\":true,\"reason\":\"Latitude must be in range\"}", f, err));
  TEST_ASSERT_TRUE(err.find("Latitude") != std::string::npos);
  TEST_ASSERT_FALSE(weather::parseForecast("<html>", f, err));

  // URLs.
  std::string u = weather::forecastUrl(40.7069, -73.9534, true);
  TEST_ASSERT_TRUE(u.find("latitude=40.7069&longitude=-73.9534") != std::string::npos);
  TEST_ASSERT_TRUE(u.find("temperature_unit=fahrenheit") != std::string::npos);
  TEST_ASSERT_TRUE(weather::forecastUrl(1, 2, false).find("celsius") != std::string::npos);
  TEST_ASSERT_EQUAL_STRING("San%20Jos%C3%A9", weather::urlEncode("San Jos\xC3\xA9").c_str());

  std::vector<weather::Place> places;
  TEST_ASSERT_TRUE(weather::parseGeocode(
      "{\"results\":[{\"name\":\"Brooklyn\",\"latitude\":40.65,\"longitude\":-73.95,\"country\":\"United States\","
      "\"admin1\":\"New York\",\"postcodes\":[\"11201\",\"11202\"]}]}",
      places, err));
  TEST_ASSERT_EQUAL(1, places.size());
  TEST_ASSERT_EQUAL_STRING("New York", places[0].region.c_str());
  TEST_ASSERT_TRUE(weather::parseGeocode("{\"generationtime_ms\":0.2}", places, err));  // nothing found
  TEST_ASSERT_EQUAL(0, places.size());
}

void test_app_weather_page() {
  FakePlatform fp;
  connect(fp);
  std::string json = readFixture("test/fixtures/openmeteo_brooklyn.json");
  if (json.empty()) TEST_IGNORE_MESSAGE("fixture missing");
  platform::HttpResult r;
  r.status = 200;
  r.body.assign(json.begin(), json.end());
  fp.http.responses["api.open-meteo.com/v1/forecast"] = r;
  fp.system.t = 1793944000;
  app::App a(fp.p());
  a.begin();
  a.onGesture(app::Gesture::SwipeLeft);
  TEST_ASSERT_EQUAL_STRING("weather", a.currentApp().c_str());
  app::ViewModel vm = a.viewModel();
  TEST_ASSERT_TRUE(vm.weather.status == app::DataStatus::Loading);
  TEST_ASSERT_EQUAL_STRING("Williamsburg", vm.weather.place.c_str());
  TEST_ASSERT_TRUE(a.fetchWorkerStep());  // the app on screen goes first
  TEST_ASSERT_EQUAL(1, fp.http.callsTo("open-meteo"));
  TEST_ASSERT_TRUE(fp.http.urls[0].find("latitude=40.7069") != std::string::npos);
  vm = a.viewModel();
  TEST_ASSERT_TRUE(vm.weather.status == app::DataStatus::Fresh);
  TEST_ASSERT_EQUAL(80, vm.weather.fc.now.code);
  TEST_ASSERT_TRUE(vm.weather.view == app::WeatherView::Current);
  a.onGesture(app::Gesture::Tap);
  TEST_ASSERT_TRUE(a.viewModel().weather.view == app::WeatherView::Hourly);
  a.onGesture(app::Gesture::Tap);
  TEST_ASSERT_TRUE(a.viewModel().weather.view == app::WeatherView::Daily);
  a.onGesture(app::Gesture::Tap);
  TEST_ASSERT_TRUE(a.viewModel().weather.view == app::WeatherView::Current);
  // Not again until the refresh interval.
  while (a.fetchWorkerStep()) {
  }
  int before = fp.http.callsTo("open-meteo");
  fp.system.t += app::App::kWeatherVisibleIntervalS - 1;
  while (a.fetchWorkerStep()) {
  }
  TEST_ASSERT_EQUAL(before, fp.http.callsTo("open-meteo"));
  fp.system.t += 2;
  while (a.fetchWorkerStep()) {
  }
  TEST_ASSERT_EQUAL(before + 1, fp.http.callsTo("open-meteo"));

  // New location / units: refetched with the new URL; old data dropped meanwhile.
  app::Settings s = a.settings();
  s.weather = {"Tokyo", 35.6895, 139.6917, false};
  std::string err;
  TEST_ASSERT_TRUE(a.applySettings(s, err));
  TEST_ASSERT_TRUE(a.viewModel().weather.status == app::DataStatus::Loading);
  TEST_ASSERT_TRUE(a.fetchWorkerStep());
  TEST_ASSERT_TRUE(fp.http.urls.back().find("latitude=35.6895") != std::string::npos);
  TEST_ASSERT_TRUE(fp.http.urls.back().find("celsius") != std::string::npos);
  TEST_ASSERT_EQUAL_STRING("Tokyo", a.viewModel().weather.place.c_str());

  // Failure: Unreachable until the first success, retried after 30 s.
  fp.http.responses.clear();
  s.weather.lat = 1;
  TEST_ASSERT_TRUE(a.applySettings(s, err));
  TEST_ASSERT_TRUE(a.fetchWorkerStep());
  TEST_ASSERT_TRUE(a.viewModel().weather.status == app::DataStatus::Unreachable);
  int n = fp.http.callsTo("open-meteo");
  fp.system.t += app::App::kWeatherFirstRetryS;
  while (a.fetchWorkerStep()) {
  }
  TEST_ASSERT_EQUAL(n + 1, fp.http.callsTo("open-meteo"));

  // Settings: round trip + range check.
  app::Settings back;
  TEST_ASSERT_TRUE(app::fromJson(app::toJson(s), back, err));
  TEST_ASSERT_FALSE(back.weather.fahrenheit);
  TEST_ASSERT_EQUAL_STRING("Tokyo", back.weather.place.c_str());
  TEST_ASSERT_FALSE(app::fromJson("{\"weather\":{\"lat\":123},\"favorites\":[{\"station\":\"M14\"}]}", back, err));

  // Place search goes through the Puck (the phone is on its hotspot, no internet).
  platform::HttpResult geo;
  geo.status = 200;
  std::string g = "{\"results\":[{\"name\":\"Brooklyn\",\"latitude\":40.65,\"longitude\":-73.95,\"admin1\":\"New York\"}]}";
  geo.body.assign(g.begin(), g.end());
  fp.http.responses["geocoding-api.open-meteo.com"] = geo;
  web::Response res = web::handle(a, {"POST", "/api/geocode", "{\"q\":\"Brooklyn\"}"});
  TEST_ASSERT_EQUAL(200, res.status);
  TEST_ASSERT_TRUE(res.body.find("\"region\":\"New York\"") != std::string::npos);
  TEST_ASSERT_TRUE(fp.http.urls.back().find("name=Brooklyn") != std::string::npos);
  TEST_ASSERT_EQUAL(400, web::handle(a, {"POST", "/api/geocode", "{\"q\":\"x\"}"}).status);
}

void test_app_first_boot_then_connect() {
  FakePlatform fp;
  app::App a(fp.p());
  a.begin();
  TEST_ASSERT_TRUE(a.screen() == app::Screen::FirstBoot);
  TEST_ASSERT_TRUE(fp.wifi.h.active);
  TEST_ASSERT_EQUAL_STRING("Amaan's Puck Setup", fp.wifi.h.ssid.c_str());
  TEST_ASSERT_TRUE(fp.wifi.h.password.empty());
  // Setup page served at /
  web::Response r = web::handle(a, {"GET", "/", ""});
  TEST_ASSERT_EQUAL_STRING("<html>setup</html>", r.body.c_str());
  // Captive-portal probe redirects
  TEST_ASSERT_EQUAL(302, web::handle(a, {"GET", "/hotspot-detect.html", ""}).status);
  // Submitting Wi-Fi from the setup page
  TEST_ASSERT_EQUAL(200, web::handle(a, {"POST", "/api/wifi/connect", "{\"ssid\":\"Home\",\"password\":\"hunter22\"}"}).status);
  TEST_ASSERT_TRUE(a.screen() == app::Screen::WifiResult);
  TEST_ASSERT_TRUE(web::handle(a, {"GET", "/api/wifi/join", ""}).body.find("\"connecting\"") != std::string::npos);
  connect(fp);
  fp.wifi.cr = platform::ConnectResult::Ok;
  a.loop();
  // The setup hotspot stays up a moment so the phone page can see "connected".
  TEST_ASSERT_TRUE(fp.wifi.h.active);
  TEST_ASSERT_TRUE(web::handle(a, {"GET", "/api/wifi/join", ""}).body.find("\"connected\"") != std::string::npos);
  fp.system.ms += 6000;
  a.loop();
  TEST_ASSERT_FALSE(fp.wifi.h.active);  // setup hotspot off
  a.loop();
  TEST_ASSERT_TRUE(a.screen() == app::Screen::Main);
  TEST_ASSERT_EQUAL_STRING("<html>settings</html>", web::handle(a, {"GET", "/", ""}).body.c_str());
}

// A failed join during setup: the clock isn't set yet (no internet), so the result
// screen must time out on uptime, and the phone can try again.
void test_app_setup_join_fails_then_retry() {
  FakePlatform fp;
  fp.system.t = 0;
  app::App a(fp.p());
  a.begin();
  TEST_ASSERT_EQUAL(200, web::handle(a, {"POST", "/api/wifi/connect", "{\"ssid\":\"Wrong\",\"password\":\"hunter22\"}"}).status);
  fp.wifi.cr = platform::ConnectResult::Failed;
  a.loop();
  TEST_ASSERT_TRUE(a.screen() == app::Screen::WifiResult);
  std::string j = web::handle(a, {"GET", "/api/wifi/join", ""}).body;
  TEST_ASSERT_TRUE(j.find("\"failed\"") != std::string::npos);
  TEST_ASSERT_TRUE(j.find("\"Wrong\"") != std::string::npos);
  fp.system.ms += 7000;
  a.loop();
  TEST_ASSERT_TRUE(a.screen() == app::Screen::FirstBoot);
  TEST_ASSERT_TRUE(fp.wifi.h.active);
  // Still reported as failed after the screen moved on.
  TEST_ASSERT_TRUE(web::handle(a, {"GET", "/api/wifi/join", ""}).body.find("\"failed\"") != std::string::npos);
  // Retry from the phone.
  TEST_ASSERT_EQUAL(200, web::handle(a, {"POST", "/api/wifi/connect", "{\"ssid\":\"Home\",\"password\":\"hunter22\"}"}).status);
  TEST_ASSERT_TRUE(a.screen() == app::Screen::WifiResult);
  TEST_ASSERT_TRUE(web::handle(a, {"GET", "/api/wifi/join", ""}).body.find("\"connecting\"") != std::string::npos);
}

void test_app_gestures_and_persistence() {
  FakePlatform fp;
  connect(fp);
  {
    app::App a(fp.p());
    a.begin();
    {
      app::Settings s0 = a.settings();
      s0.favorites.push_back({"M14", "", 'S', 0, "board"});
      std::string err0;
      TEST_ASSERT_TRUE(a.applySettings(s0, err0));
    }
    TEST_ASSERT_TRUE(a.screen() == app::Screen::Main);
    TEST_ASSERT_EQUAL_STRING("subway", a.currentApp().c_str());
    TEST_ASSERT_EQUAL(0, a.currentFavorite());
    // Each favorite shows its own view; tap moves to the next favorite.
    TEST_ASSERT_TRUE(a.currentView() == app::View::BigBullet);
    a.onGesture(app::Gesture::Tap);
    TEST_ASSERT_EQUAL(1, a.currentFavorite());
    TEST_ASSERT_TRUE(a.currentView() == app::View::CountdownRing);
    TEST_ASSERT_EQUAL(0, a.lastNav());
    a.onGesture(app::Gesture::Tap);
    TEST_ASSERT_TRUE(a.currentView() == app::View::DepartureBoard);
    a.onGesture(app::Gesture::Tap);  // wraps
    TEST_ASSERT_EQUAL(0, a.currentFavorite());
    // Swipe moves between apps: Subway -> Weather -> Flighty -> (wrap) Subway.
    a.onGesture(app::Gesture::SwipeLeft);
    TEST_ASSERT_EQUAL_STRING("weather", a.currentApp().c_str());
    TEST_ASSERT_EQUAL(1, a.lastNav());
    a.onGesture(app::Gesture::SwipeLeft);
    TEST_ASSERT_EQUAL_STRING("flighty", a.currentApp().c_str());
    a.onGesture(app::Gesture::SwipeLeft);  // wraps
    TEST_ASSERT_EQUAL_STRING("subway", a.currentApp().c_str());
    a.onGesture(app::Gesture::SwipeRight);
    TEST_ASSERT_EQUAL_STRING("flighty", a.currentApp().c_str());
    TEST_ASSERT_EQUAL(-1, a.lastNav());
    a.onGesture(app::Gesture::LongPress);
    TEST_ASSERT_TRUE(a.screen() == app::Screen::Menu);
    a.onGesture(app::Gesture::SwipeLeft);  // ignored while in the menu
    TEST_ASSERT_EQUAL_STRING("flighty", a.currentApp().c_str());
    a.closeMenu();
    // The default (starred) favorite is what Subway opens to after a reboot.
    app::Settings s = a.settings();
    s.startup = 2;
    s.apps = {{app::kAppSubway, true}, {app::kAppFlighty, true}};
    std::string err;
    TEST_ASSERT_TRUE(a.applySettings(s, err));
  }
  app::App b(fp.p());  // "reboot"
  b.begin();
  TEST_ASSERT_EQUAL_STRING("subway", b.currentApp().c_str());  // first app in the user's order
  TEST_ASSERT_EQUAL(2, b.currentFavorite());
  TEST_ASSERT_TRUE(b.currentView() == app::View::DepartureBoard);
  // Turning off the current app moves to the next enabled one.
  app::Settings s = b.settings();
  s.apps[0].enabled = false;
  for (auto& ap : s.apps)
    if (ap.id == app::kAppWeather) ap.enabled = false;
  std::string err;
  TEST_ASSERT_TRUE(b.applySettings(s, err));
  TEST_ASSERT_EQUAL_STRING("flighty", b.currentApp().c_str());
  b.onGesture(app::Gesture::SwipeLeft);  // only one app: nothing to swipe to
  TEST_ASSERT_EQUAL_STRING("flighty", b.currentApp().c_str());
}

void test_app_fetch_and_viewmodel() {
  FakePlatform fp;
  connect(fp);
  int64_t t = fp.system.t;
  platform::HttpResult bdfm, jz;
  bdfm.status = jz.status = 200;
  bdfm.body = encodeFeed(t, {{"M", {{"M14S", t + 4 * 60 + 5, 0}, {"M14N", t + 9 * 60, 0}, {"L08N", t + 60, 0}}},
                             {"M", {{"M14S", t + 12 * 60, 0}}}});
  jz.body = encodeFeed(t, {{"J", {{"M14S", t + 2 * 60, 0}}}});
  fp.http.responses["gtfs-bdfm"] = bdfm;
  fp.http.responses["gtfs-jz"] = jz;
  app::App a(fp.p());
  a.begin();
  {
    app::Settings s0 = a.settings();
    s0.favorites = {{"M14", "", 0, 0, "board"}, {"M14", "M", 'S', 0, "big"}};
    std::string err0;
    TEST_ASSERT_TRUE(a.applySettings(s0, err0));
  }
  app::ViewModel vm = a.viewModel();
  TEST_ASSERT_TRUE(vm.status == app::DataStatus::Loading);
  while (a.fetchWorkerStep()) {
  }
  TEST_ASSERT_EQUAL(2, fp.http.callsTo("mtagtfsfeeds"));
  vm = a.viewModel();
  TEST_ASSERT_TRUE(vm.status == app::DataStatus::Fresh);
  TEST_ASSERT_EQUAL_STRING("Hewes St", vm.stationName.c_str());
  TEST_ASSERT_EQUAL(4, vm.rows.size());
  TEST_ASSERT_EQUAL_STRING("J", vm.rows[0].route.c_str());
  TEST_ASSERT_EQUAL(2, vm.rows[0].minutes);
  TEST_ASSERT_EQUAL(3, vm.south.size());
  TEST_ASSERT_EQUAL(1, vm.north.size());
  TEST_ASSERT_EQUAL_STRING("Manhattan", vm.southLabel.c_str());

  // Favorite 2: M, Manhattan, walk 5 -> hides the M in 4 min
  app::Settings s = a.settings();
  s.favorites[1].walkMin = 5;
  std::string err;
  TEST_ASSERT_TRUE(a.applySettings(s, err));
  a.onGesture(app::Gesture::Tap);
  vm = a.viewModel();
  TEST_ASSERT_EQUAL(1, vm.rows.size());
  TEST_ASSERT_EQUAL(12, vm.rows[0].minutes);

  // Feed goes down: cached data stays, marked stale after 90 s.
  fp.http.responses.clear();
  fp.system.t += 200;
  while (a.fetchWorkerStep()) {
  }
  vm = a.viewModel();
  TEST_ASSERT_TRUE(vm.status == app::DataStatus::Stale);
  TEST_ASSERT_EQUAL_INT64(200, vm.ageS);
  TEST_ASSERT_EQUAL(1, vm.rows.size());

  // Wi-Fi drops: no fetches, flag for the UI.
  fp.wifi.i.state = platform::WifiState::Disconnected;
  a.loop();
  fp.system.t += 100;
  TEST_ASSERT_FALSE(a.fetchWorkerStep());
  TEST_ASSERT_TRUE(a.viewModel().wifiDown);
}

void test_app_phone_session_and_api() {
  FakePlatform fp;
  connect(fp);
  app::App a(fp.p());
  a.begin();
  fp.wifi.i.ip = "192.168.1.50";
  // Untouched by Customize, the home network only gets the Flighty how-to.
  web::Request home{"GET", "/", ""};
  home.trusted = false;
  TEST_ASSERT_EQUAL(403, web::handle(a, home).status);
  a.openMenu();
  a.startPhoneSession();
  TEST_ASSERT_TRUE(a.screen() == app::Screen::PhoneSettings);
  // On Wi-Fi, Customize opens over the home network: no hotspot, a keyed QR link.
  TEST_ASSERT_FALSE(fp.wifi.h.active);
  TEST_ASSERT_FALSE(a.sessionUsesHotspot());
  std::string link = a.sessionHomeUrl();
  TEST_ASSERT_EQUAL(0, link.rfind("http://192.168.1.50/?k=", 0));
  std::string key = link.substr(link.find("k=") + 2);
  TEST_ASSERT_EQUAL(16, key.size());
  // Without the key: locked. Wrong key: locked.
  TEST_ASSERT_EQUAL(403, web::handle(a, home).status);
  web::Request api{"GET", "/api/settings", ""};
  api.trusted = false;
  TEST_ASSERT_EQUAL(403, web::handle(a, api).status);
  home.key = "nope";
  TEST_ASSERT_EQUAL(403, web::handle(a, home).status);
  // The QR link trades the key for a cookie and redirects to a clean URL.
  home.key = key;
  web::Response swap = web::handle(a, home);
  TEST_ASSERT_EQUAL(302, swap.status);
  bool cookieSet = false;
  for (auto& h : swap.headers)
    if (h.first == "Set-Cookie" && h.second.find("puck_key=" + key + ";") == 0) cookieSet = true;
  TEST_ASSERT_TRUE(cookieSet);
  api.cookie = "other=1; puck_key=" + key;
  TEST_ASSERT_EQUAL(200, web::handle(a, api).status);
  api.cookie = "puck_key=wrong";
  TEST_ASSERT_EQUAL(403, web::handle(a, api).status);
  api.cookie = "puck_key=" + key;
  // The link didn't open (network blocks it): tap the code -> session hotspot.
  a.useSessionHotspot();
  TEST_ASSERT_TRUE(fp.wifi.h.active);
  TEST_ASSERT_TRUE(a.sessionHomeUrl().empty());
  TEST_ASSERT_EQUAL_STRING("Amaan's Puck EEF1", fp.wifi.h.ssid.c_str());
  TEST_ASSERT_EQUAL(10, fp.wifi.h.password.size());

  web::Response r = web::handle(a, {"GET", "/api/settings", ""});
  TEST_ASSERT_EQUAL(200, r.status);
  TEST_ASSERT_TRUE(r.body.find("\"M14\"") != std::string::npos);
  TEST_ASSERT_EQUAL(400, web::handle(a, {"POST", "/api/settings", "{\"favorites\":[]}"}).status);
  TEST_ASSERT_EQUAL(400, web::handle(a, {"POST", "/api/settings", "garbage"}).status);
  r = web::handle(a, {"POST", "/api/settings",
                      "{\"favorites\":[{\"station\":\"M14\",\"route\":\"J\",\"dir\":\"N\"}],\"display\":{\"brightness\":40}}"});
  TEST_ASSERT_EQUAL(200, r.status);
  TEST_ASSERT_EQUAL(1, a.settings().favorites.size());
  TEST_ASSERT_EQUAL(0, a.currentFavorite());
  TEST_ASSERT_TRUE(a.currentView() == app::View::BigBullet);
  TEST_ASSERT_EQUAL(404, web::handle(a, {"GET", "/api/nope", ""}).status);
  TEST_ASSERT_EQUAL(200, web::handle(a, {"GET", "/api/status", ""}).status);
  TEST_ASSERT_EQUAL(400, web::handle(a, {"POST", "/api/wifi/connect", "{\"ssid\":\"x\",\"password\":\"short\"}"}).status);

  // Idle timeout ends the session.
  fp.system.t += app::App::kPhoneSessionIdleS + 1;
  a.loop();
  TEST_ASSERT_FALSE(fp.wifi.h.active);
  TEST_ASSERT_TRUE(a.screen() == app::Screen::Main);

  // The old key died with the session.
  TEST_ASSERT_EQUAL(403, web::handle(a, api).status);

  // Done over the home network: ends at once, key stops working.
  a.openMenu();
  a.startPhoneSession();
  link = a.sessionHomeUrl();
  api.cookie = "puck_key=" + link.substr(link.find("k=") + 2);
  TEST_ASSERT_EQUAL(200, web::handle(a, api).status);
  web::Request done{"POST", "/api/session/done", ""};
  done.trusted = false;
  done.cookie = api.cookie;
  web::Response dr = web::handle(a, done);
  TEST_ASSERT_TRUE(dr.body.find("\"hotspot\":false") != std::string::npos);
  TEST_ASSERT_FALSE(a.inPhoneSession());
  TEST_ASSERT_TRUE(a.screen() == app::Screen::Main);
  TEST_ASSERT_EQUAL(403, web::handle(a, api).status);

  // Done on the hotspot
  a.openMenu();
  a.startPhoneSession();
  a.useSessionHotspot();
  TEST_ASSERT_EQUAL(302, web::handle(a, {"GET", "/hotspot-detect.html", ""}).status);
  TEST_ASSERT_EQUAL(200, web::handle(a, {"POST", "/api/session/done", ""}).status);
  TEST_ASSERT_TRUE(a.screen() == app::Screen::Main);
  // The hotspot lingers so the reply arrives and the iPhone's probe sees "online".
  TEST_ASSERT_TRUE(fp.wifi.h.active);
  web::Response probe = web::handle(a, {"GET", "/hotspot-detect.html", ""});
  TEST_ASSERT_EQUAL(200, probe.status);
  TEST_ASSERT_TRUE(probe.body.find("<BODY>Success</BODY>") != std::string::npos);
  TEST_ASSERT_EQUAL(204, web::handle(a, {"GET", "/generate_204", ""}).status);
  fp.system.ms += 4500;
  a.loop();
  TEST_ASSERT_FALSE(fp.wifi.h.active);
  TEST_ASSERT_FALSE(a.inPhoneSession());
  TEST_ASSERT_EQUAL(302, web::handle(a, {"GET", "/hotspot-detect.html", ""}).status);
}

// The Logostream key: a build with one saves it on the Puck; a build without one (the
// public repo) uses the saved key. Factory reset keeps it; the Customize page can set it.
void test_app_tail_key_kept_on_device() {
  std::string built = LOGOSTREAM_API_KEY;
  FakePlatform fp;
  connect(fp);
  fp.storage.kv["logo_key"] = "SAVED-1";
  {
    app::App a(fp.p());
    a.begin();
    TEST_ASSERT_TRUE(a.hasTailKey());
    TEST_ASSERT_EQUAL_STRING(built.empty() ? "SAVED-1" : built.c_str(), fp.storage.kv["logo_key"].c_str());
    a.factoryReset();
    TEST_ASSERT_TRUE(fp.storage.kv.count("logo_key") == 1);  // survives the wipe
    TEST_ASSERT_TRUE(fp.storage.kv.count("settings") == 0);
  }
  FakePlatform empty;
  connect(empty);
  app::App b(empty.p());
  b.begin();
  TEST_ASSERT_EQUAL(!built.empty(), b.hasTailKey());
  b.openMenu();
  b.startPhoneSession();
  TEST_ASSERT_EQUAL(400, web::handle(b, {"POST", "/api/tail-key", "{\"key\":\"bad key!\"}"}).status);
  TEST_ASSERT_EQUAL(200, web::handle(b, {"POST", "/api/tail-key", "{\"key\":\"NEW-2\"}"}).status);
  TEST_ASSERT_TRUE(b.hasTailKey());
  TEST_ASSERT_EQUAL_STRING("NEW-2", empty.storage.kv["logo_key"].c_str());
  TEST_ASSERT_TRUE(web::handle(b, {"GET", "/api/status", ""}).body.find("\"tailKey\":true") != std::string::npos);
}

void test_app_reset_wifi_and_restart() {
  FakePlatform fp;
  connect(fp);
  app::App a(fp.p());
  a.begin();
  a.resetWifi();
  TEST_ASSERT_TRUE(a.screen() == app::Screen::Message);
  a.loop();  // Wi-Fi is now unconfigured: no setup hotspot or screen change before the reboot
  TEST_ASSERT_TRUE(a.screen() == app::Screen::Message);
  TEST_ASSERT_FALSE(a.hotspot().active);
  TEST_ASSERT_EQUAL(0, fp.system.restarts);
  fp.system.ms += 2000;  // the reboot is timed by uptime, so it fires even with no clock (t = 0)
  fp.system.t = 0;
  a.loop();
  TEST_ASSERT_EQUAL(1, fp.system.restarts);
  app::App b(fp.p());
  b.begin();
  TEST_ASSERT_TRUE(b.screen() == app::Screen::FirstBoot);
}

void test_app_night_off_wake() {
  FakePlatform fp;
  connect(fp);
  app::App a(fp.p());
  a.begin();
  app::Settings s = a.settings();
  s.night.enabled = true;
  s.night.startMin = 0;
  s.night.endMin = 24 * 60 - 1;
  s.night.off = true;
  std::string err;
  TEST_ASSERT_TRUE(a.applySettings(s, err));
  a.loop();
  TEST_ASSERT_EQUAL(0, fp.system.brightness);
  // First tap wakes the screen and does not change the view.
  app::View v = a.currentView();
  a.onAnyTouch();
  a.onGesture(app::Gesture::Tap);
  TEST_ASSERT_TRUE(a.currentView() == v);
  a.loop();
  TEST_ASSERT_TRUE(fp.system.brightness > 0);
  a.onAnyTouch();
  a.onGesture(app::Gesture::Tap);
  TEST_ASSERT_TRUE(a.currentView() != v);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_stations_hewes);
  RUN_TEST(test_stations_routes);
  RUN_TEST(test_decode_synthetic);
  RUN_TEST(test_decode_filter_and_errors);
  RUN_TEST(test_decode_recorded_feed);
  RUN_TEST(test_filter_station_only);
  RUN_TEST(test_filter_line_direction_walk);
  RUN_TEST(test_minutes_until);
  RUN_TEST(test_views_per_favorite_type);
  RUN_TEST(test_view_cycle_and_default);
  RUN_TEST(test_favorite_validity);
  RUN_TEST(test_settings_roundtrip);
  RUN_TEST(test_settings_rejects_bad_input);
  RUN_TEST(test_settings_apps_migration_and_validation);
  RUN_TEST(test_old_default_favorites_migrate);
  RUN_TEST(test_night_window);
  RUN_TEST(test_scheduler_intervals);
  RUN_TEST(test_first_load_retries_fast);
  RUN_TEST(test_cache_status);
  RUN_TEST(test_gestures);
  RUN_TEST(test_ics_parse_flighty_export);
  RUN_TEST(test_ics_parse_edge_cases);
  RUN_TEST(test_flights_upcoming_and_status);
  RUN_TEST(test_app_flighty_page);
  RUN_TEST(test_auto_rotate);
  RUN_TEST(test_weather_parse_and_labels);
  RUN_TEST(test_app_weather_page);
  RUN_TEST(test_app_first_boot_then_connect);
  RUN_TEST(test_app_setup_join_fails_then_retry);
  RUN_TEST(test_app_gestures_and_persistence);
  RUN_TEST(test_app_fetch_and_viewmodel);
  RUN_TEST(test_app_phone_session_and_api);
  RUN_TEST(test_app_tail_key_kept_on_device);
  RUN_TEST(test_app_reset_wifi_and_restart);
  RUN_TEST(test_app_night_off_wake);
  return UNITY_END();
}
