#include "platform/desktop/desktop_platform.h"

#include <ArduinoJson.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include "app/app.h"
#include "version.h"

#include <cmath>
#include "web/api.h"

namespace desktop {

double monoSeconds() {
  using namespace std::chrono;
  static const auto start = steady_clock::now();
  return duration<double>(steady_clock::now() - start).count();
}

static bool readFile(const std::string& path, std::string& out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return true;
}

// ---------------------------------------------------------------- MockHttp

// --mock calendar: Flighty-style events placed relative to now, so every Flighty
// state (departing soon, airborne, tomorrow, later, canceled) can be seen offline.
static std::string mockCalendar() {
  int64_t now = int64_t(time(nullptr));
  auto stamp = [](int64_t t) {
    time_t tt = time_t(t);
    struct tm g;
    gmtime_r(&tt, &g);
    char buf[24];
    strftime(buf, sizeof buf, "%Y%m%dT%H%M%SZ", &g);
    return std::string(buf);
  };
  struct Ev {
    const char* summary;
    const char* desc;
    int64_t dep, dur;
  } evs[] = {
      {"\xE2\x9C\x88 BUF\xE2\x80\x8B\xE2\x86\x92\xE2\x80\x8B" "EWR \xE2\x80\xA2 UA 3715",
       "Booking Code: MOCK01\\nSeat: 17A\\n\\nUnited\xC2\xA0" "3715\\nBuffalo to Newark", now + 2 * 3600 + 900, 98 * 60},
      {"FLIGHT CANCELED: BUF\xE2\x80\x8B\xE2\x86\x92\xE2\x80\x8B" "EWR \xE2\x80\xA2 UA 4475",
       "Booking Code: MOCK01\\nUnited 4475\\nBuffalo to Newark", now + 2 * 3600 + 900, 96 * 60},
      {"Jordan: \xE2\x9C\x88 ORD\xE2\x80\x8B\xE2\x86\x92\xE2\x80\x8B" "PHX \xE2\x80\xA2 UA 455",
       "United\xC2\xA0" "455\\nChicago to Phoenix", now - 80 * 60, 242 * 60},
      {"Riley: \xE2\x9C\x88 IAD\xE2\x80\x8B\xE2\x86\x92\xE2\x80\x8B" "SFO \xE2\x80\xA2 UA 1147",
       "United\xC2\xA0" "1147\\nWashington DC to San Francisco", now + 26 * 3600, 369 * 60},
      {"\xE2\x9C\x88 EWR\xE2\x80\x8B\xE2\x86\x92\xE2\x80\x8B" "CVG \xE2\x80\xA2 UA 4408",
       "Booking Code: MOCK02\\nSeat: 16A\\n\\nUnited\xC2\xA0" "4408\\nNewark to Cincinnati", now + 5 * 86400, 136 * 60},
      {"amaan: \xE2\x9C\x88 JFK\xE2\x80\x8B\xE2\x86\x92\xE2\x80\x8B" "DXB \xE2\x80\xA2 EK 202",
       "Emirates\xC2\xA0" "202\\nNew York to Dubai", now + 9 * 86400, 750 * 60},
  };
  std::string out = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nX-WR-CALNAME:Flighty\r\n";
  int n = 0;
  for (auto& e : evs) {
    out += "BEGIN:VEVENT\r\nUID:mock-" + std::to_string(n++) + "\r\nSUMMARY:" + e.summary + "\r\nDESCRIPTION:" +
           e.desc + "\r\nDTSTART:" + stamp(e.dep) + "\r\nDTEND:" + stamp(e.dep + e.dur) + "\r\nEND:VEVENT\r\n";
  }
  return out + "END:VCALENDAR\r\n";
}

// --mock weather: a plausible Open-Meteo forecast relative to now, cycling through
// conditions so every icon shows up; and a fixed place search.
static std::string mockWeather(const std::string& url) {
  int64_t now = int64_t(time(nullptr));
  int off = app::localUtcOffset(now);
  bool f = url.find("fahrenheit") != std::string::npos;
  auto T = [f](double fahr) { return f ? fahr : (fahr - 32) * 5 / 9; };
  int64_t hour0 = now - ((now + off) % 3600 + 3600) % 3600;
  int64_t day0 = now - ((now + off) % 86400 + 86400) % 86400;
  static const int hcodes[] = {2, 3, 61, 63, 80, 3, 2, 1, 0, 0, 45, 3};
  JsonDocument d;
  d["utc_offset_seconds"] = off;
  int lh = int(((now + off) / 3600) % 24);
  JsonObject c = d["current"].to<JsonObject>();
  c["time"] = now;
  c["temperature_2m"] = T(54.4);
  c["apparent_temperature"] = T(51.2);
  c["weather_code"] = 2;
  c["is_day"] = lh >= 7 && lh < 18 ? 1 : 0;
  c["wind_speed_10m"] = 8.6;
  c["relative_humidity_2m"] = 64;
  JsonObject h = d["hourly"].to<JsonObject>();
  for (int i = 0; i < 96; i++) {
    int64_t t = hour0 + int64_t(i) * 3600;
    int hr = int(((t + off) / 3600) % 24);
    h["time"].add(t);
    h["temperature_2m"].add(T(54 + 6 * sin((hr - 9) * M_PI / 12)));
    h["weather_code"].add(hcodes[i % 12]);
    h["precipitation_probability"].add(hcodes[i % 12] >= 61 ? 40 + 10 * (i % 4) : 5);
    h["is_day"].add(hr >= 7 && hr < 18 ? 1 : 0);
  }
  static const int dcodes[] = {61, 3, 0, 71};
  static const double hi[] = {58, 61, 66, 44}, lo[] = {47, 49, 52, 33};
  JsonObject dy = d["daily"].to<JsonObject>();
  for (int i = 0; i < 4; i++) {
    dy["time"].add(day0 + int64_t(i) * 86400);
    dy["weather_code"].add(dcodes[i]);
    dy["temperature_2m_max"].add(T(hi[i]));
    dy["temperature_2m_min"].add(T(lo[i]));
    dy["precipitation_probability_max"].add(dcodes[i] == 0 ? 0 : dcodes[i] == 3 ? 15 : 70);
  }
  std::string out;
  serializeJson(d, out);
  return out;
}

static const char* kMockGeocode =
    "{\"results\":[{\"name\":\"Brooklyn\",\"latitude\":40.6501,\"longitude\":-73.94958,\"country\":\"United States\","
    "\"admin1\":\"New York\",\"postcodes\":[\"11201\"]},{\"name\":\"Brooklyn Park\",\"latitude\":45.09413,"
    "\"longitude\":-93.35634,\"country\":\"United States\",\"admin1\":\"Minnesota\"}]}";

platform::HttpResult MockHttp::get(const std::string& url) {
  platform::HttpResult r;
  if (url.find("open-meteo.com") != std::string::npos) {
    std::string body = url.find("geocoding-api") != std::string::npos ? std::string(kMockGeocode) : mockWeather(url);
    r.status = 200;
    r.body.assign(body.begin(), body.end());
    return r;
  }
  if (url.find("logostream.dev") != std::string::npos && live_) return live_->get(url);
  if (url.find("mtagtfsfeeds") == std::string::npos) {  // any other URL: the Flighty calendar
    std::string cal = mockCalendar();
    r.status = 200;
    r.body.assign(cal.begin(), cal.end());
    return r;
  }
  // ".../nyct%2Fgtfs-bdfm" -> "gtfs-bdfm"
  std::string name = url.substr(url.rfind("%2F") + 3);
  std::string data;
  if (readFile(dir_ + "/" + name + ".pb", data)) {
    r.status = 200;
    r.body.assign(data.begin(), data.end());
    return r;
  }
  // Empty feed: header { gtfs_realtime_version: "2.0", timestamp: now }
  uint64_t ts = uint64_t(time(nullptr));
  std::vector<uint8_t> hdr = {0x0A, 0x03, '2', '.', '0', 0x18};
  while (ts >= 0x80) {
    hdr.push_back(uint8_t(ts | 0x80));
    ts >>= 7;
  }
  hdr.push_back(uint8_t(ts));
  r.body = {0x0A, uint8_t(hdr.size())};
  r.body.insert(r.body.end(), hdr.begin(), hdr.end());
  r.status = 200;
  return r;
}

// ---------------------------------------------------------------- storage

JsonFileStorage::JsonFileStorage(std::string path) : path_(std::move(path)) { load(); }

void JsonFileStorage::load() {
  kv_.clear();
  std::string s;
  if (!readFile(path_, s)) return;
  JsonDocument d;
  if (deserializeJson(d, s)) return;
  for (JsonPairConst p : d.as<JsonObjectConst>()) kv_.push_back({p.key().c_str(), p.value().as<std::string>()});
}

void JsonFileStorage::save() {
  JsonDocument d;
  for (auto& kv : kv_) d[kv.first] = kv.second;
  std::string s;
  serializeJsonPretty(d, s);
  std::string tmp = path_ + ".tmp";
  std::ofstream(tmp, std::ios::binary) << s;
  rename(tmp.c_str(), path_.c_str());
}

bool JsonFileStorage::get(const std::string& key, std::string& out) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto& kv : kv_)
    if (kv.first == key) {
      out = kv.second;
      return true;
    }
  return false;
}

