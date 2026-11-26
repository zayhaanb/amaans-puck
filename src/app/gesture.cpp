#include "app/gesture.h"

#include <cstdlib>

namespace app {

Gesture GestureRecognizer::update(bool pressed, int x, int y, uint32_t ms) {
  if (pressed && !down_) {
    down_ = true;
    longFired_ = false;
    moved_ = false;
    x0_ = lastX_ = x;
    y0_ = lastY_ = y;
    t0_ = ms;
    return Gesture::None;
  }
  if (pressed) {
    lastX_ = x;
    lastY_ = y;
    if (abs(x - x0_) > kMoveSlopPx || abs(y - y0_) > kMoveSlopPx) moved_ = true;
    if (!moved_ && !longFired_ && ms - t0_ >= kLongPressMs) {
      longFired_ = true;
      return Gesture::LongPress;
    }
    return Gesture::None;
  }
  if (!down_) return Gesture::None;
  // Release. Some touch controllers report (0,0) on release; use the last point.
  down_ = false;
  if (longFired_) return Gesture::None;
  int dx = lastX_ - x0_, dy = lastY_ - y0_;
  if (abs(dx) >= kSwipeMinPx && abs(dx) > abs(dy)) return dx < 0 ? Gesture::SwipeLeft : Gesture::SwipeRight;
  if (!moved_) return Gesture::Tap;
  return Gesture::None;
}

}  // namespace app
