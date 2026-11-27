#pragma once
// Application state machine. No LVGL in here: the UI reads view models from App
// and calls App on user input; the web API calls App to read/change settings.
//
// Apps are full-screen pages (Subway, Flighty): swipe = next/previous app,
// tap = next item inside the app (next favorite / next flight).
//
// Threading: UI/main loop, fetch worker and web server run on different threads.
// Every public method locks the internal recursive mutex; the main loop also holds
// mutex() around App::loop() + LVGL rendering so a frame sees consistent state.
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "app/favorites.h"
#include "app/feed_cache.h"
#include "app/gesture.h"
#include "app/settings.h"
#include "flights/flights.h"
#include "platform/platform.h"
#include "weather/weather.h"

namespace app {

enum class Screen {
  FirstBoot,      // "Happy Birthday Amaan" + join the setup hotspot
  Main,           // the current app's page
  Menu,           // on-device menu (long press)
  PhoneSettings,  // "Customize": hotspot session with Wi-Fi QR + URL
  WifiResult,     // connecting to a new network / result
  Message,        // transient full-screen message ("Restarting…")
};

struct Row {
  std::string route;
  char dir;
  int64_t time;
  int minutes;
};

// Flighty page.
struct FlightPage {
  bool configured = false;      // a calendar link is set
  DataStatus status = DataStatus::Loading;
  int64_t ageS = 0;
  int index = 0, count = 0;     // position among upcoming flights
  bool showFriends = true;
  flights::Flight flight;       // valid when count > 0
  std::string tail;             // airline code of the flight's tail image ("UA")
  bool tailReady = false;       // App::tailPng() has it
  std::string helpUrl;          // how-to page for adding the calendar (QR), empty if unreachable
};

// Weather page: three views, tap cycles them.
enum class WeatherView { Current, Hourly, Daily };
struct WeatherPage {
  DataStatus status = DataStatus::Loading;
  int64_t ageS = 0;
  WeatherView view = WeatherView::Current;
  std::string place;
  bool fahrenheit = true;
  weather::Forecast fc;  // valid unless status is Loading / Unreachable
};

struct ViewModel {
  std::string app;                // kAppSubway / kAppFlighty
  int appIndex = 0, appCount = 0; // page dots
  bool wifiDown = false;
  std::string clock;              // "3:04" / "15:04"
  std::string ampm;               // "PM" (12h only)
  bool clock24 = false;

  // Subway
  View view = View::BigBullet;
  int favIndex = 0;
  int favCount = 0;
  Favorite fav;
  std::string stationName;
  std::string northLabel, southLabel;
  std::vector<Row> rows;          // all matching trains, soonest first
  std::vector<Row> north, south;  // split by direction
  DataStatus status = DataStatus::Loading;
  int64_t ageS = 0;               // data age (Stale)

  // Flighty
  FlightPage flights;

  // Weather
  WeatherPage weather;
};

struct FetchJob {
  enum class Kind { Feed, Calendar, Tail, Weather } kind = Kind::Feed;
  int feed = -1;                   // GTFS feed index
  std::string tail;                // airline code (Kind::Tail)
  std::string url;
  std::set<std::string> stations;  // only keep arrivals at these stations
};

class App {
 public:
  static constexpr int kPhoneSessionIdleS = 10 * 60;
  static constexpr int kWakeOnTouchS = 30;  // night "off" mode: tap wakes screen
  // Calendar refresh: flights change rarely.
  static constexpr int64_t kCalendarIntervalS = 15 * 60;
  static constexpr int64_t kCalendarVisibleIntervalS = 5 * 60;
  static constexpr int64_t kCalendarFirstRetryS = 30;  // never loaded yet
  static constexpr int64_t kCalendarRetryS = 5 * 60;   // loaded before, refresh failed
  static constexpr int64_t kCalendarStaleS = 2 * 3600;
  static constexpr int64_t kWeatherVisibleIntervalS = 10 * 60;
  static constexpr int64_t kWeatherIntervalS = 20 * 60;
  static constexpr int64_t kWeatherFirstRetryS = 30;
  static constexpr int64_t kWeatherRetryS = 5 * 60;
  static constexpr int64_t kWeatherStaleS = 90 * 60;
  static constexpr uint64_t kRotatePauseMs = 30000;  // after a touch, at least this long before rotating
  static constexpr int64_t kTailRetryS = 120;   // per failed tail, times the failure count (max 1 h)
  static constexpr size_t kTailPrefetch = 12;   // tails fetched for the next N flights

  explicit App(const platform::Platform& p);

  std::recursive_mutex& mutex() { return mu_; }
  const platform::Platform& platform() const { return p_; }

  void begin();
  void loop();  // main thread, every frame

  // ---- fetch worker (call repeatedly from a background thread) ----
  // Returns true if it did a fetch.
  bool fetchWorkerStep();
  // Simulator --mock: shift recorded feed times so they look live.
  void setMockFeeds(bool on) { mockFeeds_ = on; }

  // ---- state for the UI ----
  Screen screen();
  uint32_t revision();  // bumps when the UI must rebuild the screen
  int lastNav();        // -1 / +1: direction of the last app swipe (for animation)
  ViewModel viewModel();
  std::string message();
  // Airline tail image (PNG bytes, from Logostream) once downloaded.
  bool tailPng(const std::string& airline, std::vector<uint8_t>& out);
  int brightness();     // current effective backlight %
  std::string wifiResultText(bool* done, bool* ok);
  // Last Wi-Fi join attempt: {"state":"none|connecting|connected|failed","ssid":...}
  std::string joinStatusJson();
  platform::HotspotInfo hotspot();
  platform::WifiInfo wifi();

  // ---- input ----
  void onGesture(Gesture g);  // main view gestures
  void onAnyTouch();          // wakes a night-off screen

