#ifdef SUBWAY_ESP32
#include "platform/esp32/esp32_platform.h"

#include <HTTPClient.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_random.h>

#include "app/app.h"
#include "version.h"
#include "web/api.h"

namespace esp32 {

// ---------------------------------------------------------------- storage

void NvsStorage::begin() { prefs_.begin("subway", false); }

bool NvsStorage::get(const std::string& key, std::string& out) {
  std::lock_guard<std::mutex> l(mu_);
  if (!prefs_.isKey(key.c_str())) return false;
  out = prefs_.getString(key.c_str()).c_str();
  return true;
}

void NvsStorage::set(const std::string& key, const std::string& value) {
  std::lock_guard<std::mutex> l(mu_);
  if (prefs_.isKey(key.c_str()) && value == prefs_.getString(key.c_str()).c_str()) return;  // spare flash writes
  prefs_.putString(key.c_str(), value.c_str());
}

void NvsStorage::erase(const std::string& key) {
  std::lock_guard<std::mutex> l(mu_);
  prefs_.remove(key.c_str());
}

void NvsStorage::clear() {
  std::lock_guard<std::mutex> l(mu_);
  prefs_.clear();
}

// ---------------------------------------------------------------- HTTP

namespace {

// Stream sink for HTTPClient::writeToStream, which de-chunks bodies (iCloud calendars
// arrive chunked; MTA feeds with a Content-Length). Refusing a write aborts the read,
// which bounds both size and total time.
class BodySink : public Stream {
 public:
  BodySink(std::vector<uint8_t>& out, size_t cap, uint32_t deadline) : out_(out), cap_(cap), deadline_(deadline) {}
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* buf, size_t n) override {
    if (out_.size() + n > cap_) {
      tooBig = true;
      return 0;
    }
    if (int32_t(millis() - deadline_) > 0) {
      timedOut = true;
      return 0;
    }
    out_.insert(out_.end(), buf, buf + n);
    return n;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}
  bool tooBig = false, timedOut = false;

 private:
  std::vector<uint8_t>& out_;
  size_t cap_;
  uint32_t deadline_;
};

}  // namespace

platform::HttpResult EspHttp::get(const std::string& url) {
  platform::HttpResult r;
  WiFiClientSecure client;
  // TODO: pin the endpoints' CAs (MTA: Amazon root; iCloud: Apple) instead of skipping verification.
  client.setInsecure();
  HTTPClient http;
  // Bounded so a stalled fetch can't wedge the fetch task: ~8 s connect + 25 s body.
  http.setConnectTimeout(8000);
  http.setTimeout(10000);
  http.setUserAgent("subway-clock/" SUBWAY_VERSION);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setRedirectLimit(5);
  if (!http.begin(client, url.c_str())) {
    r.error = "http begin failed";
    return r;
  }
  int code = http.GET();
  r.status = code > 0 ? code : 0;
  if (code == HTTP_CODE_OK) {
    int len = http.getSize();  // -1 when chunked
    r.body.reserve(len > 0 ? size_t(len) : 64 * 1024);
    BodySink sink(r.body, 4 * 1024 * 1024, millis() + 25000);
    int n = http.writeToStream(&sink);
    if (n < 0) {
      r.status = 0;
      r.error = sink.tooBig ? "response too large" : sink.timedOut ? "download timed out"
                                                                   : http.errorToString(n).c_str();
      r.body.clear();
    }
  } else {
    r.error = code > 0 ? "HTTP " + std::to_string(code) : http.errorToString(code).c_str();
  }
  http.end();
  return r;
}

// ---------------------------------------------------------------- Wi-Fi

void EspWifi::begin() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  WiFi.persistent(false);  // credentials live in our NVS namespace
  WiFi.setAutoReconnect(true);
  storage_->get("wifi_ssid", ssid_);
  storage_->get("wifi_pass", pass_);
  if (!ssid_.empty()) startSta(ssid_, pass_);
}

void EspWifi::startSta(const std::string& ssid, const std::string& pass) {
  WiFi.mode(hotspot_.active ? WIFI_AP_STA : WIFI_STA);
  WiFi.setHostname(DEVICE_HOSTNAME);
  WiFi.begin(ssid.c_str(), pass.c_str());
}

