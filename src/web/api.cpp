#include "web/api.h"

#include <ArduinoJson.h>
#include <cctype>

#include "app/app.h"
#include "weather/weather.h"

namespace web {

namespace {

Response json(int status, const std::string& body) {
  Response r;
  r.status = status;
  r.body = body;
  r.headers.push_back({"Cache-Control", "no-store"});
  return r;
}

Response ok() { return json(200, "{\"ok\":true}"); }

const char* kKeyCookie = "puck_key";

std::string cookieValue(const std::string& header, const std::string& name) {
  size_t pos = 0;
  while (pos < header.size()) {
    size_t end = header.find(';', pos);
    if (end == std::string::npos) end = header.size();
    size_t a = header.find_first_not_of(' ', pos);
    if (a < end && header.compare(a, name.size(), name) == 0 && a + name.size() < end && header[a + name.size()] == '=')
      return header.substr(a + name.size() + 1, end - a - name.size() - 1);
    pos = end + 1;
  }
  return "";
}

// Home-network request without a valid session key.
Response locked() {
  Response r;
  r.status = 403;
  r.contentType = "text/html; charset=utf-8";
  r.headers.push_back({"Cache-Control", "no-store"});
  r.body =
      "<!doctype html><html><head><meta charset=utf-8><meta name=viewport content=\"width=device-width,initial-scale=1\">"
      "<title>Amaan's Puck</title><style>body{margin:0;background:#0b0b0c;color:#f4f4f5;font:17px/1.45 -apple-system,"
      "system-ui,sans-serif;text-align:center;padding:64px 24px}h1{color:#34d17a;font-size:26px}p{color:#9a9aa2}</style>"
      "</head><body><h1>Customize isn't open</h1><p>Press and hold the Puck's screen, tap <b>Customize</b>, "
      "and scan the new code.</p></body></html>";
  return r;
}

Response error(int status, const std::string& msg) {
  JsonDocument d;
  d["ok"] = false;
  d["error"] = msg;
  std::string s;
  serializeJson(d, s);
  return json(status, s);
}

bool endsWith(const std::string& s, const std::string& suf) {
  return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
}

bool isCaptiveProbe(const std::string& p) {
  static const char* probes[] = {"/generate_204", "/gen_204", "/hotspot-detect.html", "/library/test/success.html",
                                 "/connecttest.txt", "/ncsi.txt", "/canonical.html", "/success.txt",
                                 "/redirect", "/fwlink"};
  for (auto* x : probes)
    if (p == x) return true;
  return false;
}

Response staticFile(app::App& app, std::string path) {
  if (path.find("..") != std::string::npos) return error(400, "bad path");
  Response r;
  if (!app.platform().files->read(path, r.body)) {
    // Unknown paths land on the right page: captive-portal browsers ask for anything.
    std::string page = app.screen() == app::Screen::FirstBoot ? "/setup.html" : "/index.html";
    if (!app.platform().files->read(page, r.body)) return error(404, "not found");
    path = page;
  }
  r.contentType = contentTypeFor(path);
  r.headers.push_back({"Cache-Control", endsWith(path, ".json") ? "max-age=3600" : "no-cache"});
  return r;
}

}  // namespace

const char* contentTypeFor(const std::string& p) {
  if (endsWith(p, ".html")) return "text/html; charset=utf-8";
  if (endsWith(p, ".css")) return "text/css";
  if (endsWith(p, ".js")) return "application/javascript";
  if (endsWith(p, ".json")) return "application/json";
  if (endsWith(p, ".svg")) return "image/svg+xml";
  if (endsWith(p, ".png")) return "image/png";
  if (endsWith(p, ".jpg")) return "image/jpeg";
  if (endsWith(p, ".ico")) return "image/x-icon";
  return "text/plain";
}

bool isPublicPath(const std::string& method, const std::string& path) {
  if (method != "GET" || path.find("..") != std::string::npos) return false;
  if (path == "/flighty" || path == "/flighty.html") return true;
  return path.rfind("/flighty/", 0) == 0 && endsWith(path, ".jpg");  // its screenshots
}

Response handle(app::App& app, const Request& req) {
  const std::string& p = req.path;
  // Public pages don't count as Customize activity (they come over the home network).
  if (isPublicPath(req.method, p)) {
    std::string file = endsWith(p, ".jpg") ? p : "/flighty.html";
    Response r;
    if (!app.platform().files->read(file, r.body)) return error(404, "not found");
    r.contentType = contentTypeFor(file);
    r.headers.push_back({"Cache-Control", endsWith(file, ".jpg") ? "max-age=86400" : "no-cache"});
    return r;
  }

  if (!req.trusted) {
    if (!req.key.empty() && app.checkSessionKey(req.key)) {
      // Trade the key in the QR link for a cookie, and drop it from the address bar.
      Response r;
      r.status = 302;
      r.contentType = "text/plain";
      r.headers.push_back({"Set-Cookie", std::string(kKeyCookie) + "=" + req.key + "; Path=/; HttpOnly; SameSite=Lax"});
      r.headers.push_back({"Location", "/"});
      r.headers.push_back({"Cache-Control", "no-store"});
      return r;
    }
    if (!app.checkSessionKey(cookieValue(req.cookie, kKeyCookie))) return locked();
  }

  app.touchSession();
  bool get = req.method == "GET", post = req.method == "POST" || req.method == "PUT";

  if (isCaptiveProbe(p) && app.sessionClosing()) {
    // Done was pressed: answer like the real internet, so the phone's captive-portal
    // check passes and the sheet closes before the hotspot goes away.
    Response r;
    r.contentType = "text/html";
    if (p == "/generate_204" || p == "/gen_204") r.status = 204;
    else if (p == "/connecttest.txt") r.body = "Microsoft Connect Test";
    else if (p == "/ncsi.txt") r.body = "Microsoft NCSI";
    else r.body = "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>";
    r.headers.push_back({"Cache-Control", "no-store"});
    return r;
  }

  if (isCaptiveProbe(p)) {
    Response r;
    r.status = 302;
    r.contentType = "text/plain";
    r.headers.push_back({"Location", "/"});
    return r;
  }

  if (p.rfind("/api/", 0) != 0) {
    if (!get) return error(405, "method not allowed");
    if (p == "/" || p.empty()) return staticFile(app, app.screen() == app::Screen::FirstBoot ? "/setup.html" : "/index.html");
    return staticFile(app, p);
  }

  if (p == "/api/status" && get) return json(200, app.statusJson());

  if (p == "/api/settings" && get) return json(200, app::toJson(app.settings()));

  if (p == "/api/backup" && get) {
    Response r = json(200, app::toJson(app.settings()));
    r.headers.push_back({"Content-Disposition", "attachment; filename=\"amaans-puck-settings.json\""});
    return r;
  }

  if ((p == "/api/settings" || p == "/api/restore") && post) {
    app::Settings s;
    std::string err;
    if (!app::fromJson(req.body, s, err)) return error(400, err);
    if (!app.applySettings(s, err)) return error(400, err);
    return json(200, app::toJson(app.settings()));
  }

  // Place search for the Weather app. The phone is on our hotspot (no internet), so
  // the Puck looks it up. Blocking, but only while someone is typing on the page.
  if (p == "/api/geocode" && post) {
    JsonDocument d;
    if (deserializeJson(d, req.body)) return error(400, "invalid JSON");
    std::string q = d["q"] | "";
    if (q.size() < 2 || q.size() > 60) return error(400, "type at least 2 letters");
    platform::HttpResult r = app.platform().http->get(weather::geocodeUrl(q));
    if (r.status != 200) return error(502, "search failed: " + (r.error.empty() ? std::to_string(r.status) : r.error));
    std::vector<weather::Place> places;
    std::string err;
    if (!weather::parseGeocode(std::string(r.body.begin(), r.body.end()), places, err)) return error(502, err);
    JsonDocument out;
    JsonArray arr = out["results"].to<JsonArray>();
    for (auto& pl : places) {
      JsonObject o = arr.add<JsonObject>();
      o["name"] = pl.name;
      o["region"] = pl.region;
      o["country"] = pl.country;
      o["lat"] = pl.lat;
      o["lon"] = pl.lon;
    }
    std::string s;
    serializeJson(out, s);
    return json(200, s);
  }

  if (p == "/api/wifi/scan" && get) {
    JsonDocument d;
    JsonArray arr = d["networks"].to<JsonArray>();
    for (auto& n : app.platform().wifi->scan()) {
      JsonObject o = arr.add<JsonObject>();
      o["ssid"] = n.ssid;
      o["rssi"] = n.rssi;
      o["secure"] = n.secure;
    }
    std::string s;
    serializeJson(d, s);
    return json(200, s);
  }

  if (p == "/api/wifi/connect" && post) {
    JsonDocument d;
    if (deserializeJson(d, req.body)) return error(400, "invalid JSON");
    std::string ssid = d["ssid"] | "";
    std::string pass = d["password"] | "";
    if (ssid.empty() || ssid.size() > 32) return error(400, "network name required");
    if (!pass.empty() && (pass.size() < 8 || pass.size() > 63)) return error(400, "WPA2 passwords are 8-63 characters");
    app.changeWifi(ssid, pass);
    return ok();
  }

  if (p == "/api/wifi/join" && get) return json(200, app.joinStatusJson());

  if (p == "/api/tail-key" && post) {
    JsonDocument d;
    if (deserializeJson(d, req.body)) return error(400, "invalid JSON");
    std::string key = d["key"] | "";
    if (key.size() > 100) return error(400, "key too long");
    for (char c : key)
      if (!isalnum((unsigned char)c) && c != '-' && c != '_') return error(400, "key has unexpected characters");
    app.setTailKey(key);
    return ok();
  }

  if (p == "/api/wifi/forget" && post) {
    app.resetWifi();
    return ok();
  }
  if (p == "/api/restart" && post) {
    app.restart();
    return ok();
  }
  if (p == "/api/factory-reset" && post) {
    app.factoryReset();
    return ok();
  }
  if (p == "/api/session/done" && post) {
    bool hotspot = app.sessionUsesHotspot();
    app.finishPhoneSessionSoon();
    return json(200, hotspot ? "{\"ok\":true,\"hotspot\":true}" : "{\"ok\":true,\"hotspot\":false}");
  }

  return error(404, "unknown endpoint");
}

}  // namespace web