  // ---- on-device menu ----
  void openMenu();
  void closeMenu();
  // Customize: by default the phone opens the settings page over the home Wi-Fi with a
  // per-session key in the QR link; the session hotspot is the fallback for networks
  // that block phone-to-device traffic (or when the Puck isn't on Wi-Fi).
  void startPhoneSession();
  void useSessionHotspot();          // switch the running session to the hotspot
  std::string sessionHomeUrl();      // QR link while in home-network mode, else ""
  bool sessionUsesHotspot();
  bool checkSessionKey(const std::string& key);  // home-network requests
  void endPhoneSession();
  // Done on the phone page: the hotspot stays up a few seconds so the reply reaches
  // the phone and its captive-portal probe can succeed (iOS then closes the sheet).
  void finishPhoneSessionSoon();
  bool sessionClosing();
  void setBrightness(int pct);
  void resetWifi();  // forget network -> first-boot setup
  void restart();

  // ---- settings / web API ----
  Settings settings();
  bool applySettings(const Settings& s, std::string& error);
  void touchSession();  // web activity keeps the phone session alive
  void changeWifi(const std::string& ssid, const std::string& password);
  void factoryReset();
  // Logostream key for airline tails: built in (api_keys.local.h) or saved on the Puck.
  void setTailKey(const std::string& key);
  bool hasTailKey();
  std::string statusJson();
  bool inPhoneSession();

  // Exposed for tests.
  const FeedCache& cache() const { return cache_; }
  int currentFavorite() const { return cur_; }
  View currentView() const;
  std::string currentApp() const { return curApp_; }
  int currentFlight() const { return flightIdx_; }
  int currentWeatherView() const { return weatherView_; }
  void rotateNowForTest() { rotateStep(now()); }

 private:
  struct CalendarState {
    std::string url;                       // settings URL the flights came from
    std::vector<flights::Flight> flights;  // parsed, recent + future
    int64_t lastSuccess = 0, lastAttempt = 0;
    int failures = 0;
    std::string error;
    bool inFlight = false;
  };

  struct WeatherState {
    std::string url;  // request the forecast came from (location + units)
    weather::Forecast fc;
    int64_t lastSuccess = 0, lastAttempt = 0;
    int failures = 0;
    std::string error;
    bool inFlight = false;
  };

  struct TailState {
    std::vector<uint8_t> png;
    int64_t lastAttempt = 0;
    int failures = 0;
    bool inFlight = false;
  };

  void setScreen(Screen s);
  void startSessionHotspot();
  void bump() { rev_++; }
  std::string nextTailToFetch(int64_t now) const;
  bool weatherDue(int64_t now) const;
  std::string weatherUrl() const;
  int screensIn(const std::string& app, int64_t now) const;     // items the app can show
  int rotateLimit(const AppEntry& a, int64_t now) const;        // screens it gets in auto rotate
  void rotateStep(int64_t now);
  void pauseRotation();
  void loadSettings();
  void updateWanted();
  void handleWifi(int64_t now);
  std::vector<int> feedsForFav(const Favorite& f) const;
  std::vector<std::string> enabledApps() const;
  bool appEnabled(const std::string& id) const;
  bool calendarDue(int64_t now) const;
  std::vector<flights::Flight> upcomingFlights(int64_t now) const;
  void resetCalendar();
  int64_t now();
  int minuteOfDay();

  platform::Platform p_;
  std::recursive_mutex mu_;
  Settings settings_;
  FeedCache cache_;
  CalendarState cal_;
  std::map<std::string, TailState> tails_;  // by airline code
  std::string tailKey_;                     // Logostream key in use ("" = no tails fetched)
  WeatherState wx_;
  int weatherView_ = 0;  // WeatherView
  Screen screen_ = Screen::Main;
  Screen beforeWifiResult_ = Screen::Main;
  std::string curApp_ = kAppSubway;
  int cur_ = 0;        // Subway favorite
  int flightIdx_ = 0;  // Flighty: position among upcoming flights
  uint32_t rev_ = 1;
  int lastNav_ = 0;
  std::string message_;
  uint64_t restartAtMs_ = 0;  // uptime ms; 0 = no restart pending (not epoch: the clock may be unset)

  // Wi-Fi
  platform::WifiState lastWifi_ = platform::WifiState::NotConfigured;
  bool setupHotspot_ = false;
  std::string pendingSsid_;
  uint64_t wifiResultUntilMs_ = 0;  // uptime: the clock isn't set before the first Wi-Fi join
  uint64_t setupStopAtMs_ = 0;      // joined from setup: hotspot stays up briefly so the phone sees it
  // Last join attempt, for the phone page to poll (outlives the WifiResult screen).
  std::string joinSsid_;
  int joinState_ = 0;  // 0 none, 1 connecting, 2 connected, 3 failed
  bool wifiResultDone_ = false, wifiResultOk_ = false;

  // Customize session
  bool session_ = false;
  int64_t sessionLastActivity_ = 0;
  uint64_t sessionEndAtMs_ = 0;  // finishPhoneSessionSoon(): uptime to drop the hotspot
  std::string sessionKey_;       // in the home-network QR link; dies with the session
  bool sessionHotspot_ = false;  // this session runs the hotspot

  // Brightness / night
  int appliedBrightness_ = -1;
  int64_t wakeUntil_ = 0;
  bool swallowGesture_ = false;

  uint64_t rotateDueMs_ = 0;  // uptime when auto rotate next advances (0 = not scheduled)

  bool mockFeeds_ = false;
  std::vector<int64_t> mockDelta_;
};

// Device's own UTC offset (seconds) at `epoch`, from the C library's TZ.
int localUtcOffset(int64_t epoch);

}  // namespace app