platform::WifiInfo EspWifi::info() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  platform::WifiInfo i;
  i.mac = WiFi.macAddress().c_str();
  if (ssid_.empty() && result_ != platform::ConnectResult::Pending) {
    i.state = platform::WifiState::NotConfigured;
    return i;
  }
  i.ssid = result_ == platform::ConnectResult::Pending ? pendingSsid_ : ssid_;
  if (WiFi.status() == WL_CONNECTED) {
    i.state = platform::WifiState::Connected;
    i.rssi = WiFi.RSSI();
    i.ip = WiFi.localIP().toString().c_str();
    i.channel = WiFi.channel();
  } else {
    i.state = millis() - lastReconnect_ < 15000 ? platform::WifiState::Connecting : platform::WifiState::Disconnected;
  }
  return i;
}

void EspWifi::connect(const std::string& ssid, const std::string& password) {
  std::lock_guard<std::recursive_mutex> l(mu_);
  pendingSsid_ = ssid;
  pendingPass_ = password;
  pendingSince_ = millis();
  lastReconnect_ = millis();
  result_ = platform::ConnectResult::Pending;
  WiFi.disconnect(false);
  startSta(ssid, password);
}

platform::ConnectResult EspWifi::connectResult() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  return result_;
}

void EspWifi::forget() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  storage_->erase("wifi_ssid");
  storage_->erase("wifi_pass");
  ssid_.clear();
  pass_.clear();
  // Leave the radio on: forget() is followed by a reboot, and switching Wi-Fi off here
  // (disconnect(true)) races the web server and fetch task, which still use it.
  WiFi.disconnect(false);
}

std::vector<platform::WifiNetwork> EspWifi::scan() {
  std::vector<platform::WifiNetwork> out;
  int n = WiFi.scanNetworks(false, false);
  for (int i = 0; i < n; i++)
    out.push_back({WiFi.SSID(i).c_str(), WiFi.RSSI(i), WiFi.encryptionType(i) != WIFI_AUTH_OPEN});
  WiFi.scanDelete();
  return out;
}

platform::HotspotInfo EspWifi::startHotspot(const std::string& ssid, const std::string& password) {
  std::lock_guard<std::recursive_mutex> l(mu_);
  WiFi.mode(ssid_.empty() ? WIFI_AP : WIFI_AP_STA);
  // AP+STA: the radio has one channel, so the AP must use the STA's channel.
  int channel = WiFi.status() == WL_CONNECTED ? WiFi.channel() : 1;
  WiFi.softAP(ssid.c_str(), password.empty() ? nullptr : password.c_str(), channel);
  dns_.setErrorReplyCode(DNSReplyCode::NoError);
  dns_.start(53, "*", WiFi.softAPIP());  // captive portal: every name -> us
  hotspot_.active = true;
  hotspot_.ssid = ssid;
  hotspot_.password = password;
  hotspot_.url = "http://" + std::string(WiFi.softAPIP().toString().c_str()) + "/";
  hotspot_.simulated = false;
  return hotspot_;
}

void EspWifi::stopHotspot() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  if (!hotspot_.active) return;
  dns_.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  hotspot_.active = false;
}

platform::HotspotInfo EspWifi::hotspot() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  return hotspot_;
}

void EspWifi::loop() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  if (hotspot_.active) dns_.processNextRequest();
  uint32_t now = millis();
  if (result_ == platform::ConnectResult::Pending) {
    if (WiFi.status() == WL_CONNECTED) {
      ssid_ = pendingSsid_;
      pass_ = pendingPass_;
      storage_->set("wifi_ssid", ssid_);
      storage_->set("wifi_pass", pass_);
      result_ = platform::ConnectResult::Ok;
    } else if (now - pendingSince_ > 20000) {
      result_ = platform::ConnectResult::Failed;
      WiFi.disconnect(false);
      if (!ssid_.empty()) startSta(ssid_, pass_);  // fall back to the saved network
      lastReconnect_ = now;
    }
    return;
  }
  // Auto-reconnect backstop. The driver's own auto-reconnect handles most drops, and
  // some networks take 30 s+ to associate, so only restart the attempt after 60 s of
  // continuous disconnection (and at most once a minute).
  if (ssid_.empty() || WiFi.status() == WL_CONNECTED) {
    notConnectedSince_ = 0;
    return;
  }
  if (!notConnectedSince_) notConnectedSince_ = now | 1;
  if (now - notConnectedSince_ > 60000 && now - lastReconnect_ > 60000) {
    lastReconnect_ = now;
    WiFi.disconnect(false);
    startSta(ssid_, pass_);
  }
}

