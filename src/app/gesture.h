#pragma once
// Touch gesture recognizer: tap / swipe left-right / long press.
// Fed raw pointer samples; shared by the CST816 touch driver and the
// simulator's mouse (click = tap, drag = swipe, hold ~1s = long press).
#include <cstdint>

namespace app {

enum class Gesture { None, Tap, SwipeLeft, SwipeRight, LongPress };

class GestureRecognizer {
 public:
  static constexpr int kMoveSlopPx = 14;      // more than this = not a tap
  static constexpr int kSwipeMinPx = 50;
  static constexpr uint32_t kLongPressMs = 1000;

  // Call on every pointer sample. Returns a gesture when one completes.
  Gesture update(bool pressed, int x, int y, uint32_t ms);
  bool active() const { return down_; }
  void reset() { down_ = false; }

 private:
  bool down_ = false;
  bool longFired_ = false;
  bool moved_ = false;
  int x0_ = 0, y0_ = 0, lastX_ = 0, lastY_ = 0;
  uint32_t t0_ = 0;
};

}  // namespace app
