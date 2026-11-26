#pragma once
// LVGL screens for the round 360x360 display. Shared by firmware and simulator.
// The platform sets up the LVGL display driver; Ui registers the pointer input
// (fed by the platform's touch/mouse reader) and builds every screen.
#include <functional>
#include <string>

#include "app/app.h"
#include "app/gesture.h"

struct _lv_obj_t;
typedef struct _lv_obj_t lv_obj_t;

namespace ui {

constexpr int kSize = 360;

using PointerReader = std::function<void(bool& pressed, int& x, int& y)>;

class Ui {
 public:
  explicit Ui(app::App& app) : app_(app) {}
  void begin(PointerReader reader);
  // Main thread, with app.mutex() held, before lv_timer_handler().
  void update();

  // Internal (LVGL C callbacks).
  void onMainPointer(int code);
  void readPointer(bool& pressed, int& x, int& y);
  app::App& app() { return app_; }
  int resetConfirm = 0;   // menu: "Reset Wi-Fi" needs a second tap
  bool showUrlQr = false; // Customize: toggle Wi-Fi join QR / URL QR

 private:
  void rebuild();
  lv_obj_t* buildScreen(app::Screen s);
  void buildMain(lv_obj_t* scr);
  void fillMainContent();
  void buildMenu(lv_obj_t* scr);
  void buildPhoneSettings(lv_obj_t* scr);
  void buildFirstBoot(lv_obj_t* scr);
  void buildWifiResult(lv_obj_t* scr);
  void buildMessage(lv_obj_t* scr);
  void updateDots(int count, int index);
  // First-boot intro + tour (intro.inc).
  void buildIntro(lv_obj_t* scr);
  void buildParty();
  void introStep();
  void tourShow(int anim, int ms);
  void introFinish();
  void introGesture(app::Gesture g);

  app::App& app_;
  PointerReader reader_;
  app::GestureRecognizer gestures_;
  uint32_t shownRev_ = 0;
  app::Screen shownScreen_ = app::Screen::Message;
  lv_obj_t* content_ = nullptr;  // main screen: rebuilt as times tick
  std::string contentSig_;
  uint32_t lastRefreshMs_ = 0;
  bool wasPressed_ = false;
  int lastX_ = 0, lastY_ = 0;  // last pressed point, reported on release
  lv_obj_t* dots_ = nullptr;  // page dots on lv_layer_top()
  int dotsCount_ = -1, dotsIndex_ = -1;
  bool introChecked_ = false;  // decided once per boot whether to play the intro
  bool introActive_ = false;
  bool fadeNext_ = false;      // next rebuild fades in (end of the intro)
};

}  // namespace ui
