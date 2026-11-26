#include "ui/ui.h"

#include <lvgl.h>
// lodepng ships inside LVGL (LV_USE_PNG) and is compiled as C; its header also has
// C++-only overloads, so declare the one C function used here.
extern "C" unsigned lodepng_decode32(unsigned char** out, unsigned* w, unsigned* h, const unsigned char* in,
                                     size_t insize);

#include <algorithm>
#include <cmath>
#include <map>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "flights/flights.h"
#include "weather/weather.h"
#include "stations/stations.h"
#include "version.h"

namespace ui {

using app::DataStatus;
using app::Row;
using app::Screen;
using app::View;
using app::FlightPage;
using app::ViewModel;

namespace {

// ---------------------------------------------------------------- palette

const uint32_t kWhite = 0xFFFFFF;
const uint32_t kGray = 0x9A9A9A;
const uint32_t kDim = 0x5A5A5A;
const uint32_t kAmber = 0xFFB020;
const uint32_t kRed = 0xFF5A5A;
const uint32_t kGreen = 0x3DD68C;
const uint32_t kButton = 0x262626;
const uint32_t kTrack = 0x1E1E1E;

lv_color_t hex(uint32_t c) { return lv_color_hex(c); }

// ---------------------------------------------------------------- primitives

lv_obj_t* plain(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

// Positions `o` so its center is at (cx, cy) in screen coordinates.
void at(lv_obj_t* o, int cx, int cy) { lv_obj_align(o, LV_ALIGN_CENTER, cx - kSize / 2, cy - kSize / 2); }

lv_obj_t* text(lv_obj_t* parent, const std::string& s, const lv_font_t* font, uint32_t color, int cx, int cy,
               int width = 0) {
  lv_obj_t* l = lv_label_create(parent);
  lv_label_set_text(l, s.c_str());
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, hex(color), 0);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  if (width > 0) {
    lv_obj_set_width(l, width);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  }
  at(l, cx, cy);
  return l;
}

void freeCanvasBuf(lv_event_t* e) { lv_mem_free(lv_event_get_user_data(e)); }

// Montserrat 48 is the largest built-in font. Bigger text is rendered at 48 px
// onto a canvas and scaled as an image (zoom 256 = 1x); LVGL 8.4 doesn't draw
// zoomed labels reliably, but image zoom is solid and antialiased.
lv_obj_t* zoomText(lv_obj_t* parent, const std::string& s, int zoom, uint32_t color) {
  const lv_font_t* font = &lv_font_montserrat_48;
  lv_point_t sz;
  lv_txt_get_size(&sz, s.c_str(), font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  lv_coord_t w = sz.x + 4, h = sz.y + 2;
  void* buf = lv_mem_alloc(LV_CANVAS_BUF_SIZE_TRUE_COLOR_ALPHA(w, h));
  lv_obj_t* c = lv_canvas_create(parent);
  lv_canvas_set_buffer(c, buf, w, h, LV_IMG_CF_TRUE_COLOR_ALPHA);
  lv_canvas_fill_bg(c, hex(color), LV_OPA_TRANSP);
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.font = font;
  d.color = hex(color);
  lv_canvas_draw_text(c, 2, 1, w, &d, s.c_str());
  lv_obj_add_event_cb(c, freeCanvasBuf, LV_EVENT_DELETE, buf);
  lv_img_set_pivot(c, w / 2, h / 2);
  if (zoom != 256) lv_img_set_zoom(c, uint16_t(zoom));
  return c;
}

lv_obj_t* big(lv_obj_t* parent, const std::string& s, int zoom, uint32_t color, int cx, int cy) {
  lv_obj_t* o = zoomText(parent, s, zoom, color);
  at(o, cx, cy);
  return o;
}

lv_obj_t* hline(lv_obj_t* parent, int cy, int width) {
  lv_obj_t* o = plain(parent);
  lv_obj_set_size(o, width, 1);
  lv_obj_set_style_bg_color(o, hex(0x333333), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  at(o, kSize / 2, cy);
  return o;
}

// Route bullet: solid circle in the line color with its letter.
lv_obj_t* bullet(lv_obj_t* parent, const std::string& route, int d, int cx, int cy) {
  const stations::Route* r = stations::findRoute(route);
  uint32_t bg = r ? r->color : 0x808183, fg = r ? r->text : kWhite;
  std::string label = r ? r->label : route;
  lv_obj_t* c = plain(parent);
  lv_obj_set_size(c, d, d);
  lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(c, hex(bg), 0);
  lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
  at(c, cx, cy);
  int cap = label.size() > 1 ? d * 30 / 100 : d * 56 / 100;  // target glyph height
  const lv_font_t* f;
  int zoom = 256;
  if (cap <= 9) f = &lv_font_montserrat_12;
  else if (cap <= 11) f = &lv_font_montserrat_16;
  else if (cap <= 14) f = &lv_font_montserrat_20;
  else if (cap <= 17) f = &lv_font_montserrat_24;
  else if (cap <= 20) f = &lv_font_montserrat_28;
  else if (cap <= 23) f = &lv_font_montserrat_32;
  else if (cap <= 29) f = &lv_font_montserrat_40;
  else {
    f = &lv_font_montserrat_48;
    zoom = std::min(512, cap * 256 / 34);
  }
  lv_obj_t* l;
  if (zoom != 256) {
    l = zoomText(c, label, zoom, fg);
  } else {
    l = lv_label_create(c);
    lv_label_set_text(l, label.c_str());
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, hex(fg), 0);
  }
  lv_obj_center(l);
  return c;
}

lv_obj_t* button(lv_obj_t* parent, const char* label, int cx, int cy, int w, int h, lv_event_cb_t cb, void* user,
                 uint32_t color = kWhite) {
  lv_obj_t* b = lv_btn_create(parent);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_radius(b, h / 2, 0);
  lv_obj_set_style_bg_color(b, hex(kButton), 0);
  lv_obj_set_style_bg_color(b, hex(0x3A3A3A), LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(b, 0, 0);
  at(b, cx, cy);
  lv_obj_t* l = lv_label_create(b);
  lv_label_set_text(l, label);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(l, hex(color), 0);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
  return b;
}

lv_obj_t* newScreen() {
  lv_obj_t* s = lv_obj_create(nullptr);
  lv_obj_remove_style_all(s);
  lv_obj_set_size(s, kSize, kSize);
  lv_obj_set_style_bg_color(s, hex(0x000000), 0);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
  lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
  return s;
}

std::string minutesText(int m) { return m <= 0 ? "Now" : std::to_string(m); }

// Wi-Fi QR fields escape \ ; , : " with a backslash (ZXing WIFI: format).
std::string wifiQrEscape(const std::string& v) {
  std::string out;
  for (char c : v) {
    if (c == '\\' || c == ';' || c == ',' || c == ':' || c == '"') out += '\\';
    out += c;
  }
  return out;
}

// "http://192.168.4.1/" -> "192.168.4.1"
std::string hostOf(const std::string& url) {
  std::string h = url;
  if (h.rfind("http://", 0) == 0) h = h.substr(7);
  if (!h.empty() && h.back() == '/') h.pop_back();
  return h.empty() ? "192.168.4.1" : h;
}

std::string clockOf(int64_t t, bool h24) {
  time_t tt = time_t(t);
  struct tm lt;
  localtime_r(&tt, &lt);
  char buf[8];
  if (h24) snprintf(buf, sizeof buf, "%02d:%02d", lt.tm_hour, lt.tm_min);
  else snprintf(buf, sizeof buf, "%d:%02d", lt.tm_hour % 12 == 0 ? 12 : lt.tm_hour % 12, lt.tm_min);
  return buf;
}

// Show the Manhattan-bound side first when there is one (most riders' "main" direction).
bool southFirst(const ViewModel& vm) { return vm.southLabel.find("Manhattan") != std::string::npos ||
                                              vm.northLabel.find("Manhattan") == std::string::npos; }

std::string ageText(int64_t s) {
  if (s < 120) return "Updated 1 min ago";
  return "Updated " + std::to_string(s / 60) + " min ago";
}

// ---------------------------------------------------------------- empty states

// Returns true if it drew an empty/error state (no rows to show).
bool emptyState(lv_obj_t* p, const ViewModel& vm, int cy) {
  if (!vm.rows.empty()) return false;
  if (vm.wifiDown && vm.status != DataStatus::Fresh && vm.status != DataStatus::Stale) {
    text(p, LV_SYMBOL_WIFI, &lv_font_montserrat_40, kAmber, kSize / 2, cy - 34);
    text(p, "No Wi-Fi", &lv_font_montserrat_24, kWhite, kSize / 2, cy + 12);
    text(p, "Reconnecting...", &lv_font_montserrat_16, kGray, kSize / 2, cy + 42);
  } else if (vm.status == DataStatus::Loading) {
    text(p, "Loading trains...", &lv_font_montserrat_20, kGray, kSize / 2, cy);
  } else if (vm.status == DataStatus::Unreachable) {
    text(p, LV_SYMBOL_WARNING, &lv_font_montserrat_40, kAmber, kSize / 2, cy - 34);
    text(p, "Can't reach the MTA", &lv_font_montserrat_20, kWhite, kSize / 2, cy + 12);
    text(p, "Retrying...", &lv_font_montserrat_16, kGray, kSize / 2, cy + 40);
  } else {
    std::string what = vm.fav.route.empty() ? "No trains" : "No " + vm.fav.route + " trains";
    text(p, what + "\nscheduled", &lv_font_montserrat_24, kWhite, kSize / 2, cy - 6);
    if (vm.fav.walkMin > 0)
      text(p, "(hiding trains < " + std::to_string(vm.fav.walkMin) + " min away)", &lv_font_montserrat_14, kGray,
           kSize / 2, cy + 46);
  }
  return true;
}

// Small "then 12 · 20" row of upcoming trains: mini bullet + minutes.
void thenRow(lv_obj_t* p, const std::vector<Row>& rows, size_t from, int cy, size_t maxN = 3) {
  size_t n = std::min(rows.size() > from ? rows.size() - from : 0, maxN);
  if (n == 0) return;
  const int w = 64;
  int x0 = kSize / 2 - int(n) * w / 2 + 14;
  text(p, "then", &lv_font_montserrat_14, kGray, x0 - 30, cy);
  for (size_t i = 0; i < n; i++) {
    const Row& r = rows[from + i];
    int x = x0 + int(i) * w + 14;
    bullet(p, r.route, 22, x, cy);
    text(p, minutesText(r.minutes), &lv_font_montserrat_20, kWhite, x + 28, cy);
  }
}

// ---------------------------------------------------------------- views

void viewBigBullet(lv_obj_t* p, const ViewModel& vm) {
  if (emptyState(p, vm, 175)) return;
  const Row& r = vm.rows[0];
  bullet(p, r.route, 112, 112, 160);
  bool now = r.minutes <= 0;
  big(p, minutesText(r.minutes), now ? 300 : 460, kWhite, 252, now ? 160 : 146);
  if (!now) text(p, "min", &lv_font_montserrat_24, kGray, 252, 206);
  const char* dir = r.dir == 'N' ? vm.northLabel.c_str() : vm.southLabel.c_str();
  text(p, dir, &lv_font_montserrat_20, kWhite, kSize / 2, 240, 270);
  // "then" = the next trains going the same way as this one (matters when the
  // favorite covers both directions).
  const std::vector<Row>& same = r.dir == 'N' ? vm.north : vm.south;
  thenRow(p, same, 1, 274);
}

void ring(lv_obj_t* p, int size, int width, uint32_t color, int seconds) {
  const int range = 20 * 60;  // a full ring = 20 minutes away
  lv_obj_t* a = lv_arc_create(p);
  lv_obj_set_size(a, size, size);
  at(a, kSize / 2, kSize / 2);
  lv_obj_remove_style(a, nullptr, LV_PART_KNOB);
  lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
  lv_arc_set_rotation(a, 270);
  lv_arc_set_bg_angles(a, 0, 360);
  lv_arc_set_range(a, 0, range);
  lv_arc_set_value(a, std::max(0, std::min(range, seconds)));
  lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
  lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(a, hex(kTrack), LV_PART_MAIN);
  lv_obj_set_style_arc_color(a, hex(color), LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
  lv_obj_set_style_pad_all(a, 0, 0);
}

int secondsLeft(const Row& r, int64_t now) { return int(std::max<int64_t>(0, r.time - now)); }

uint32_t lineColor(const std::string& route) {
  const stations::Route* rt = stations::findRoute(route);
  return rt ? rt->color : kWhite;
}

void viewRingSingle(lv_obj_t* p, const ViewModel& vm, int64_t now) {
  uint32_t color = lineColor(!vm.fav.route.empty() ? vm.fav.route : vm.rows.empty() ? "" : vm.rows[0].route);
  ring(p, 352, 12, color, vm.rows.empty() ? 0 : secondsLeft(vm.rows[0], now));
  if (emptyState(p, vm, 185)) return;
  const Row& r = vm.rows[0];
  bullet(p, r.route, 46, kSize / 2, 108);
  bool nowTrain = r.minutes <= 0;
  big(p, minutesText(r.minutes), nowTrain ? 260 : 330, kWhite, kSize / 2, nowTrain ? 180 : 172);
  if (!nowTrain) text(p, "min", &lv_font_montserrat_16, kGray, kSize / 2, 216);
  const char* dir = r.dir == 'N' ? vm.northLabel.c_str() : vm.southLabel.c_str();
  text(p, dir, &lv_font_montserrat_20, kWhite, kSize / 2, 244, 230);
  thenRow(p, vm.rows, 1, 274, 2);
}

void viewRingDual(lv_obj_t* p, const ViewModel& vm, int64_t now) {
  bool sFirst = southFirst(vm);
  const auto& outer = sFirst ? vm.south : vm.north;
  const auto& inner = sFirst ? vm.north : vm.south;
  const std::string& outerLabel = sFirst ? vm.southLabel : vm.northLabel;
  const std::string& innerLabel = sFirst ? vm.northLabel : vm.southLabel;
  bool oneLine = !vm.fav.route.empty();
  uint32_t color = lineColor(oneLine ? vm.fav.route : outer.empty() ? "" : outer[0].route);
  const uint32_t innerColor = 0xD9D9D9;
  ring(p, 352, 12, color, outer.empty() ? 0 : secondsLeft(outer[0], now));
  ring(p, 322, 10, innerColor, inner.empty() ? 0 : secondsLeft(inner[0], now));
  if (emptyState(p, vm, 185)) return;
  // One line: its bullet on top. All lines: each row shows the bullet of its next train.
  if (oneLine) bullet(p, vm.fav.route, 52, kSize / 2, 112);
  int y1 = oneLine ? 172 : 150, y2 = oneLine ? 224 : 210;
  auto line = [&](const std::vector<Row>& rows, const std::string& label, uint32_t swatch, int cy) {
    lv_obj_t* dot = plain(p);
    lv_obj_set_size(dot, 12, 12);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, hex(swatch), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    at(dot, 64, cy);
    lv_obj_t* l = text(p, label, &lv_font_montserrat_20, kWhite, 0, cy, oneLine ? 150 : 118);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 78, cy - kSize / 2);
    std::string m = rows.empty() ? "--" : rows[0].minutes <= 0 ? "Now" : std::to_string(rows[0].minutes) + "m";
    lv_obj_t* v = text(p, m, oneLine ? &lv_font_montserrat_32 : &lv_font_montserrat_28, kWhite, 0, cy);
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, -56, cy - kSize / 2);
    if (!oneLine && !rows.empty()) bullet(p, rows[0].route, 28, 222, cy);
  };
  line(outer, outerLabel, color, y1);
  line(inner, innerLabel, innerColor, y2);
  if (outer.size() > 1 || inner.size() > 1) {
    std::string nx = "next: ";
    nx += outer.size() > 1 ? std::to_string(outer[1].minutes) : "--";
    nx += " / ";
    nx += inner.size() > 1 ? std::to_string(inner[1].minutes) : "--";
    nx += " min";
    text(p, nx, &lv_font_montserrat_14, kGray, kSize / 2, oneLine ? 264 : 254);
  }
}

void boardRow(lv_obj_t* p, const Row& r, int cy, bool h24, bool compact) {
  int d = compact ? 32 : 38;
  bullet(p, r.route, d, 62, cy);
  lv_obj_t* t = text(p, clockOf(r.time, h24), &lv_font_montserrat_20, kGray, 0, cy);
  lv_obj_align(t, LV_ALIGN_LEFT_MID, 92, cy - kSize / 2);
  std::string m = r.minutes <= 0 ? "Now" : std::to_string(r.minutes) + " min";
  lv_obj_t* v = text(p, m, compact ? &lv_font_montserrat_24 : &lv_font_montserrat_28, kWhite, 0, cy);
  lv_obj_align(v, LV_ALIGN_RIGHT_MID, -44, cy - kSize / 2);
}

void viewBoard(lv_obj_t* p, const ViewModel& vm, bool h24) {
  bool grouped = vm.fav.dir == 0;
  if (!grouped) {
    const char* dir = vm.fav.dir == 'N' ? vm.northLabel.c_str() : vm.southLabel.c_str();
    text(p, dir, &lv_font_montserrat_16, kGray, kSize / 2, 82, 240);
    hline(p, 98, 250);
    if (emptyState(p, vm, 185)) return;
    size_t maxRows = vm.fav.route.empty() ? 4 : 3;
    int step = maxRows == 4 ? 46 : 54;
    int y0 = maxRows == 4 ? 124 : 132;
    for (size_t i = 0; i < std::min(maxRows, vm.rows.size()); i++)
      boardRow(p, vm.rows[i], y0 + int(i) * step, h24, false);
    return;
  }
  if (emptyState(p, vm, 175)) return;
  bool sFirst = southFirst(vm);
  struct Sec {
    const std::vector<Row>* rows;
    const std::string* label;
  } secs[2] = {{sFirst ? &vm.south : &vm.north, sFirst ? &vm.southLabel : &vm.northLabel},
               {sFirst ? &vm.north : &vm.south, sFirst ? &vm.northLabel : &vm.southLabel}};
  int y = 78;
  for (auto& s : secs) {
    text(p, *s.label, &lv_font_montserrat_16, kGray, kSize / 2, y, 240);
    if (s.rows->empty()) {
      text(p, "No trains", &lv_font_montserrat_20, kDim, kSize / 2, y + 36);
    } else {
      for (size_t i = 0; i < std::min<size_t>(2, s.rows->size()); i++)
        boardRow(p, (*s.rows)[i], y + 30 + int(i) * 40, h24, true);
    }
    y += 112;
  }
  hline(p, 180, 280);
}

// ---------------------------------------------------------------- Flighty

const uint32_t kFriend = 0x64B5FF;  // friends' flights accent

// Decoded tail images, by airline code and height. Decoded once (PNG -> LVGL
// true color + alpha), pre-scaled so redraws don't zoom; kept for the session.
constexpr int kTailFriendH = 100;  // below the friend's name
constexpr int kTailMineH = 128;    // my flights: no name label, so the tail fills the top
struct TailImg {
  lv_img_dsc_t dsc{};
  std::vector<uint8_t> px;
};
std::map<std::string, TailImg> gTails;

const lv_img_dsc_t* tailImage(app::App& app, const std::string& code, int targetH) {
  std::string key = code + "@" + std::to_string(targetH);
  auto it = gTails.find(key);
  if (it != gTails.end()) return &it->second.dsc;
  std::vector<uint8_t> png;
  if (code.empty()) return nullptr;
  if (!app.tailPng(code, png)) {
    // Tails bundled on the device (data/tails/), e.g. Alaska for the first-boot tour.
    std::string file;
    if (!app.platform().files->read("/tails/" + code + ".png", file)) return nullptr;
    png.assign(file.begin(), file.end());
  }
  unsigned char* rgba = nullptr;
  unsigned w = 0, h = 0;
  if (lodepng_decode32(&rgba, &w, &h, png.data(), png.size()) != 0 || !rgba || !w || !h) {
    if (rgba) lv_mem_free(rgba);
    return nullptr;
  }
  const int th = targetH, tw = std::max(1, int(w * targetH / h));
  const int px = LV_IMG_PX_SIZE_ALPHA_BYTE;
  TailImg& ti = gTails[key];
  ti.px.assign(size_t(tw) * th * px, 0);
  for (int y = 0; y < th; y++) {
    unsigned y0 = unsigned(y) * h / th, y1 = std::max(y0 + 1, unsigned(y + 1) * h / th);
    for (int x = 0; x < tw; x++) {
      unsigned x0 = unsigned(x) * w / tw, x1 = std::max(x0 + 1, unsigned(x + 1) * w / tw);
      // Area average, alpha-weighted so transparent edges don't darken the colors.
      uint32_t r = 0, g = 0, b = 0, a = 0, n = 0;
      for (unsigned sy = y0; sy < y1 && sy < h; sy++)
        for (unsigned sx = x0; sx < x1 && sx < w; sx++) {
          const unsigned char* q = rgba + (size_t(sy) * w + sx) * 4;
          r += q[0] * q[3];
          g += q[1] * q[3];
          b += q[2] * q[3];
          a += q[3];
          n++;
        }
      uint8_t* d = &ti.px[(size_t(y) * tw + x) * px];
      lv_color_t c = a ? lv_color_make(uint8_t(r / a), uint8_t(g / a), uint8_t(b / a)) : lv_color_black();
#if LV_COLOR_DEPTH == 32
      c.ch.alpha = uint8_t(n ? a / n : 0);
      memcpy(d, &c, 4);
#else
      memcpy(d, &c, sizeof c);
      d[px - 1] = uint8_t(n ? a / n : 0);
#endif
    }
  }
  lv_mem_free(rgba);
  ti.dsc.header.always_zero = 0;
  ti.dsc.header.w = lv_coord_t(tw);
  ti.dsc.header.h = lv_coord_t(th);
  ti.dsc.header.cf = LV_IMG_CF_TRUE_COLOR_ALPHA;
  ti.dsc.data_size = uint32_t(ti.px.size());
  ti.dsc.data = ti.px.data();
  return &ti.dsc;
}

void viewFlight(lv_obj_t* p, app::App& app, const ViewModel& vm, int64_t now) {
  const FlightPage& fp = vm.flights;
  auto centered = [&](const char* icon, uint32_t iconColor, const std::string& title, const std::string& sub) {
    text(p, "Flights", &lv_font_montserrat_16, kGray, kSize / 2, 44);
    if (icon) text(p, icon, &lv_font_montserrat_40, iconColor, kSize / 2, 142);
    text(p, title, &lv_font_montserrat_24, kWhite, kSize / 2, icon ? 196 : 170, 290);
    if (!sub.empty()) text(p, sub, &lv_font_montserrat_14, kGray, kSize / 2, icon ? 232 : 208, 260);
  };
  if (!fp.configured) {
    if (fp.helpUrl.empty()) {  // offline: nothing to scan
      centered(LV_SYMBOL_UPLOAD, kFriend, "Add your calendar", "In Customize, paste your Flighty\ncalendar link");
      return;
    }
    // QR to the how-to page, which the Puck serves on the home Wi-Fi.
    text(p, "Flights", &lv_font_montserrat_16, kGray, kSize / 2, 44);
    text(p, "Add your calendar", &lv_font_montserrat_24, kWhite, kSize / 2, 82, 290);
    lv_obj_t* frame = plain(p);
    lv_obj_set_size(frame, 128, 128);
    lv_obj_set_style_bg_color(frame, hex(kWhite), 0);
    lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(frame, 8, 0);
    at(frame, kSize / 2, 178);
    lv_obj_t* qr = lv_qrcode_create(frame, 116, hex(0x000000), hex(kWhite));
    lv_qrcode_update(qr, fp.helpUrl.data(), uint32_t(fp.helpUrl.size()));
    lv_obj_center(qr);
    text(p, "Scan for step-by-step help", &lv_font_montserrat_16, kWhite, kSize / 2, 264, 270);
    text(p, "Your phone must be on this Wi-Fi", &lv_font_montserrat_14, kGray, kSize / 2, 288, 250);
    return;
  }
  if (fp.count == 0) {
    if (vm.wifiDown && fp.status != DataStatus::Fresh && fp.status != DataStatus::Stale)
      centered(LV_SYMBOL_WIFI, kAmber, "No Wi-Fi", "Reconnecting...");
    else if (fp.status == DataStatus::Loading) centered(nullptr, 0, "Loading flights...", "");
    else if (fp.status == DataStatus::Unreachable)
      centered(LV_SYMBOL_WARNING, kAmber, "Can't load calendar", "Check the link in Customize");
    else
      centered(nullptr, 0, "No upcoming flights", fp.showFriends ? "" : "Friends' flights are hidden");
    return;
  }

  const flights::Flight& f = fp.flight;
  bool mine = f.who.empty();
  // Only a friend's flight gets a label.
  if (!mine) text(p, flights::displayName(f.who) + "'s flight", &lv_font_montserrat_16, kFriend, kSize / 2, 38, 230);

  // The tail is the centerpiece; the airline code holds its place until it downloads.
  // On my flights there's no name label, so the tail is larger and sits higher.
  const int tailH = mine ? kTailMineH : kTailFriendH;
  const int tailY = mine ? 100 : 114;  // center; both end ~164, clear of the route
  const lv_img_dsc_t* tail = fp.tailReady ? tailImage(app, fp.tail, tailH) : nullptr;
  if (tail) {
    lv_obj_t* img = lv_img_create(p);
    lv_img_set_src(img, tail);
    at(img, kSize / 2, tailY);
  } else {
    text(p, fp.tail.empty() ? std::string(LV_SYMBOL_IMAGE) : fp.tail, &lv_font_montserrat_40, 0x3A3A3A, kSize / 2,
         tailY);
  }

  // BUF ---o---> EWR, with the dot showing progress once airborne. The line fills
  // the gap between the two codes; wide codes (EWR, WWW) drop to a smaller font.
  const int cL = 92, cR = 268, cy = 196;
  const lv_font_t* codeFont = &lv_font_montserrat_40;
  lv_point_t szL, szR;
  for (const lv_font_t* fnt : {&lv_font_montserrat_40, &lv_font_montserrat_32}) {
    codeFont = fnt;
    lv_txt_get_size(&szL, f.from.c_str(), fnt, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_txt_get_size(&szR, f.to.c_str(), fnt, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if ((cR - szR.x / 2) - (cL + szL.x / 2) >= 56) break;
  }
  text(p, f.from, codeFont, kWhite, cL, cy);
  text(p, f.to, codeFont, kWhite, cR, cy);
  flights::Phase ph = flights::phase(f, now);
  float pr = flights::progress(f, now);
  uint32_t accent = ph == flights::Phase::Airborne ? kGreen : mine ? kWhite : kFriend;
  const int x0 = cL + szL.x / 2 + 14, w = std::max(16, (cR - szR.x / 2 - 16) - x0);
  lv_obj_t* track = plain(p);
  lv_obj_set_size(track, w, 2);
  lv_obj_set_style_bg_color(track, hex(0x444444), 0);
  lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
  lv_obj_align(track, LV_ALIGN_TOP_LEFT, x0, cy + 1);
  if (pr > 0) {
    lv_obj_t* fill = plain(p);
    lv_obj_set_size(fill, std::max(2, int(w * pr)), 2);
    lv_obj_set_style_bg_color(fill, hex(accent), 0);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
    lv_obj_align(fill, LV_ALIGN_TOP_LEFT, x0, cy + 1);
  }
  lv_obj_t* dot = plain(p);
  lv_obj_set_size(dot, 9, 9);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(dot, hex(accent), 0);
  lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
  at(dot, x0 + int(w * pr), cy + 2);
  text(p, LV_SYMBOL_RIGHT, &lv_font_montserrat_12, 0x888888, x0 + w + 5, cy + 2);

  // Flight number and countdown, same size.
  text(p, f.number, &lv_font_montserrat_24, kWhite, kSize / 2, 236, 260);
  uint32_t statusColor = ph == flights::Phase::Airborne ? kGreen : ph == flights::Phase::Landed ? kGray : kWhite;
  text(p, flights::statusText(f, now), &lv_font_montserrat_24, statusColor, kSize / 2, 270, 290);

  // Footer: which flight this is, unless there's a problem to show.
  if (vm.wifiDown) {
    text(p, "No Wi-Fi", &lv_font_montserrat_14, kAmber, kSize / 2, 304);
  } else if (fp.status == DataStatus::Stale) {
    text(p, "Updated " + std::to_string(fp.ageS / 3600) + " h ago", &lv_font_montserrat_14, kAmber, kSize / 2, 304);
  } else if (fp.count > 1) {
    text(p, std::to_string(fp.index + 1) + " / " + std::to_string(fp.count), &lv_font_montserrat_14, kGray, kSize / 2,
         304);
  }
}

// ---------------------------------------------------------------- Weather

const uint32_t kSun = 0xFFC83D, kMoon = 0xE6E4F0, kCloud = 0xE8EDF2, kCloudDark = 0x8E98A3, kRain = 0x4DA3FF,
               kBolt = 0xFFD23F, kFogC = 0x8E98A3;

lv_obj_t* disc(lv_obj_t* p, int d, uint32_t color, int cx, int cy) {
  lv_obj_t* o = plain(p);
  lv_obj_set_size(o, d, d);
  lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(o, hex(color), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  at(o, cx, cy);
  return o;
}

void freePoints(lv_event_t* e) { lv_mem_free(lv_event_get_user_data(e)); }

// Polyline in screen coordinates (lv_line keeps a pointer to the points, so they
// live in LVGL memory and are freed with the object).
lv_obj_t* polyline(lv_obj_t* p, std::initializer_list<lv_point_t> pts, int width, uint32_t color) {
  auto* buf = static_cast<lv_point_t*>(lv_mem_alloc(sizeof(lv_point_t) * pts.size()));
  size_t i = 0;
  for (auto& pt : pts) buf[i++] = pt;
  lv_obj_t* l = lv_line_create(p);
  lv_line_set_points(l, buf, uint16_t(pts.size()));
  lv_obj_add_event_cb(l, freePoints, LV_EVENT_DELETE, buf);
  lv_obj_set_style_line_width(l, lv_coord_t(width), 0);
  lv_obj_set_style_line_color(l, hex(color), 0);
  lv_obj_set_style_line_rounded(l, true, 0);
  lv_obj_align(l, LV_ALIGN_TOP_LEFT, 0, 0);
  return l;
}

lv_point_t pt(double x, double y) { return {lv_coord_t(lround(x)), lv_coord_t(lround(y))}; }

// Cloud of width w centered at (cx, cy): a rounded base plus two puffs.
void cloud(lv_obj_t* p, double cx, double cy, double w, uint32_t color) {
  int bh = int(w * 0.36);
  lv_obj_t* base = plain(p);
  lv_obj_set_size(base, int(w), bh);
  lv_obj_set_style_radius(base, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(base, hex(color), 0);
  lv_obj_set_style_bg_opa(base, LV_OPA_COVER, 0);
  at(base, int(cx), int(cy + w * 0.08));
  disc(p, int(w * 0.52), color, int(cx + w * 0.08), int(cy - w * 0.1));
  disc(p, int(w * 0.36), color, int(cx - w * 0.2), int(cy - w * 0.02));
}

void sunOrMoon(lv_obj_t* p, bool day, double cx, double cy, double s) {
  if (day) {
    int w = std::max(2, int(s / 22));
    for (int k = 0; k < 8; k++) {
      double a = k * M_PI / 4;
      polyline(p, {pt(cx + cos(a) * s * 0.34, cy + sin(a) * s * 0.34), pt(cx + cos(a) * s * 0.47, cy + sin(a) * s * 0.47)},
               w, kSun);
    }
    disc(p, int(s * 0.5), kSun, int(cx), int(cy));
  } else {  // crescent: a lit disc with a black disc over it
    disc(p, int(s * 0.56), kMoon, int(cx), int(cy));
    disc(p, int(s * 0.48), 0x000000, int(cx + s * 0.2), int(cy - s * 0.13));
  }
}

// Weather icon drawn from shapes, `s` px square, centered at (cx, cy).
void wxIcon(lv_obj_t* p, weather::Icon ic, bool day, int s, int cx, int cy) {
  using weather::Icon;
  double w = s * 0.78;  // cloud width
  switch (ic) {
    case Icon::Clear:
      sunOrMoon(p, day, cx, cy, s);
      return;
    case Icon::PartlyCloudy:
      sunOrMoon(p, day, cx - s * 0.14, cy - s * 0.14, s * 0.78);
      cloud(p, cx + s * 0.06, cy + s * 0.12, w * 0.9, kCloud);
      return;
    case Icon::Cloudy:
      cloud(p, cx + s * 0.12, cy - s * 0.12, w * 0.8, kCloudDark);
      cloud(p, cx - s * 0.04, cy + s * 0.08, w, kCloud);
      return;
    case Icon::Fog:
      cloud(p, cx, cy - s * 0.12, w, kCloudDark);
      for (int k = 0; k < 3; k++) {
        double y = cy + s * (0.16 + 0.12 * k), x0 = cx - s * (0.36 - 0.06 * (k % 2)), x1 = cx + s * (0.32 + 0.04 * (k % 2));
        polyline(p, {pt(x0, y), pt(x1, y)}, std::max(2, s / 18), kFogC);
      }
      return;
    case Icon::Drizzle:
    case Icon::Rain: {
      bool heavy = ic == Icon::Rain;
      cloud(p, cx, cy - s * 0.14, w, heavy ? kCloudDark : kCloud);
      int n = heavy ? 4 : 3;
      for (int k = 0; k < n; k++) {
        double x = cx + s * (-0.24 + 0.48 * k / (n - 1)), y = cy + s * 0.2;
        double len = s * (heavy ? 0.2 : 0.12);
        polyline(p, {pt(x + len * 0.3, y), pt(x - len * 0.2, y + len)}, std::max(2, s / (heavy ? 18 : 24)), kRain);
      }
      return;
    }
    case Icon::Snow:
      cloud(p, cx, cy - s * 0.14, w, kCloud);
      for (int k = 0; k < 5; k++) {
        double x = cx + s * (-0.26 + 0.13 * k), y = cy + s * (k % 2 ? 0.3 : 0.22);
        disc(p, std::max(4, s / 11), 0xFFFFFF, int(x), int(y));
      }
      return;
    case Icon::Thunder:
      cloud(p, cx, cy - s * 0.14, w, kCloudDark);
      polyline(p,
               {pt(cx + s * 0.04, cy + s * 0.06), pt(cx - s * 0.08, cy + s * 0.26), pt(cx + s * 0.04, cy + s * 0.26),
                pt(cx - s * 0.08, cy + s * 0.46)},
               std::max(3, s / 14), kBolt);
      return;
  }
}

// Small drawn degree ring (the built-in fonts have no "°").
void degreeRing(lv_obj_t* p, int d, uint32_t color, int cx, int cy) {
  lv_obj_t* o = plain(p);
  lv_obj_set_size(o, d, d);
  lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(o, std::max(1, d / 4), 0);
  lv_obj_set_style_border_color(o, hex(color), 0);
  lv_obj_set_style_border_opa(o, LV_OPA_COVER, 0);
  at(o, cx, cy);
}

// One line of text segments laid out centered on cx; `deg` segments get a degree ring.
struct Seg {
  std::string text;
  bool deg = false;
  uint32_t color = 0xFFFFFF;
};
void richLine(lv_obj_t* p, const std::vector<Seg>& segs, const lv_font_t* f, int cx, int cy) {
  int ring = std::max(4, int(f->line_height * 0.24)), gapR = ring + 3;
  std::vector<int> widths;
  int total = 0;
  for (auto& sg : segs) {
    lv_point_t sz;
    lv_txt_get_size(&sz, sg.text.c_str(), f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int w = sz.x + (sg.deg ? gapR : 0);
    widths.push_back(w);
    total += w;
  }
  int x = cx - total / 2;
  for (size_t i = 0; i < segs.size(); i++) {
    lv_obj_t* l = lv_label_create(p);
    lv_label_set_text(l, segs[i].text.c_str());
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, hex(segs[i].color), 0);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, x, cy - f->line_height / 2);
    if (segs[i].deg) {
      lv_point_t sz;
      lv_txt_get_size(&sz, segs[i].text.c_str(), f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
      degreeRing(p, ring, segs[i].color, x + sz.x + 1 + ring / 2, cy - f->line_height / 2 + f->base_line / 2 + ring / 2);
    }
    x += widths[i];
  }
}

std::string deg(float t) { return std::to_string(int(lround(t))); }

void viewWeather(lv_obj_t* p, const ViewModel& vm, int64_t now) {
  const app::WeatherPage& wp = vm.weather;
  if (wp.status == DataStatus::Loading || wp.status == DataStatus::Unreachable) {
    text(p, wp.place, &lv_font_montserrat_16, kGray, kSize / 2, 44, 240);
    if (vm.wifiDown) {
      text(p, LV_SYMBOL_WIFI, &lv_font_montserrat_40, kAmber, kSize / 2, 150);
      text(p, "No Wi-Fi", &lv_font_montserrat_24, kWhite, kSize / 2, 196);
    } else if (wp.status == DataStatus::Loading) {
      text(p, "Loading weather...", &lv_font_montserrat_20, kGray, kSize / 2, 175);
    } else {
      text(p, LV_SYMBOL_WARNING, &lv_font_montserrat_40, kAmber, kSize / 2, 150);
      text(p, "Can't load weather", &lv_font_montserrat_20, kWhite, kSize / 2, 196);
      text(p, "Retrying...", &lv_font_montserrat_14, kGray, kSize / 2, 224);
    }
    return;
  }
  const weather::Forecast& fc = wp.fc;
  const weather::Day* today = fc.days.empty() ? nullptr : &fc.days[0];

  if (wp.view == app::WeatherView::Current) {
    text(p, wp.place, &lv_font_montserrat_16, kGray, kSize / 2, 42, 230);
    wxIcon(p, weather::iconFor(fc.now.code), fc.now.isDay, 128, 118, 136);
    // Big temperature with a drawn degree ring.
    std::string t = deg(fc.now.temp);
    const int zoom = 420;
    lv_point_t sz;
    lv_txt_get_size(&sz, t.c_str(), &lv_font_montserrat_48, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int tw = (sz.x + 4) * zoom / 256, th = sz.y * zoom / 256;
    int tcx = 252;
    big(p, t, zoom, kWhite, tcx, 132);
    degreeRing(p, 14, kWhite, tcx + tw / 2 + 8, 132 - th / 2 + 18);
    text(p, weather::describe(fc.now.code), &lv_font_montserrat_24, kWhite, kSize / 2, 222, 290);
    std::vector<Seg> line2 = {{"Feels ", false, kGray}, {deg(fc.now.feels), true, kGray}};
    if (today) {
      line2.push_back({"    H ", false, kGray});
      line2.push_back({deg(today->hi), true, kGray});
      line2.push_back({"  L ", false, kGray});
      line2.push_back({deg(today->lo), true, kGray});
    }
    richLine(p, line2, &lv_font_montserrat_16, kSize / 2, 254);
    std::string extra = "Wind " + deg(fc.now.wind) + (wp.fahrenheit ? " mph" : " km/h") + "    Humidity " +
                        std::to_string(fc.now.humidity) + "%";
    if (today && today->precipProb >= 20) extra = "Rain " + std::to_string(today->precipProb) + "%    " + extra.substr(0, extra.find("    "));
    text(p, extra, &lv_font_montserrat_14, 0x7A7A7A, kSize / 2, 280, 270);
  } else if (wp.view == app::WeatherView::Hourly) {
    text(p, "Hourly", &lv_font_montserrat_20, kWhite, kSize / 2, 54);
    auto hours = weather::nextHours(fc, now, 6);
    int n = int(hours.size());
    for (int i = 0; i < n; i++) {
      const weather::Hour& h = hours[size_t(i)];
      int x = kSize / 2 + int((i - (n - 1) / 2.0) * 50);
      text(p, weather::hourLabel(fc, h, now, vm.clock24), &lv_font_montserrat_14, i == 0 ? kWhite : kGray, x, 112);
      wxIcon(p, weather::iconFor(h.code), h.isDay, 42, x, 152);
      richLine(p, {{deg(h.temp), true, kWhite}}, &lv_font_montserrat_24, x + 3, 198);
      if (h.precipProb >= 10) text(p, std::to_string(h.precipProb) + "%", &lv_font_montserrat_14, kRain, x, 228);
    }
    // Temperature trend: a line through the hourly temps.
    if (n >= 2) {
      float lo = hours[0].temp, hi = hours[0].temp;
      for (auto& h : hours) lo = std::min(lo, h.temp), hi = std::max(hi, h.temp);
      float span = std::max(1.0f, hi - lo);
      auto* buf = static_cast<lv_point_t*>(lv_mem_alloc(sizeof(lv_point_t) * size_t(n)));
      for (int i = 0; i < n; i++) {
        int x = kSize / 2 + int((i - (n - 1) / 2.0) * 50);
        buf[i] = {lv_coord_t(x), lv_coord_t(282 - int((hours[size_t(i)].temp - lo) / span * 26))};
      }
      lv_obj_t* l = lv_line_create(p);
      lv_line_set_points(l, buf, uint16_t(n));
      lv_obj_add_event_cb(l, freePoints, LV_EVENT_DELETE, buf);
      lv_obj_set_style_line_width(l, 3, 0);
      lv_obj_set_style_line_color(l, hex(kSun), 0);
      lv_obj_set_style_line_rounded(l, true, 0);
      lv_obj_align(l, LV_ALIGN_TOP_LEFT, 0, 0);
      for (int i = 0; i < n; i++) disc(p, 7, kSun, buf[i].x, buf[i].y);
    }
  } else {
    text(p, "3-Day Forecast", &lv_font_montserrat_20, kWhite, kSize / 2, 54);
    size_t n = std::min<size_t>(3, fc.days.size());
    float lo = 1e9f, hi = -1e9f;
    for (size_t i = 0; i < n; i++) lo = std::min(lo, fc.days[i].lo), hi = std::max(hi, fc.days[i].hi);
    float span = std::max(1.0f, hi - lo);
    for (size_t i = 0; i < n; i++) {
      const weather::Day& d = fc.days[i];
      int y = 116 + int(i) * 64;
      lv_obj_t* name = text(p, weather::dayLabel(fc, d, now), &lv_font_montserrat_20, kWhite, 0, y);
      lv_obj_align(name, LV_ALIGN_LEFT_MID, 36, y - kSize / 2);
      wxIcon(p, weather::iconFor(d.code), true, 44, 140, y - (d.precipProb >= 20 ? 6 : 0));
      if (d.precipProb >= 20) text(p, std::to_string(d.precipProb) + "%", &lv_font_montserrat_12, kRain, 140, y + 22);
      richLine(p, {{deg(d.lo), true, kGray}}, &lv_font_montserrat_20, 196, y);
      // Range bar: where this day's low..high sits within the 3 days' span.
      const int bx = 220, bw = 64;
      lv_obj_t* track = plain(p);
      lv_obj_set_size(track, bw, 6);
      lv_obj_set_style_radius(track, 3, 0);
      lv_obj_set_style_bg_color(track, hex(0x2A2A2A), 0);
      lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
      lv_obj_align(track, LV_ALIGN_TOP_LEFT, bx, y - 3);
      int x0 = bx + int((d.lo - lo) / span * bw), x1 = bx + int((d.hi - lo) / span * bw);
      lv_obj_t* fill = plain(p);
      lv_obj_set_size(fill, std::max(6, x1 - x0), 6);
      lv_obj_set_style_radius(fill, 3, 0);
      lv_obj_set_style_bg_color(fill, hex(0x5AB0FF), 0);
      lv_obj_set_style_bg_grad_color(fill, hex(0xFFB347), 0);
      lv_obj_set_style_bg_grad_dir(fill, LV_GRAD_DIR_HOR, 0);
      lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
      lv_obj_align(fill, LV_ALIGN_TOP_LEFT, x0, y - 3);
      richLine(p, {{deg(d.hi), true, kWhite}}, &lv_font_montserrat_20, 312, y);
    }
  }

  if (vm.wifiDown) text(p, "No Wi-Fi", &lv_font_montserrat_14, kAmber, kSize / 2, 304);
  else if (wp.status == DataStatus::Stale)
    text(p, "Updated " + std::to_string(wp.ageS / 60) + " min ago", &lv_font_montserrat_14, kAmber, kSize / 2, 304);
}

// ---------------------------------------------------------------- callbacks

Ui* uiOf(lv_event_t* e) { return static_cast<Ui*>(lv_event_get_user_data(e)); }

void onMainEvent(lv_event_t* e) { uiOf(e)->onMainPointer(int(lv_event_get_code(e))); }
void onPhone(lv_event_t* e) { uiOf(e)->app().startPhoneSession(); }
void onClose(lv_event_t* e) { uiOf(e)->app().closeMenu(); }
void onRestart(lv_event_t* e) { uiOf(e)->app().restart(); }
void onDone(lv_event_t* e) { uiOf(e)->app().endPhoneSession(); }
void onResetWifi(lv_event_t* e) {
  Ui* ui = uiOf(e);
  if (ui->resetConfirm == 0) {
    ui->resetConfirm = 1;
    lv_obj_t* l = lv_obj_get_child(lv_event_get_target(e), 0);
    lv_label_set_text(l, "Tap again to reset");
    lv_obj_set_style_text_color(l, hex(kRed), 0);
  } else {
    ui->app().resetWifi();
  }
}
void onBrightness(lv_event_t* e) {
  lv_obj_t* s = lv_event_get_target(e);
  uiOf(e)->app().setBrightness(int(lv_slider_get_value(s)));
}
void onToggleQr(lv_event_t* e) {
  Ui* ui = uiOf(e);
  if (!ui->app().sessionUsesHotspot()) {  // home-network link didn't work: use the hotspot
    ui->app().useSessionHotspot();
    return;
  }
  ui->showUrlQr = !ui->showUrlQr;
  // Force a rebuild of the phone-settings screen.
  ui->app().touchSession();
  lv_obj_t* scr = lv_obj_get_screen(lv_event_get_target(e));
  lv_obj_set_user_data(scr, reinterpret_cast<void*>(1));
}

void readCb(lv_indev_drv_t* drv, lv_indev_data_t* data) {
  Ui* ui = static_cast<Ui*>(drv->user_data);
  bool pressed = false;
  int x = 0, y = 0;
  ui->readPointer(pressed, x, y);
  data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  data->point.x = lv_coord_t(x);
  data->point.y = lv_coord_t(y);
}

lv_indev_drv_t gIndevDrv;

}  // namespace

// ---------------------------------------------------------------- Ui

void Ui::begin(PointerReader reader) {
  reader_ = std::move(reader);
  lv_indev_drv_init(&gIndevDrv);
  gIndevDrv.type = LV_INDEV_TYPE_POINTER;
  gIndevDrv.read_cb = readCb;
  gIndevDrv.user_data = this;
  lv_indev_drv_register(&gIndevDrv);
  rebuild();
}

void Ui::readPointer(bool& pressed, int& x, int& y) {
  reader_(pressed, x, y);
  // Touch controllers report no coordinates on release; LVGL needs the release
  // point to land on the pressed button, so repeat the last pressed position.
  if (pressed) {
    lastX_ = x;
    lastY_ = y;
  } else {
    x = lastX_;
    y = lastY_;
  }
  if (pressed && !wasPressed_) app_.onAnyTouch();
  wasPressed_ = pressed;
}

void Ui::onMainPointer(int code) {
  lv_indev_t* indev = lv_indev_get_act();
  if (!indev) return;
  lv_point_t p;
  lv_indev_get_point(indev, &p);
  bool pressed;
  if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) pressed = true;
  else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) pressed = false;
  else return;
  app::Gesture g = gestures_.update(pressed, p.x, p.y, lv_tick_get());
  if (g == app::Gesture::None) return;
  // Don't let the finger that opened the menu click a menu button on release.
  if (g == app::Gesture::LongPress) lv_indev_wait_release(indev);
  if (introActive_) introGesture(g);  // handled in update(), outside this event
  else app_.onGesture(g);
}

void Ui::update() {
  if (introActive_) {
    if (app_.screen() == Screen::FirstBoot) {
      shownRev_ = app_.revision();  // the intro owns the screen; setup rebuilds wait
      introStep();
      return;
    }
    introActive_ = false;  // left setup mid-intro (e.g. Wi-Fi joined from the phone)
    shownRev_ = app_.revision() - 1;
  }
  uint32_t rev = app_.revision();
  lv_obj_t* scr = lv_scr_act();
  bool qrToggled = scr && lv_obj_get_user_data(scr) == reinterpret_cast<void*>(1);
  // LVGL 8.4 crashes if a screen load starts while another is still animating
  // (e.g. a tail image arrives mid cross-fade), so let the transition finish first.
  bool animating = lv_disp_get_default() && lv_disp_get_default()->scr_to_load != nullptr;
  if ((rev != shownRev_ || qrToggled) && !animating) {
    shownRev_ = rev;
    rebuild();
    return;
  }
  uint32_t now = lv_tick_get();
  if (now - lastRefreshMs_ >= 500) {
    lastRefreshMs_ = now;
    if (shownScreen_ == Screen::Main) fillMainContent();
  }
}

void Ui::rebuild() {
  Screen s = app_.screen();
  int nav = app_.lastNav();
  bool mainToMain = s == Screen::Main && shownScreen_ == Screen::Main;
  bool slide = mainToMain && nav != 0;  // swipe: next/previous app slides in
  if (s != Screen::Menu) resetConfirm = 0;
  if (s != Screen::PhoneSettings) showUrlQr = false;
  content_ = nullptr;
  contentSig_.clear();
  gestures_.reset();
  if (s == Screen::FirstBoot && !introChecked_) {
    introChecked_ = true;
    std::string seen;
    introActive_ = !app_.platform().storage->get("intro_seen", seen);
  }
  lv_obj_t* scr = buildScreen(s);
  shownScreen_ = s;
  // Tap (next favorite / flight) cross-fades within the app.
  lv_scr_load_anim_t anim = slide      ? (nav > 0 ? LV_SCR_LOAD_ANIM_MOVE_LEFT : LV_SCR_LOAD_ANIM_MOVE_RIGHT)
                            : mainToMain ? LV_SCR_LOAD_ANIM_FADE_ON
                                         : LV_SCR_LOAD_ANIM_NONE;
  uint32_t ms = slide ? 260 : mainToMain ? 160 : 0;
  if (fadeNext_) {
    fadeNext_ = false;
    anim = LV_SCR_LOAD_ANIM_FADE_ON;
    ms = 400;
  }
  lv_scr_load_anim(scr, anim, ms, 0, true);
  if (s == Screen::Main) {
    ViewModel vm = app_.viewModel();
    updateDots(vm.appCount, vm.appIndex);  // one dot per app
  } else {
    updateDots(0, 0);
  }
}

// Page dots (one per app) live on LVGL's top layer, above every screen, so they
// stay in place while apps slide in and out; only the active dot changes.
void Ui::updateDots(int count, int index) {
  if (!dots_) {
    dots_ = plain(lv_layer_top());
    lv_obj_set_size(dots_, kSize, 20);
    at(dots_, kSize / 2, 326);
  }
  if (count == dotsCount_ && index == dotsIndex_) return;
  dotsCount_ = count;
  dotsIndex_ = index;
  lv_obj_clean(dots_);
  if (count < 2) return;
  const int gap = 14;
  int x0 = kSize / 2 - (count - 1) * gap / 2;
  for (int i = 0; i < count; i++) {
    lv_obj_t* d = plain(dots_);
    lv_obj_set_size(d, 7, 7);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(d, hex(i == index ? kWhite : 0x4A4A4A), 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_align(d, LV_ALIGN_LEFT_MID, x0 + i * gap - 3, 0);
  }
}

lv_obj_t* Ui::buildScreen(Screen s) {
  lv_obj_t* scr = newScreen();
  switch (s) {
    case Screen::Main: buildMain(scr); break;
    case Screen::Menu: buildMenu(scr); break;
    case Screen::PhoneSettings: buildPhoneSettings(scr); break;
    case Screen::FirstBoot: buildFirstBoot(scr); break;
    case Screen::WifiResult: buildWifiResult(scr); break;
    case Screen::Message: buildMessage(scr); break;
  }
  return scr;
}

void Ui::buildMain(lv_obj_t* scr) {
  lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(scr, onMainEvent, LV_EVENT_ALL, this);
  content_ = plain(scr);
  lv_obj_set_size(content_, kSize, kSize);
  fillMainContent();
}

void Ui::fillMainContent() {
  if (!content_) return;
  ViewModel vm = app_.viewModel();
  int64_t now = app_.platform().system->epochNow();
  bool h24 = vm.clock24;

  if (vm.app == app::kAppWeather) {
    const app::WeatherPage& wp = vm.weather;
    std::string sig = std::string("W") + char('0' + int(wp.view)) + char('0' + int(wp.status)) +
                      (vm.wifiDown ? "w" : "") + (h24 ? "24" : "") + std::to_string(now / 60) + wp.place +
                      (wp.fc.hours.empty() ? "" : std::to_string(wp.fc.hours[0].time)) +
                      (wp.status == DataStatus::Fresh || wp.status == DataStatus::Stale
                           ? std::to_string(int(lround(wp.fc.now.temp * 10))) + "/" + std::to_string(wp.fc.now.code)
                           : "");
    if (sig == contentSig_) return;
    contentSig_ = sig;
    lv_obj_clean(content_);
    viewWeather(content_, vm, now);
    return;
  }

  if (vm.app == app::kAppFlighty) {
    const FlightPage& fp = vm.flights;
    std::string sig = std::string("F") + char('0' + int(fp.status)) + (fp.configured ? "c" : fp.helpUrl) +
                      (fp.tailReady ? "t" : "") +
                      (vm.wifiDown ? "w" : "") + std::to_string(fp.index) + "/" + std::to_string(fp.count) +
                      fp.flight.uid + (h24 ? "24" : "") + std::to_string(now / 60) +
                      (fp.status == DataStatus::Stale ? std::to_string(fp.ageS / 3600) : "");
    if (sig == contentSig_) return;
    contentSig_ = sig;
    lv_obj_clean(content_);
    viewFlight(content_, app_, vm, now);
    return;
  }

  // Rebuild only when something visible changed.
  std::string sig = vm.clock + vm.ampm + char('0' + int(vm.view)) + char('0' + int(vm.status)) +
                    (vm.wifiDown ? "w" : "") + std::to_string(vm.favIndex) + "/" + std::to_string(vm.favCount) +
                    (vm.status == DataStatus::Stale ? std::to_string(vm.ageS / 60) : "");
  for (size_t i = 0; i < std::min<size_t>(vm.rows.size(), 8); i++)
    sig += vm.rows[i].route + vm.rows[i].dir + std::to_string(vm.rows[i].minutes) + ",";
  if (vm.view == View::CountdownRing) sig += std::to_string(now / 5);  // ring moves smoothly-ish
  if (sig == contentSig_) return;
  contentSig_ = sig;

  lv_obj_t* p = content_;
  lv_obj_clean(p);

  // Header: clock + station.
  std::string clock = vm.clock + (vm.ampm.empty() ? "" : " " + vm.ampm);
  int hy = vm.view == View::CountdownRing ? 12 : 0;  // clear the ring(s)
  text(p, clock, &lv_font_montserrat_16, kGray, kSize / 2, 30 + hy);
  text(p, vm.stationName, &lv_font_montserrat_20, kWhite, kSize / 2, 54 + hy, 230);

  switch (vm.view) {
    case View::BigBullet: viewBigBullet(p, vm); break;
    case View::CountdownRing:
      if (vm.fav.dir) viewRingSingle(p, vm, now);
      else viewRingDual(p, vm, now);
      break;
    case View::DepartureBoard: viewBoard(p, vm, h24); break;
  }

  // Footer: data freshness / Wi-Fi, else walk time and which favorite this is.
  std::string status;
  uint32_t statusColor = kGray;
  if (vm.wifiDown && !vm.rows.empty()) {
    status = "No Wi-Fi - " + ageText(vm.ageS);
    statusColor = kAmber;
  } else if (vm.status == DataStatus::Stale) {
    status = ageText(vm.ageS);
    statusColor = kAmber;
  } else {
    if (vm.fav.walkMin > 0 && !vm.rows.empty()) status = std::to_string(vm.fav.walkMin) + " min walk";
    if (vm.favCount > 1) {
      if (!status.empty()) status += "   ";
      status += std::to_string(vm.favIndex + 1) + " / " + std::to_string(vm.favCount);
    }
  }
  if (!status.empty()) text(p, status, &lv_font_montserrat_14, statusColor, kSize / 2, 302, 250);

}

void Ui::buildMenu(lv_obj_t* scr) {
  text(scr, "Settings", &lv_font_montserrat_20, kWhite, kSize / 2, 38);
  button(scr, LV_SYMBOL_EDIT "  Customize", kSize / 2, 82, 230, 42, onPhone, this);
  text(scr, LV_SYMBOL_IMAGE "  Brightness", &lv_font_montserrat_14, kGray, kSize / 2, 122);
  lv_obj_t* s = lv_slider_create(scr);
  lv_obj_set_width(s, 200);
  at(s, kSize / 2, 146);
  lv_slider_set_range(s, 5, 100);
  lv_slider_set_value(s, app_.settings().brightness, LV_ANIM_OFF);
  lv_obj_set_style_bg_color(s, hex(0x333333), LV_PART_MAIN);
  lv_obj_set_style_bg_color(s, hex(kWhite), LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(s, hex(kWhite), LV_PART_KNOB);
  lv_obj_add_event_cb(s, onBrightness, LV_EVENT_VALUE_CHANGED, this);
  button(scr, LV_SYMBOL_REFRESH "  Reset Wi-Fi", kSize / 2, 188, 230, 42, onResetWifi, this);
  button(scr, LV_SYMBOL_POWER "  Restart", kSize / 2, 238, 230, 42, onRestart, this);
  button(scr, LV_SYMBOL_CLOSE "  Close", kSize / 2, 290, 140, 42, onClose, this, kGray);
}

void Ui::buildPhoneSettings(lv_obj_t* scr) {
  platform::HotspotInfo h = app_.hotspot();
  std::string home = app_.sessionHomeUrl();
  text(scr, "Customize", &lv_font_montserrat_20, kWhite, kSize / 2, 36);
  std::string payload, line1, line2;
  if (!home.empty()) {  // phone opens it over the home Wi-Fi; the link carries the session key
    payload = home;
    line1 = "Scan with your phone's camera";
    line2 = "Phone must be on the same Wi-Fi.\nWon't open? Tap the code.";
  } else if (h.simulated) {
    payload = h.url;
    line1 = h.url;
    line2 = "Simulated hotspot " + h.ssid;
  } else if (showUrlQr) {
    payload = "http://192.168.4.1";
    line1 = "Then open 192.168.4.1";
    line2 = "Tap code for Wi-Fi";
  } else {
    payload = "WIFI:T:WPA;S:" + wifiQrEscape(h.ssid) + ";P:" + wifiQrEscape(h.password) + ";;";
    line1 = h.ssid + "   " + h.password;
    line2 = "Scan to join - tap for link";
  }
  lv_obj_t* frame = plain(scr);
  lv_obj_set_size(frame, 160, 160);
  lv_obj_set_style_bg_color(frame, hex(kWhite), 0);
  lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(frame, 10, 0);
  at(frame, kSize / 2, 142);
  lv_obj_t* qr = lv_qrcode_create(frame, 144, hex(0x000000), hex(kWhite));
  lv_qrcode_update(qr, payload.data(), uint32_t(payload.size()));
  lv_obj_center(qr);
  if (!home.empty() || !h.simulated) {
    lv_obj_add_flag(frame, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(frame, onToggleQr, LV_EVENT_CLICKED, this);
  }
  text(scr, line1, &lv_font_montserrat_16, kWhite, kSize / 2, 238, 290);
  text(scr, line2, &lv_font_montserrat_12, kGray, kSize / 2, 260, 260);
  button(scr, "Done", kSize / 2, 300, 120, 40, onDone, this);
}

void Ui::buildFirstBoot(lv_obj_t* scr) {
  if (introActive_) {
    buildIntro(scr);
    return;
  }
  platform::HotspotInfo h = app_.hotspot();
  std::string ssid = h.ssid.empty() ? DEVICE_SETUP_SSID : h.ssid;
  text(scr, "Happy Birthday\nAmaan!", &lv_font_montserrat_28, 0x34D17A, kSize / 2, 64);
  text(scr, "Scan the QR Code and connect to Wi-Fi", &lv_font_montserrat_14, kGray, kSize / 2, 114, 290);
  std::string payload = h.simulated ? h.url : "WIFI:T:nopass;S:" + wifiQrEscape(ssid) + ";;";
  lv_obj_t* frame = plain(scr);
  lv_obj_set_size(frame, 116, 116);
  lv_obj_set_style_bg_color(frame, hex(kWhite), 0);
  lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(frame, 8, 0);
  at(frame, kSize / 2, 190);
  lv_obj_t* qr = lv_qrcode_create(frame, 104, hex(0x000000), hex(kWhite));
  lv_qrcode_update(qr, payload.data(), uint32_t(payload.size()));
  lv_obj_center(qr);
  text(scr, ssid, &lv_font_montserrat_20, kWhite, kSize / 2, 268, 280);
  // In case the phone doesn't open the setup page by itself.
  text(scr, "or open " + hostOf(h.url), &lv_font_montserrat_16, kGray, kSize / 2, 294, 260);
}

void Ui::buildWifiResult(lv_obj_t* scr) {
  bool done = false, ok = false;
  std::string msg = app_.wifiResultText(&done, &ok);
  if (!done) {
    lv_obj_t* sp = lv_spinner_create(scr, 1000, 60);
    lv_obj_set_size(sp, 70, 70);
    lv_obj_set_style_arc_color(sp, hex(kWhite), LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, hex(0x333333), LV_PART_MAIN);
    at(sp, kSize / 2, 130);
  } else {
    text(scr, ok ? LV_SYMBOL_OK : LV_SYMBOL_CLOSE, &lv_font_montserrat_48, ok ? kGreen : kRed, kSize / 2, 130);
  }
  text(scr, msg, &lv_font_montserrat_20, kWhite, kSize / 2, 220, 280);
}

void Ui::buildMessage(lv_obj_t* scr) {
  text(scr, app_.message(), &lv_font_montserrat_24, kWhite, kSize / 2, kSize / 2, 280);
}

#include "ui/intro.inc"

}  // namespace ui
