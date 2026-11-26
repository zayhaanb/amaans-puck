#pragma once
// Web layer shared by device and simulator: static assets + JSON API.
// The platform's HTTP server only parses requests and writes responses.
#include <string>
#include <utility>
#include <vector>

namespace app {
class App;
}

namespace web {

struct Request {
  std::string method;  // "GET", "POST"
  std::string path;    // without query string
  std::string body;
  // Came over the Puck's own hotspot (or the simulator's laptop server): the hotspot's
  // password is the access control. Home-network requests (false) need the session key.
  bool trusted = true;
  std::string key;     // ?k= query value (from the Customize QR link)
  std::string cookie;  // Cookie header
};

struct Response {
  int status = 200;
  std::string contentType = "application/json";
  std::string body;
  std::vector<std::pair<std::string, std::string>> headers;
};

// GET  /                      settings page (or Wi-Fi setup page during first boot)
// GET  /flighty               how to add a Flighty calendar (also served on the home network)
// GET  /api/status            device status
// GET  /api/settings          settings JSON
// POST /api/settings          replace settings (applies live)
// GET  /api/backup            settings JSON as a download
// POST /api/restore           same as POST /api/settings
// POST /api/geocode           {"q"}: place search for the Weather app (via Open-Meteo)
// POST /api/tail-key         {"key"}: Logostream key for airline tails (saved on the Puck)
// GET  /api/wifi/scan         nearby networks
// POST /api/wifi/connect      {"ssid","password"}; result shown on the device screen
// POST /api/wifi/forget       forget network -> reboot into setup
// POST /api/restart
// POST /api/factory-reset
// POST /api/session/done      end the phone settings session (hotspot off ~4 s later)
// Captive-portal probes (/generate_204, /hotspot-detect.html, ...) redirect to /, or
// answer "online" once Done was pressed.
Response handle(app::App& app, const Request& req);

// Home-network access: Customize's QR link is /?k=<session key>. That request answers
// with a session cookie and a redirect to /, and every later request needs the cookie.
// The key dies when the session ends (Done or idle). Without it: 403.
//
// Pages anyone on the home network may open without the Customize hotspot: the
// read-only Flighty how-to (GET /flighty, /flighty/*.jpg). Everything else needs the hotspot.
bool isPublicPath(const std::string& method, const std::string& path);

const char* contentTypeFor(const std::string& path);

}  // namespace web