void JsonFileStorage::set(const std::string& key, const std::string& value) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto& kv : kv_)
    if (kv.first == key) {
      if (kv.second == value) return;
      kv.second = value;
      save();
      return;
    }
  kv_.push_back({key, value});
  save();
}

void JsonFileStorage::erase(const std::string& key) {
  std::lock_guard<std::mutex> l(mu_);
  for (auto it = kv_.begin(); it != kv_.end(); ++it)
    if (it->first == key) {
      kv_.erase(it);
      save();
      return;
    }
}

void JsonFileStorage::clear() {
  std::lock_guard<std::mutex> l(mu_);
  kv_.clear();
  save();
}

// ---------------------------------------------------------------- SimWifi

static const platform::WifiNetwork kFakeNetworks[] = {
    {"Home WiFi", -48, true}, {"Amaan's Apartment", -55, true}, {"NETGEAR42", -71, true},
    {"xfinitywifi", -77, false}, {"Linksys-5G", -83, true},
};

SimWifi::SimWifi(platform::Storage* storage, std::string settingsUrl) : storage_(storage), url_(std::move(settingsUrl)) {
  info_.mac = "3C:84:27:C1:5A:9E";
  info_.ip = "";
}

void SimWifi::begin() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  std::string ssid;
  if (storage_->get("wifi_ssid", ssid) && !ssid.empty()) {
    info_.ssid = ssid;
    info_.state = platform::WifiState::Connecting;
    reconnectAt_ = monoSeconds() + 0.8;
  } else {
    info_.state = platform::WifiState::NotConfigured;
  }
}

