#pragma once
// Desktop (macOS simulator) implementations of the platform interfaces.
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "platform/platform.h"

namespace app {
class App;
}

namespace desktop {

// Live MTA feeds over NSURLSession.
class NetHttp : public platform::Http {
 public:
  platform::HttpResult get(const std::string& url) override;
};

// --mock: serves recorded feeds from mock_feeds/<feed>.pb; unknown feeds get an
// empty (valid) feed so they show "No trains scheduled".
// Airline tail images (Logostream) still come from the network via `live`.
class MockHttp : public platform::Http {
 public:
  MockHttp(std::string dir, platform::Http* live) : dir_(std::move(dir)), live_(live) {}
  platform::HttpResult get(const std::string& url) override;

 private:
  std::string dir_;
  platform::Http* live_;
};

// NVS emulation: flat JSON object in a file.
class JsonFileStorage : public platform::Storage {
 public:
  explicit JsonFileStorage(std::string path);
  bool get(const std::string& key, std::string& out) override;
  void set(const std::string& key, const std::string& value) override;
  void erase(const std::string& key) override;
  void clear() override;

 private:
  void load();
  void save();
  std::string path_;
  std::mutex mu_;
  std::vector<std::pair<std::string, std::string>> kv_;
};

// Simulated Wi-Fi: saved credentials live in Storage like on the device.
// Any password works for the fake networks except "wrongpass"; an unknown SSID fails.
class SimWifi : public platform::Wifi {
 public:
  SimWifi(platform::Storage* storage, std::string settingsUrl);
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
  void setUrl(const std::string& url) { url_ = url; }

  // Keyboard 'W': simulate the router going away / coming back.
  void toggleOutage();
  bool outage() const { return outage_; }

 private:
  std::recursive_mutex mu_;
  platform::Storage* storage_;
  std::string url_;
  platform::WifiInfo info_;
  platform::HotspotInfo hotspot_;
  platform::ConnectResult result_ = platform::ConnectResult::None;
  std::string pendingSsid_, pendingPass_;
  double pendingUntil_ = 0;
  double reconnectAt_ = 0;
  bool outage_ = false;
};

class SimSystem : public platform::System {
 public:
  SimSystem(int argc, char** argv);
  void restart() override;
  uint64_t uptimeMs() override;
  int64_t epochNow() override;
  void setBrightness(int pct) override { brightness_ = pct; }
  std::string firmwareVersion() override;
  std::string randomPassword(int len) override;
  int brightness() const { return brightness_; }

 private:
  std::vector<std::string> args_;
  std::atomic<int> brightness_{80};
};

class DirFiles : public platform::Files {
 public:
  explicit DirFiles(std::string root) : root_(std::move(root)) {}
  bool read(const std::string& path, std::string& out) override;

 private:
  std::string root_;
};

// Minimal HTTP/1.1 server (one thread, Connection: close) that hands every
// request to the shared web::handle().
class WebServer {
 public:
  bool start(app::App* app, int port);
  int port() const { return port_; }

 private:
  void run();
  void serve(int fd);
  app::App* app_ = nullptr;
  int listenFd_ = -1;
  int port_ = 0;
  std::thread thread_;
};

// Best LAN IPv4 address for the phone to reach (en0 first), or "127.0.0.1".
std::string lanAddress();
double monoSeconds();

}  // namespace desktop
