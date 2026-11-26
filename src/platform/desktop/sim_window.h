#pragma once
#include <string>

namespace app {
class App;
}
namespace ui {
class Ui;
}

namespace desktop {
class SimWifi;
class SimSystem;

// Creates the window, LVGL display driver and pointer input; runs the Cocoa loop.
// shotsDir non-empty: scripted tour saving a PNG per screen, then quit.
int runWindow(app::App& app, ui::Ui& u, SimWifi& wifi, SimSystem& system, const std::string& shotsDir);
void printSimHelp();
}  // namespace desktop