platform::WifiInfo SimWifi::info() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  return info_;
}

void SimWifi::loop() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  double t = monoSeconds();
  if (result_ == platform::ConnectResult::Pending && t >= pendingUntil_) {
    bool known = false;
    for (auto& n : kFakeNetworks)
      if (n.ssid == pendingSsid_) known = true;
    if (known && pendingPass_ != "wrongpass" && !outage_) {
      storage_->set("wifi_ssid", pendingSsid_);
      storage_->set("wifi_pass", pendingPass_);
      info_.ssid = pendingSsid_;
      info_.state = platform::WifiState::Connected;
      result_ = platform::ConnectResult::Ok;
    } else {
      result_ = platform::ConnectResult::Failed;
      std::string saved;
      if (storage_->get("wifi_ssid", saved) && !saved.empty()) {
        info_.ssid = saved;  // fall back to the previous network
        info_.state = platform::WifiState::Connecting;
        reconnectAt_ = t + 1.0;
      } else {
        info_.ssid.clear();
        info_.state = platform::WifiState::NotConfigured;
      }
    }
  }
  if ((info_.state == platform::WifiState::Connecting || info_.state == platform::WifiState::Disconnected) &&
      result_ != platform::ConnectResult::Pending && !outage_ && t >= reconnectAt_ && !info_.ssid.empty()) {
    info_.state = platform::WifiState::Connected;
  }
  if (info_.state == platform::WifiState::Connected) {
    info_.rssi = -52;
    info_.ip = "192.168.1.87";
    info_.channel = 6;
  } else {
    info_.rssi = 0;
    info_.ip.clear();
  }
}

void SimWifi::connect(const std::string& ssid, const std::string& password) {
  std::lock_guard<std::recursive_mutex> l(mu_);
  pendingSsid_ = ssid;
  pendingPass_ = password;
  pendingUntil_ = monoSeconds() + 2.5;
  result_ = platform::ConnectResult::Pending;
  if (info_.state != platform::WifiState::NotConfigured) info_.state = platform::WifiState::Connecting;
}

platform::ConnectResult SimWifi::connectResult() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  return result_;
}

void SimWifi::forget() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  storage_->erase("wifi_ssid");
  storage_->erase("wifi_pass");
  info_.ssid.clear();
  info_.state = platform::WifiState::NotConfigured;
}

std::vector<platform::WifiNetwork> SimWifi::scan() {
  return std::vector<platform::WifiNetwork>(std::begin(kFakeNetworks), std::end(kFakeNetworks));
}

platform::HotspotInfo SimWifi::startHotspot(const std::string& ssid, const std::string& password) {
  std::lock_guard<std::recursive_mutex> l(mu_);
  hotspot_.active = true;
  hotspot_.ssid = ssid;
  hotspot_.password = password;
  hotspot_.url = url_;
  hotspot_.simulated = true;
  return hotspot_;
}

void SimWifi::stopHotspot() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  hotspot_.active = false;
}

platform::HotspotInfo SimWifi::hotspot() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  return hotspot_;
}

void SimWifi::toggleOutage() {
  std::lock_guard<std::recursive_mutex> l(mu_);
  outage_ = !outage_;
  if (outage_ && info_.state == platform::WifiState::Connected) info_.state = platform::WifiState::Disconnected;
  if (!outage_) reconnectAt_ = monoSeconds() + 1.5;
}

// ---------------------------------------------------------------- system

