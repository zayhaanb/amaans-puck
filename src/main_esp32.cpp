// Firmware entry point (DFRobot DFR1221 / ESP32-S3).
#include <Arduino.h>
#include <LittleFS.h>
#include <esp_task_wdt.h>
#include <lvgl.h>

#include "app/app.h"
#include "platform/esp32/esp32_platform.h"
#include "stations/stations.h"
#include "ui/ui.h"
#include "version.h"

static esp32::NvsStorage storage;
static esp32::EspHttp http;
static esp32::EspWifi wifi(&storage);
static esp32::EspSystem sys;
static esp32::LittleFsFiles files;
static esp32::EspWebServer web;
static app::App* gApp = nullptr;
static ui::Ui* gUi = nullptr;

static const int kWatchdogS = 30;
static const uint32_t kFetchStallMs = 120000;
static volatile uint32_t gFetchBusySince = 0;  // millis() when the current fetch started, 0 = idle

// Fetches feeds off the UI task (TLS + decode take a while). Not on the hardware
// watchdog: one HTTPS request can legitimately take ~30 s on a slow network.
// loop() reboots instead if a single fetch is stuck for kFetchStallMs.
static void fetchTask(void*) {
  for (;;) {
    gFetchBusySince = millis() | 1;
    bool did = gApp->fetchWorkerStep();
    gFetchBusySince = 0;
    if (!did) vTaskDelay(pdMS_TO_TICKS(250));
  }
}

static void checkFetchStall() {
  uint32_t since = gFetchBusySince;
  // Signed difference: the fetch task (other core) may stamp `since` a tick after we read millis().
  if (since && int32_t(millis() - since) > int32_t(kFetchStallMs)) {
    Serial.println("[wdt] fetch stuck > 120 s, restarting");
    delay(100);
    ESP.restart();
  }
}

// Touch press/release edges, for checking orientation on new hardware.
static void readTouch(bool& pressed, int& x, int& y) {
  static bool was = false;
  esp32::touchRead(pressed, x, y);
  if (pressed && !was) Serial.printf("[touch] down x=%d y=%d\n", x, y);
  if (!pressed && was) Serial.println("[touch] up");
  was = pressed;
}

// Every 10 s: one status line on the serial console (bring-up / soak diagnostics).
static void heartbeat() {
  static uint32_t last = 0;
  if (millis() - last < 10000) return;
  last = millis();
  platform::WifiInfo w = gApp->wifi();
  platform::HotspotInfo h = gApp->hotspot();
  Serial.printf("[hb] up=%lus screen=%d wifi=%d ssid=%s ip=%s hotspot=%s heap=%u psram=%u\n",
                (unsigned long)(millis() / 1000), int(gApp->screen()), int(w.state), w.ssid.c_str(), w.ip.c_str(),
                h.active ? h.ssid.c_str() : "-", (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
  std::string st = gApp->statusJson();  // {"calendar":{...}} slice for the log
  size_t c0 = st.find("\"calendar\":"), c1 = c0 == std::string::npos ? c0 : st.find('}', c0);
  if (c1 != std::string::npos) Serial.printf("[cal] app=%s %s\n", gApp->currentApp().c_str(), st.substr(c0 + 11, c1 - c0 - 10).c_str());
  size_t w0 = st.find("\"weather\":"), w1 = w0 == std::string::npos ? w0 : st.find('}', w0);
  if (w1 != std::string::npos) Serial.printf("[wx] %s\n", st.substr(w0 + 10, w1 - w0 - 9).c_str());
  std::lock_guard<std::recursive_mutex> l(gApp->mutex());
  const app::FeedCache& c = gApp->cache();
  int64_t now = sys.epochNow();
  for (int i = 0; i < c.feedCount(); i++) {
    const app::FeedState& f = c.state(i);
    if (!f.lastAttempt && !f.lastSuccess) continue;
    Serial.printf("[feed] %s trains=%u age=%llds fails=%d %s\n", stations::kFeeds[i], (unsigned)f.arrivals.size(),
                  f.lastSuccess ? (long long)(now - f.lastSuccess) : -1LL, f.failures, f.lastError.c_str());
  }
}

void setup() {
  Serial.begin(115200);
  Serial.printf("%s (subway clock) %s\n", DEVICE_NAME, SUBWAY_VERSION);

  // Hardware watchdog: reboot if the UI or fetch task hangs.
  esp_task_wdt_config_t wdt = {};
  wdt.timeout_ms = kWatchdogS * 1000;
  wdt.trigger_panic = true;
  if (esp_task_wdt_reconfigure(&wdt) != ESP_OK) esp_task_wdt_init(&wdt);
  esp_task_wdt_add(nullptr);

  Serial.println("[boot] watchdog ok");
  storage.begin();
  Serial.println("[boot] nvs ok");
  if (!files.begin()) Serial.println("LittleFS mount failed (run: pio run -t uploadfs)");
  Serial.println("[boot] littlefs done");
  sys.begin();
  configTzTime("EST5EDT,M3.2.0,M11.1.0", "pool.ntp.org", "time.nist.gov");

  platform::Platform p;
  p.http = &http;
  p.storage = &storage;
  p.wifi = &wifi;
  p.system = &sys;
  p.files = &files;

  lv_init();
  Serial.println("[boot] display init...");
  esp32::displayBegin();
  Serial.println("[boot] display ok");

  gApp = new app::App(p);
  gApp->begin();
  Serial.println("[boot] app ok");
  gUi = new ui::Ui(*gApp);
  {
    std::lock_guard<std::recursive_mutex> l(gApp->mutex());
    gUi->begin(readTouch);
  }
  web.begin(gApp);
  Serial.println("[boot] web ok");

  xTaskCreatePinnedToCore(fetchTask, "fetch", 12 * 1024, nullptr, 1, nullptr, 0);
  Serial.println("[boot] setup done");
}

void loop() {
  esp_task_wdt_reset();
  uint32_t t0 = millis(), tLock, tApp, tUi, tLv;
  {
    std::lock_guard<std::recursive_mutex> l(gApp->mutex());
    tLock = millis();
    gApp->loop();
    tApp = millis();
    gUi->update();
    tUi = millis();
    lv_timer_handler();
    tLv = millis();
  }
  web.loop();
  uint32_t tWeb = millis();
  // Stall diagnostics: report any loop iteration over 300 ms, by phase.
  if (tWeb - t0 > 300)
    Serial.printf("[slow] loop %lums: lock=%lu app=%lu ui=%lu lvgl=%lu web=%lu\n", (unsigned long)(tWeb - t0),
                  (unsigned long)(tLock - t0), (unsigned long)(tApp - tLock), (unsigned long)(tUi - tApp),
                  (unsigned long)(tLv - tUi), (unsigned long)(tWeb - tLv));
  heartbeat();
  checkFetchStall();
  delay(5);
}
