// Desktop simulator entry point.  Run with ./sim  (or ./sim --mock)
//
//   --mock        use recorded feeds from mock_feeds/ instead of live MTA data
//   --first-boot  forget the simulated Wi-Fi and start in first-boot setup
//   --reset       delete all simulator state (sim_nvs.json) first
//   --port N      settings page port (default 8080)
//   --shots DIR   save a PNG of every view/screen into DIR, then quit
//   --state FILE  simulator NVS file (default sim_nvs.json)
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include "app/app.h"
#include "platform/desktop/desktop_platform.h"
#include "platform/desktop/sim_window.h"
#include "ui/ui.h"
#include "version.h"

int main(int argc, char** argv) {
  bool mock = false, firstBoot = false, reset = false;
  int port = 8080;
  std::string shots, nvs = "sim_nvs.json";
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--mock")) mock = true;
    else if (!strcmp(argv[i], "--first-boot")) firstBoot = true;
    else if (!strcmp(argv[i], "--reset")) reset = true;
    else if (!strcmp(argv[i], "--port") && i + 1 < argc) port = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--shots") && i + 1 < argc) shots = argv[++i];
    else if (!strcmp(argv[i], "--state") && i + 1 < argc) nvs = argv[++i];
    else {
      fprintf(stderr, "usage: %s [--mock] [--first-boot] [--reset] [--port N] [--shots DIR] [--state FILE]\n", argv[0]);
      return 2;
    }
  }

  setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1);  // NYC, same rule as the device
  tzset();

  if (!shots.empty()) mkdir(shots.c_str(), 0755);
  const char* nvsPath = nvs.c_str();
  if (reset) remove(nvsPath);
  bool fresh = access(nvsPath, F_OK) != 0;

  desktop::JsonFileStorage storage(nvsPath);
  // A brand-new simulator boots as if already set up on "Home WiFi" so live
  // trains show immediately; use --first-boot (or key F) for the setup flow.
  if (fresh && !firstBoot) storage.set("wifi_ssid", "Home WiFi");
  if (firstBoot) {
    storage.erase("wifi_ssid");
    storage.erase("wifi_pass");
  }

  desktop::SimWifi wifi(&storage, "");
  desktop::SimSystem system(argc, argv);
  desktop::DirFiles files("data");
  desktop::NetHttp net;
  desktop::MockHttp mockHttp("mock_feeds", &net);

  platform::Platform p;
  p.http = mock ? static_cast<platform::Http*>(&mockHttp) : &net;
  p.storage = &storage;
  p.wifi = &wifi;
  p.system = &system;
  p.files = &files;
  p.simulator = true;

  app::App app(p);
  app.setMockFeeds(mock);

  desktop::WebServer server;
  std::string lan = desktop::lanAddress();
  if (server.start(&app, port)) {
    std::string url = "http://" + lan + ":" + std::to_string(server.port()) + "/";
    wifi.setUrl(url);
    printf("\n%s simulator %s\n", DEVICE_NAME, mock ? "(MOCK feeds from mock_feeds/)" : "(live MTA feeds)");
    printf("  Settings page on this Mac:  http://localhost:%d/\n", server.port());
    printf("  Settings page on your phone (same Wi-Fi):  %s\n", url.c_str());
  }
  desktop::printSimHelp();
  fflush(stdout);

  app.begin();

  std::thread([&app] {
    for (;;) {
      if (!app.fetchWorkerStep()) std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
  }).detach();

  ui::Ui u(app);
  return desktop::runWindow(app, u, wifi, system, shots);
}
