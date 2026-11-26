#pragma once
// Thin platform interface. Everything above this line (app, gtfs, ui, web) is
// shared by the ESP32 firmware and the desktop simulator.
//
// Implementations: src/platform/esp32/ and src/platform/desktop/.
#include <cstdint>
#include <string>
#include <vector>

namespace platform {

struct HttpResult {
  int status = 0;               // HTTP status, 0 on transport failure
  std::vector<uint8_t> body;
  std::string error;            // human-readable when status != 200
};

class Http {
 public:
  virtual ~Http() = default;
  // Blocking GET. Called from the fetch worker, never from the UI thread.
  virtual HttpResult get(const std::string& url) = 0;
};

// Key/value persistence (NVS on device, a JSON file in the simulator).
class Storage {
 public:
  virtual ~Storage() = default;
  virtual bool get(const std::string& key, std::string& out) = 0;
  virtual void set(const std::string& key, const std::string& value) = 0;
  virtual void erase(const std::string& key) = 0;
  virtual void clear() = 0;  // factory reset
};

struct WifiNetwork {
  std::string ssid;
  int rssi = 0;
  bool secure = true;
};

enum class WifiState {
  NotConfigured,  // no saved network -> first-boot setup
  Connecting,
  Connected,
  Disconnected,   // saved network unreachable; auto-reconnect keeps trying
};

// Outcome of the most recent connect(ssid, password) call. On failure the
// implementation falls back to the previously saved network (if any).
enum class ConnectResult { None, Pending, Ok, Failed };

struct WifiInfo {
  WifiState state = WifiState::NotConfigured;
  std::string ssid;
  int rssi = 0;
  std::string ip;
  std::string mac;
  int channel = 0;
};

struct HotspotInfo {
  bool active = false;
  std::string ssid;
  std::string password;  // empty = open network (first-boot setup)
  std::string url;       // settings page URL as seen by the phone
  bool simulated = false;  // simulator: no real AP, `url` is the laptop URL
};

class Wifi {
 public:
  virtual ~Wifi() = default;
  virtual WifiInfo info() = 0;
  // Start connecting with saved credentials (no-op if none).
  virtual void begin() = 0;
  // Save + connect to a new network. Result arrives via info().state.
  virtual void connect(const std::string& ssid, const std::string& password) = 0;
  virtual ConnectResult connectResult() = 0;
  // Remove saved credentials.
  virtual void forget() = 0;
  virtual std::vector<WifiNetwork> scan() = 0;
  // AP (+STA) hotspot. password empty = open.
  virtual HotspotInfo startHotspot(const std::string& ssid, const std::string& password) = 0;
  virtual void stopHotspot() = 0;
  virtual HotspotInfo hotspot() = 0;
  // Called every main loop iteration (reconnect logic, captive DNS, ...).
  virtual void loop() {}
};

class System {
 public:
  virtual ~System() = default;
  virtual void restart() = 0;
  virtual uint64_t uptimeMs() = 0;
  virtual int64_t epochNow() = 0;        // UTC seconds; 0 if clock not set yet
  virtual void setBrightness(int pct) = 0;  // 0..100 (0 = backlight off)
  virtual std::string firmwareVersion() = 0;
  virtual std::string randomPassword(int len) = 0;
};

// Read-only web assets (LittleFS on device, ./data in the simulator).
class Files {
 public:
  virtual ~Files() = default;
  virtual bool read(const std::string& path, std::string& out) = 0;
};

struct Platform {
  Http* http = nullptr;
  Storage* storage = nullptr;
  Wifi* wifi = nullptr;
  System* system = nullptr;
  Files* files = nullptr;
  bool simulator = false;
};

}  // namespace platform
