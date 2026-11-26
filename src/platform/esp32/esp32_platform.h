#pragma once
// ESP32-S3 (DFRobot DFR1221) implementations of the platform interfaces.
//
// Arduino-ESP32 core 3.0.x (pioarduino platform). Display (ST77916 QSPI), touch
// (CST816S) and backlight live in display_touch.cpp, ported from DFRobot's demo.
#ifdef SUBWAY_ESP32
#include <Arduino.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <WebServer.h>

#include <mutex>

#include "platform/platform.h"

namespace app {
class App;
}

namespace esp32 {

class NvsStorage : public platform::Storage {
 public:
  void begin();
  bool get(const std::string& key, std::string& out) override;
  void set(const std::string& key, const std::string& value) override;
  void erase(const std::string& key) override;
  void clear() override;

 private:
  Preferences prefs_;
  std::mutex mu_;
};

class EspHttp : public platform::Http {
 public:
  platform::HttpResult get(const std::string& url) override;
};

class EspWifi : public platform::Wifi {
 public:
  explicit EspWifi(platform::Storage* storage) : storage_(storage) {}
  platform::WifiInfo info() override;
  void begin() override;
  void connect(const std::string& ssid, const std::string& password) override;
  platform::ConnectResult connectResult() override;
  void forget() override;
  std::vector<platform::WifiNetwork> scan() override;
  platform::HotspotInfo startHotspot(const std::string& ssid, const std::string& password) override;
  void stopHotspot() override;
  platform::HotspotInfo hotspot() override;
  void loop() override;

 private:
  void startSta(const std::string& ssid, const std::string& pass);
  std::recursive_mutex mu_;
  platform::Storage* storage_;
  std::string ssid_, pass_;
  platform::HotspotInfo hotspot_;
  DNSServer dns_;
  platform::ConnectResult result_ = platform::ConnectResult::None;
  std::string pendingSsid_, pendingPass_;
  uint32_t pendingSince_ = 0;
  uint32_t lastReconnect_ = 0;
  uint32_t notConnectedSince_ = 0;  // 0 = connected (or no network saved)
};

class EspSystem : public platform::System {
 public:
  void begin();
  void restart() override;
  uint64_t uptimeMs() override { return millis(); }
  int64_t epochNow() override;
  void setBrightness(int pct) override;
  std::string firmwareVersion() override;
  std::string randomPassword(int len) override;
};

class LittleFsFiles : public platform::Files {
 public:
  bool begin();
  bool read(const std::string& path, std::string& out) override;
};

// Arduino WebServer -> shared web::handle().
class EspWebServer {
 public:
  void begin(app::App* app);
  void loop() { server_.handleClient(); }

 private:
  WebServer server_{80};
  app::App* app_ = nullptr;
};

// display_touch.cpp: LVGL display driver, touch reader, backlight.
void displayBegin();
void touchRead(bool& pressed, int& x, int& y);
void setBacklight(int pct);  // 0 = off

}  // namespace esp32
#endif
