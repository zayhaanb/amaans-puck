// LVGL display + touch for the DFR1221 (ST77916 QSPI 360x360, CST816S touch).
//
// Ported from DFRobot's demo (lib/ST77916_LVGL_DEMO/scr_st77916.h) using
// ESP32_Display_Panel 0.1.4: the panel init table recovered from this board's
// factory firmware (st77916_init.h kInitFactoryV2). The library default and
// DFRobot's demo table garbled the image; the community V2 table drew it but left
// vertical streaks. Then color inversion, 50 MHz QSPI,
// a 72-row internal-RAM draw buffer and an async flush completed by the panel's
// refresh-finished callback.
//
// Pins are from lib/ST77916_LVGL_DEMO/pincfg.h. The factory firmware's boot log
// matched them (LCD RST 47, touch INT 41 / RST 40); confirm on screen.
#ifdef SUBWAY_ESP32
#include <Arduino.h>
#include <ESP_IOExpander_Library.h>
#include <ESP_Panel_Library.h>
#include <esp_heap_caps.h>
#include <lvgl.h>

#include "platform/esp32/esp32_platform.h"
#include "platform/esp32/st77916_init.h"

extern "C" uint32_t lv_tick_src_ms(void) { return millis(); }

namespace esp32 {
namespace {

constexpr int kRes = 360;
constexpr int kDrawRows = 72;
constexpr uint32_t kQspiHz = 50 * 1000 * 1000;

// lib/ST77916_LVGL_DEMO/pincfg.h
constexpr int kPinBacklight = 15;
constexpr int kPinLcdRst = 47;
constexpr int kPinLcdCs = 10;
constexpr int kPinLcdSck = 9;
constexpr int kPinLcdD0 = 11, kPinLcdD1 = 12, kPinLcdD2 = 13, kPinLcdD3 = 14;
constexpr int kPinTouchScl = 8, kPinTouchSda = 7, kPinTouchInt = 41, kPinTouchRst = 40;

ESP_PanelBacklight* backlight = nullptr;
ESP_PanelLcd* lcd = nullptr;
ESP_PanelTouch* touch = nullptr;
lv_disp_draw_buf_t drawBuf;
lv_disp_drv_t dispDrv;

void flush(lv_disp_drv_t* drv, const lv_area_t* a, lv_color_t* px) {
  lcd->drawBitmap(a->x1, a->y1, a->x2 - a->x1 + 1, a->y2 - a->y1 + 1, reinterpret_cast<const uint8_t*>(px));
  // lv_disp_flush_ready() is called from onRefreshFinished when the DMA completes.
}

IRAM_ATTR bool onRefreshFinished(void* user) {
  lv_disp_flush_ready(static_cast<lv_disp_drv_t*>(user));
  return false;
}

IRAM_ATTR bool onTouchInterrupt(void*) { return false; }

}  // namespace

void displayBegin() {
  ledc_timer_config_t timer = {};
  timer.speed_mode = LEDC_LOW_SPEED_MODE;
  timer.duty_resolution = LEDC_TIMER_13_BIT;
  timer.timer_num = LEDC_TIMER_0;
  timer.freq_hz = 5000;
  timer.clk_cfg = LEDC_AUTO_CLK;
  ESP_ERROR_CHECK(ledc_timer_config(&timer));
  ledc_channel_config_t channel = {};
  channel.gpio_num = kPinBacklight;
  channel.speed_mode = LEDC_LOW_SPEED_MODE;
  channel.channel = LEDC_CHANNEL_0;
  channel.intr_type = LEDC_INTR_DISABLE;
  channel.timer_sel = LEDC_TIMER_0;
  channel.duty = 0;
  channel.hpoint = 0;
  ESP_ERROR_CHECK(ledc_channel_config(&channel));
  backlight = new ESP_PanelBacklight(timer, channel);
  backlight->begin();
  backlight->off();  // stay dark until the first frame is drawn

  auto* touchBus = new ESP_PanelBus_I2C(kPinTouchScl, kPinTouchSda, ESP_LCD_TOUCH_IO_I2C_CST816S_CONFIG());
  touchBus->configI2cFreqHz(400000);
  touchBus->begin();
  touch = new ESP_PanelTouch_CST816S(touchBus, kRes, kRes, kPinTouchRst, kPinTouchInt);
  touch->init();
  touch->begin();
  touch->attachInterruptCallback(onTouchInterrupt, nullptr);

  auto* panelBus = new ESP_PanelBus_QSPI(kPinLcdCs, kPinLcdSck, kPinLcdD0, kPinLcdD1, kPinLcdD2, kPinLcdD3);
  panelBus->configQspiFreqHz(kQspiHz);
  panelBus->begin();
  lcd = new ESP_PanelLcd_ST77916(panelBus, 16, kPinLcdRst);
  lcd->configVendorCommands(st77916::kInitFactoryV2, st77916::kInitFactoryV2Count);  // must precede init()
  lcd->init();
  lcd->reset();
  lcd->begin();
  lcd->invertColor(true);
  lcd->displayOn();

  auto* buf = static_cast<lv_color_t*>(
      heap_caps_malloc(kDrawRows * kRes * sizeof(lv_color_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  lv_disp_draw_buf_init(&drawBuf, buf, nullptr, kRes * kDrawRows);
  lv_disp_drv_init(&dispDrv);
  dispDrv.hor_res = kRes;
  dispDrv.ver_res = kRes;
  dispDrv.flush_cb = flush;
  dispDrv.draw_buf = &drawBuf;
  lv_disp_drv_register(&dispDrv);
  lcd->attachRefreshFinishCallback(onRefreshFinished, &dispDrv);
}

void setBacklight(int pct) {
  if (!backlight) return;
  if (pct <= 0) {
    backlight->off();
    return;
  }
  backlight->on();
  backlight->setBrightness(uint8_t(pct > 100 ? 100 : pct));
}

void touchRead(bool& pressed, int& x, int& y) {
  ESP_PanelTouchPoint p;
  if (touch && touch->readPoints(&p, 1) > 0) {
    pressed = true;
    x = p.x;
    y = p.y;
  } else {
    pressed = false;  // keep the last x/y: the gesture recognizer ignores release coords
  }
}

}  // namespace esp32
#endif