// ---------------------------------------------------------------- system

void EspSystem::begin() {}

void EspSystem::restart() {
  Serial.println("[sys] restarting");
  Serial.flush();
  delay(50);
  ESP.restart();
}

int64_t EspSystem::epochNow() {
  time_t t = time(nullptr);
  return t > 1700000000 ? int64_t(t) : 0;  // 0 until NTP has set the clock
}

void EspSystem::setBrightness(int pct) { setBacklight(pct); }

std::string EspSystem::firmwareVersion() { return SUBWAY_VERSION; }

std::string EspSystem::randomPassword(int len) {
  static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
  std::string s;
  for (int i = 0; i < len; i++) s += alphabet[esp_random() % (sizeof alphabet - 1)];
  return s;
}

// ---------------------------------------------------------------- files

bool LittleFsFiles::begin() { return LittleFS.begin(true); }

bool LittleFsFiles::read(const std::string& path, std::string& out) {
  File f = LittleFS.open(path.c_str(), "r");
  if (!f || f.isDirectory()) return false;
  out.resize(f.size());
  size_t n = f.read(reinterpret_cast<uint8_t*>(&out[0]), out.size());
  out.resize(n);
  return true;
}

// ---------------------------------------------------------------- web server

// Catch-all handler: every request goes to the shared web::handle(). (Using
// onNotFound instead makes the core log "request handler not found" per request.)
// Core 3.x dispatches through the canHandle(WebServer&, ...) overload, whose default
// returns false, so both overloads must say yes.
class CatchAll : public RequestHandler {
 public:
  explicit CatchAll(app::App* app) : app_(app) {}
  bool canHandle(HTTPMethod, const String&) override { return true; }
  bool canHandle(WebServer&, HTTPMethod, const String&) override { return true; }
  bool handle(WebServer& server, HTTPMethod m, const String& uri) override {
    // Access control lives in web::handle: hotspot requests are trusted (its password is
    // per session); home-network requests need the Customize session key (see web/api.h).
    bool viaHotspot = (WiFi.getMode() & WIFI_AP) && server.client().localIP() == WiFi.softAPIP();
    web::Request req;
    req.method = m == HTTP_GET ? "GET" : m == HTTP_POST ? "POST" : m == HTTP_PUT ? "PUT" : "OTHER";
    req.path = uri.c_str();
    req.trusted = viaHotspot;
    if (server.hasArg("k")) req.key = server.arg("k").c_str();
    if (server.hasHeader("Cookie")) req.cookie = server.header("Cookie").c_str();
    if (server.hasArg("plain")) req.body = server.arg("plain").c_str();
    web::Response res = web::handle(*app_, req);
    for (auto& h : res.headers) {
      String value = h.second.c_str();
      // Captive portal: redirect to the AP address, not a relative path.
      if (viaHotspot && h.first == "Location" && value == "/") value = "http://" + WiFi.softAPIP().toString() + "/";
      server.sendHeader(h.first.c_str(), value);
    }
    // Built by length: bodies can be binary (the how-to's screenshots), and a C string
    // would stop at the first zero byte. (send_P truncates large bodies, so not that.)
    String body;
    body.concat(res.body.data(), res.body.size());
    server.send(res.status, res.contentType.c_str(), body);
    Serial.printf("[web] %s %s -> %d (%u bytes)\n", req.method.c_str(), req.path.c_str(), res.status,
                  (unsigned)res.body.size());
    return true;
  }

 private:
  app::App* app_;
};

void EspWebServer::begin(app::App* app) {
  app_ = app;
  server_.addHandler(new CatchAll(app));
  static const char* headers[] = {"Cookie"};
  server_.collectHeaders(headers, 1);
  server_.begin();
}

}  // namespace esp32
#endif