SimSystem::SimSystem(int argc, char** argv) {
  for (int i = 0; i < argc; i++) args_.push_back(argv[i]);
}

void SimSystem::restart() {
  fprintf(stderr, "[sim] restart\n");
  fflush(nullptr);
  std::vector<char*> av;
  for (auto& a : args_)
    if (a != "--first-boot") av.push_back(const_cast<char*>(a.c_str()));
  av.push_back(nullptr);
  execv(av[0], av.data());
  perror("execv");
  exit(0);
}

uint64_t SimSystem::uptimeMs() { return uint64_t(monoSeconds() * 1000); }

int64_t SimSystem::epochNow() { return int64_t(time(nullptr)); }

std::string SimSystem::firmwareVersion() { return std::string(SUBWAY_VERSION) + "-sim"; }

std::string SimSystem::randomPassword(int len) {
  static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
  std::string s;
  for (int i = 0; i < len; i++) s += alphabet[arc4random_uniform(sizeof alphabet - 1)];
  return s;
}

bool DirFiles::read(const std::string& path, std::string& out) { return readFile(root_ + path, out); }

// ---------------------------------------------------------------- web server

bool WebServer::start(app::App* app, int port) {
  app_ = app;
  listenFd_ = socket(AF_INET, SOCK_STREAM, 0);
  fcntl(listenFd_, F_SETFD, FD_CLOEXEC);  // restart() execs a fresh process that rebinds the port
  int one = 1;
  setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  for (int p = port; p < port + 20; p++) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(uint16_t(p));
    if (bind(listenFd_, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0) {
      port_ = p;
      break;
    }
  }
  if (!port_ || listen(listenFd_, 16) != 0) {
    perror("[sim] web server");
    return false;
  }
  thread_ = std::thread([this] { run(); });
  thread_.detach();
  return true;
}

void WebServer::run() {
  for (;;) {
    int fd = accept(listenFd_, nullptr, nullptr);
    if (fd < 0) continue;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    timeval tv{5, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
    serve(fd);
    close(fd);
  }
}

void WebServer::serve(int fd) {
  std::string buf;
  char tmp[4096];
  size_t headerEnd = std::string::npos;
  while (headerEnd == std::string::npos) {
    ssize_t n = recv(fd, tmp, sizeof tmp, 0);
    if (n <= 0) return;
    buf.append(tmp, size_t(n));
    headerEnd = buf.find("\r\n\r\n");
    if (buf.size() > 64 * 1024) return;
  }
  std::istringstream head(buf.substr(0, headerEnd));
  web::Request req;
  std::string target, line;
  head >> req.method >> target;
  size_t contentLength = 0;
  std::getline(head, line);
  while (std::getline(head, line)) {
    std::string lower = line;
    for (auto& c : lower) c = char(tolower(c));
    if (lower.rfind("content-length:", 0) == 0) contentLength = size_t(atol(line.c_str() + 15));
  }
  if (contentLength > 256 * 1024) return;
  req.body = buf.substr(headerEnd + 4);
  while (req.body.size() < contentLength) {
    ssize_t n = recv(fd, tmp, sizeof tmp, 0);
    if (n <= 0) return;
    req.body.append(tmp, size_t(n));
  }
  req.path = target.substr(0, target.find('?'));

  web::Response res = web::handle(*app_, req);
  const char* reason = res.status == 200 ? "OK" : res.status == 302 ? "Found" : res.status == 404 ? "Not Found" : "Error";
  std::ostringstream out;
  out << "HTTP/1.1 " << res.status << " " << reason << "\r\n"
      << "Content-Type: " << res.contentType << "\r\n"
      << "Content-Length: " << res.body.size() << "\r\n"
      << "Connection: close\r\n";
  for (auto& h : res.headers) out << h.first << ": " << h.second << "\r\n";
  out << "\r\n";
  std::string s = out.str() + res.body;
  size_t sent = 0;
  while (sent < s.size()) {
    ssize_t n = send(fd, s.data() + sent, s.size() - sent, 0);
    if (n <= 0) return;
    sent += size_t(n);
  }
}

std::string lanAddress() {
  ifaddrs* list = nullptr;
  if (getifaddrs(&list) != 0) return "127.0.0.1";
  std::string best, fallback;
  for (ifaddrs* i = list; i; i = i->ifa_next) {
    if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
    char buf[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr, buf, sizeof buf);
    std::string ip = buf, name = i->ifa_name;
    if (ip.rfind("127.", 0) == 0 || ip.rfind("169.254.", 0) == 0) continue;
    if (name == "en0") best = ip;
    else if (fallback.empty() && name.rfind("en", 0) == 0) fallback = ip;
  }
  freeifaddrs(list);
  if (!best.empty()) return best;
  return fallback.empty() ? "127.0.0.1" : fallback;
}

}  // namespace desktop
