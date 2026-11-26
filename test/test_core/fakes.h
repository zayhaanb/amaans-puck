#pragma once
// Test helpers: a tiny protobuf encoder for GTFS-rt feeds and fake platform.
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "platform/platform.h"

namespace testutil {

struct Pb {
  std::string b;
  void varint(uint64_t v) {
    while (v >= 0x80) {
      b += char((v & 0x7F) | 0x80);
      v >>= 7;
    }
    b += char(v);
  }
  void tag(int field, int wire) { varint(uint64_t(field) << 3 | uint64_t(wire)); }
  void u64(int field, uint64_t v) {
    tag(field, 0);
    varint(v);
  }
  void bytes(int field, const std::string& s) {
    tag(field, 2);
    varint(s.size());
    b += s;
  }
};

struct Stu {
  std::string stop;
  int64_t arrival;    // 0 = omit
  int64_t departure;  // 0 = omit
};

struct Trip {
  std::string route;
  std::vector<Stu> stops;
};

inline std::string event(int64_t t) {
  Pb e;
  e.u64(1, 0);  // delay (ignored)
  e.u64(2, uint64_t(t));
  return e.b;
}

inline std::vector<uint8_t> encodeFeed(int64_t headerTime, const std::vector<Trip>& trips, bool withExtras = true) {
  Pb msg, header;
  header.bytes(1, "2.0");
  header.u64(3, uint64_t(headerTime));
  if (withExtras) header.bytes(1001, "nyct-extension-blob");  // unknown field, must be skipped
  msg.bytes(1, header.b);
  int id = 0;
  for (auto& t : trips) {
    Pb trip;
    trip.bytes(1, "trip_" + std::to_string(id));
    trip.bytes(5, t.route);
    Pb tu;
    tu.bytes(1, trip.b);
    for (auto& s : t.stops) {
      Pb stu;
      stu.u64(1, 7);
      if (s.arrival) stu.bytes(2, event(s.arrival));
      if (s.departure) stu.bytes(3, event(s.departure));
      stu.bytes(4, s.stop);
      tu.bytes(2, stu.b);
    }
    Pb ent;
    ent.bytes(1, std::to_string(id++));
    ent.bytes(3, tu.b);
    if (withExtras) ent.bytes(4, "vehicle-position-ignored");
    msg.bytes(2, ent.b);
  }
  return std::vector<uint8_t>(msg.b.begin(), msg.b.end());
}

// ---------------------------------------------------------------- fake platform

struct FakeHttp : platform::Http {
  std::map<std::string, platform::HttpResult> responses;  // by URL substring
  int calls = 0;
  std::vector<std::string> urls;
  int callsTo(const std::string& part) const {
    int n = 0;
    for (auto& u : urls) n += u.find(part) != std::string::npos;
    return n;
  }
  platform::HttpResult get(const std::string& url) override {
    calls++;
    urls.push_back(url);
    for (auto& kv : responses)
      if (url.find(kv.first) != std::string::npos) return kv.second;
    platform::HttpResult r;
    r.error = "no route";
    return r;
  }
};

struct FakeStorage : platform::Storage {
  std::map<std::string, std::string> kv;
  bool get(const std::string& k, std::string& out) override {
    auto it = kv.find(k);
    if (it == kv.end()) return false;
    out = it->second;
    return true;
  }
  void set(const std::string& k, const std::string& v) override { kv[k] = v; }
  void erase(const std::string& k) override { kv.erase(k); }
  void clear() override { kv.clear(); }
};

struct FakeWifi : platform::Wifi {
  platform::WifiInfo i;
  platform::HotspotInfo h;
  platform::ConnectResult cr = platform::ConnectResult::None;
  platform::WifiInfo info() override { return i; }
  void begin() override {}
  void connect(const std::string& ssid, const std::string&) override {
    i.ssid = ssid;
    cr = platform::ConnectResult::Pending;
  }
  platform::ConnectResult connectResult() override { return cr; }
  void forget() override { i.state = platform::WifiState::NotConfigured; }
  std::vector<platform::WifiNetwork> scan() override { return {{"Home", -50, true}}; }
  platform::HotspotInfo startHotspot(const std::string& s, const std::string& p) override {
    h.active = true;
    h.ssid = s;
    h.password = p;
    return h;
  }
  void stopHotspot() override { h.active = false; }
  platform::HotspotInfo hotspot() override { return h; }
};

struct FakeSystem : platform::System {
  int64_t t = 1761600000;  // 2025-10-27 ~21:20 UTC
  int restarts = 0;
  int brightness = -1;
  void restart() override { restarts++; }
  uint64_t ms = 1000;
  uint64_t uptimeMs() override { return ms; }
  int64_t epochNow() override { return t; }
  void setBrightness(int p) override { brightness = p; }
  std::string firmwareVersion() override { return "test"; }
  std::string randomPassword(int n) override { return std::string(size_t(n), 'x'); }
};

struct FakeFiles : platform::Files {
  bool read(const std::string& p, std::string& out) override {
    if (p == "/index.html") {
      out = "<html>settings</html>";
      return true;
    }
    if (p == "/setup.html") {
      out = "<html>setup</html>";
      return true;
    }
    if (p == "/flighty.html") {
      out = "<html>flighty how-to</html>";
      return true;
    }
    return false;
  }
};

struct FakePlatform {
  FakeHttp http;
  FakeStorage storage;
  FakeWifi wifi;
  FakeSystem system;
  FakeFiles files;
  platform::Platform p() {
    platform::Platform x;
    x.http = &http;
    x.storage = &storage;
    x.wifi = &wifi;
    x.system = &system;
    x.files = &files;
    return x;
  }
};

}  // namespace testutil
