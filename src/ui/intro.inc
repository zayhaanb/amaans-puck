// First-boot intro + interactive tour. Included by ui.cpp inside namespace ui, so it
// shares that file's drawing helpers and the real app views.
//
// Plays once: on the very first boot and again after a factory reset (the
// "intro_seen" key is erased with the rest of storage). "Reset Wi-Fi" skips it.
//   0. a pulsing power button waits for a tap, so the intro doesn't play to an empty room
//   1. "YA HULLO!" types out in pixel letters
//   2. an 8-bit gift drops in; a little 8-bit hero walks in under it
//   3. an "A" button appears; pressing it makes him jump and bonk the gift
//   4. the gift opens in an iris wipe: "HAPPY BIRTHDAY AMAAN!" + confetti
//   5. a tour of each app on sample data (tap / swipe / hold, like the real thing)
//   6. the normal Wi-Fi setup screen (QR code)
// A long press anywhere (except on the power button or where the tour asks for one) skips to step 6.
// The hero is an original sprite (not a copy of any game character). The sample flights
// use the Alaska tail bundled in data/tails/ (no Wi-Fi yet during the tour).

namespace {

// ---------------------------------------------------------------- pixel drawing

// 5x7 pixel font: just the letters the intro needs.
const char* glyph(char c) {
  switch (c) {
    case 'A': return ".###." "#...#" "#...#" "#####" "#...#" "#...#" "#...#";
    case 'B': return "####." "#...#" "#...#" "####." "#...#" "#...#" "####.";
    case 'D': return "####." "#...#" "#...#" "#...#" "#...#" "#...#" "####.";
    case 'H': return "#...#" "#...#" "#...#" "#####" "#...#" "#...#" "#...#";
    case 'I': return "#####" "..#.." "..#.." "..#.." "..#.." "..#.." "#####";
    case 'L': return "#...." "#...." "#...." "#...." "#...." "#...." "#####";
    case 'M': return "#...#" "##.##" "#.#.#" "#.#.#" "#...#" "#...#" "#...#";
    case 'N': return "#...#" "##..#" "#.#.#" "#..##" "#...#" "#...#" "#...#";
    case 'O': return ".###." "#...#" "#...#" "#...#" "#...#" "#...#" ".###.";
    case 'P': return "####." "#...#" "#...#" "####." "#...." "#...." "#....";
    case 'R': return "####." "#...#" "#...#" "####." "#.#.." "#..#." "#...#";
    case 'T': return "#####" "..#.." "..#.." "..#.." "..#.." "..#.." "..#..";
    case 'U': return "#...#" "#...#" "#...#" "#...#" "#...#" "#...#" ".###.";
    case 'Y': return "#...#" "#...#" ".#.#." "..#.." "..#.." "..#.." "..#..";
    case '!': return "..#.." "..#.." "..#.." "..#.." "..#.." "....." "..#..";
  }
  return "....." "....." "....." "....." "....." "....." ".....";
}

struct Pal {
  char c;
  uint32_t rgb;
};

// Pixel art -> canvas, scaled up with nearest-neighbour zoom around its top-left
// corner, so it covers (x, y)..(x + w*scale, y + h*scale) once placed with set_pos.
lv_obj_t* pixelArt(lv_obj_t* parent, const std::vector<std::string>& rows, const std::vector<Pal>& pal,
                   int scale) {
  int h = int(rows.size()), w = h ? int(rows[0].size()) : 1;
  void* buf = lv_mem_alloc(LV_CANVAS_BUF_SIZE_TRUE_COLOR_ALPHA(w, h));
  lv_obj_t* c = lv_canvas_create(parent);
  lv_canvas_set_buffer(c, buf, w, h, LV_IMG_CF_TRUE_COLOR_ALPHA);
  lv_canvas_fill_bg(c, lv_color_black(), LV_OPA_TRANSP);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w && x < int(rows[y].size()); x++)
      for (const Pal& p : pal)
        if (p.c == rows[y][x]) {
          lv_canvas_set_px_color(c, x, y, hex(p.rgb));
          lv_canvas_set_px_opa(c, x, y, LV_OPA_COVER);
          break;
        }
  lv_obj_add_event_cb(c, freeCanvasBuf, LV_EVENT_DELETE, buf);
  lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE);
  lv_img_set_antialias(c, false);
  lv_img_set_pivot(c, 0, 0);
  lv_img_set_zoom(c, uint16_t(scale * 256));
  return c;
}

std::vector<std::string> rowsOf(const char* const* rows, int n) { return std::vector<std::string>(rows, rows + n); }

// Pixel-font text, optionally with a 1-pixel drop shadow. Width = (6n - 1 [+1]) * scale.
lv_obj_t* pixelText(lv_obj_t* parent, const std::string& s, int scale, uint32_t color, int shadow = -1) {
  int extra = shadow >= 0 ? 1 : 0;
  int w = int(s.size()) * 6 - 1 + extra;
  std::vector<std::string> rows(7 + extra, std::string(size_t(std::max(1, w)), '.'));
  for (size_t i = 0; i < s.size(); i++) {
    const char* g = glyph(s[i]);
    for (int y = 0; y < 7; y++)
      for (int x = 0; x < 5; x++)
        if (g[y * 5 + x] == '#') {
          rows[y][i * 6 + x] = 'X';
          if (extra && rows[y + 1][i * 6 + x + 1] == '.') rows[y + 1][i * 6 + x + 1] = 's';
        }
  }
  return pixelArt(parent, rows, {{'X', color}, {'s', uint32_t(shadow < 0 ? 0 : shadow)}}, scale);
}

int pixelTextW(const std::string& s, int scale, bool shadow) { return (int(s.size()) * 6 - 1 + (shadow ? 1 : 0)) * scale; }

// ---------------------------------------------------------------- sprites

// The hero, 12x16, facing right: stand, stride, jump (fist up).
const char* const kHeroStand[] = {
    "....CCCCC...", "...CCCCCCcc.", "...KKSSSES..", "..KSKSSSSSS.", "..KKSSSSSSS.", "....SSSSS...",
    "...BBBBB....", "..BBBBBBB...", ".BBBBBBBBB..", ".SBBBBBBBS..", ".SBBBBBBBS..", "..PPPPPPP...",
    "..PPP.PPP...", "..PPP.PPP...", ".WWW...WWW..", ".WWWW..WWWW."};
const char* const kHeroStride[] = {
    "....CCCCC...", "...CCCCCCcc.", "...KKSSSES..", "..KSKSSSSSS.", "..KKSSSSSSS.", "....SSSSS...",
    "...BBBBB....", "..BBBBBBB...", ".BBBBBBBBB..", ".SBBBBBBBS..", "..BBBBBBBS..", "..PPPPPPP...",
    ".PPP...PPP..", "PPP.....PPP.", "WWW......WWW", "WW.......WW."};
const char* const kHeroJump[] = {
    "....CCCCC.SS", "...CCCCCCcSS", "...KKSSSES.B", "..KSKSSSSSSB", "..KKSSSSSSSB", "....SSSSS.BB",
    "...BBBBBBBB.", "..BBBBBBBB..", ".BBBBBBBB...", ".SBBBBBBB...", ".SBBBBBBB...", "..PPPPPPP...",
    "..PPP.PPP...", ".PPP...PPP..", ".WWW...WWW..", ".WW.....WW.."};
const Pal kHeroPal[] = {{'C', 0xFF8A1F}, {'c', 0xC9621A}, {'K', 0x3B2314}, {'S', 0xF2B98A},
                        {'E', 0x111111}, {'B', 0x2BB3A3}, {'P', 0x34407F}, {'W', 0x6B3E1E}};

// Gift: lid with a bow (16x7) and box (14x8).
const char* const kLid[] = {"...YY......YY...", "..Y..Y....Y..Y..", "...Y..YYYY..Y...", "....YYYYYYYY....",
                            "LLLLLLLYYLLLLLLL", "LLLLLLLYYLLLLLLL", "rrrrrrrYyrrrrrrr"};
const char* const kBox[] = {"RRRRRRYYRRRRRR", "RRRRRRYYRRRRRR", "RRRRRRYYRRRRRR", "RRRRRRYYRRRRRR",
                            "RRRRRRYYRRRRRR", "RRRRRRYYRRRRRR", "RRRRRRYYRRRRRR", "rrrrrrYyrrrrrr"};

lv_obj_t* sprite(lv_obj_t* parent, const char* const* rows, int n, const Pal* pal, size_t npal, int scale) {
  return pixelArt(parent, rowsOf(rows, n), std::vector<Pal>(pal, pal + npal), scale);
}

float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
float easeOut(float x) { return 1 - (1 - x) * (1 - x); }
float easeIn(float x) { return x * x; }
float easeOutBack(float x) {
  const float c1 = 1.70158f, c3 = c1 + 1;
  return 1 + c3 * powf(x - 1, 3) + c1 * powf(x - 1, 2);
}

// ---------------------------------------------------------------- sample data (tour)

const int64_t kDemoNow = 1797253920;  // Mon Dec 14 2026, 8:12 AM in New York
const int kDemoOffset = -5 * 3600;

ViewModel demoSubway(View v) {
  ViewModel vm;
  vm.app = app::kAppSubway;
  vm.appIndex = 0;
  vm.appCount = 3;
  vm.clock = "8:12";
  vm.ampm = "AM";
  vm.view = v;
  vm.favIndex = v == View::BigBullet ? 0 : 1;
  vm.favCount = 2;
  vm.fav.station = "M14";
  const stations::Station* st = stations::findStation("M14");
  vm.stationName = st ? st->name : "Hewes St";
  vm.northLabel = st ? st->north : "Jamaica";
  vm.southLabel = st ? st->south : "Manhattan";
  struct {
    const char* r;
    char d;
    int m;
  } trains[] = {{"M", 'S', 3}, {"J", 'N', 5}, {"J", 'S', 8}, {"M", 'N', 11}, {"M", 'S', 14}, {"J", 'N', 17},
                {"J", 'S', 21}};
  for (auto& t : trains) {
    Row r{t.r, t.d, kDemoNow + t.m * 60, t.m};
    vm.rows.push_back(r);
    (t.d == 'N' ? vm.north : vm.south).push_back(r);
  }
  vm.status = DataStatus::Fresh;
  return vm;
}

ViewModel demoWeather(app::WeatherView v) {
  ViewModel vm;
  vm.app = app::kAppWeather;
  vm.appIndex = 1;
  vm.appCount = 3;
  app::WeatherPage& w = vm.weather;
  w.status = DataStatus::Fresh;
  w.view = v;
  w.place = "Williamsburg";
  w.fahrenheit = true;
  weather::Forecast& f = w.fc;
  f.utcOffsetS = kDemoOffset;
  f.now.temp = 41;
  f.now.feels = 35;
  f.now.code = 2;
  f.now.isDay = true;
  f.now.wind = 9;
  f.now.humidity = 58;
  const int temps[] = {38, 39, 41, 42, 43, 44, 44, 43, 41, 39, 37, 36, 35, 35, 34, 34, 33, 33, 33, 32, 32, 32, 31, 31};
  const int codes[] = {2, 2, 2, 3, 3, 3, 61, 61, 3, 3, 2, 2, 1, 1, 0, 0, 0, 0, 0, 1, 1, 2, 2, 2};
  const int rain[] = {0, 0, 10, 20, 30, 40, 60, 60, 30, 20, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  int64_t hour0 = kDemoNow - kDemoNow % 3600;
  for (int i = 0; i < 24; i++) {
    weather::Hour h;
    h.time = hour0 + i * 3600;
    h.temp = float(temps[i]);
    h.code = codes[i];
    h.precipProb = rain[i];
    int local = int(((h.time + kDemoOffset) / 3600) % 24);
    h.isDay = local >= 7 && local < 17;
    f.hours.push_back(h);
  }
  int64_t midnight = (kDemoNow + kDemoOffset) / 86400 * 86400 - kDemoOffset;
  const struct {
    int hi, lo, code, pp;
  } days[] = {{44, 33, 61, 60}, {38, 29, 71, 70}, {46, 35, 0, 0}, {50, 40, 3, 10}};
  for (int i = 0; i < 4; i++) {
    weather::Day d;
    d.time = midnight + i * 86400;
    d.hi = float(days[i].hi);
    d.lo = float(days[i].lo);
    d.code = days[i].code;
    d.precipProb = days[i].pp;
    f.days.push_back(d);
  }
  return vm;
}

ViewModel demoFlight(int index) {
  ViewModel vm;
  vm.app = app::kAppFlighty;
  vm.appIndex = 2;
  vm.appCount = 3;
  FlightPage& fp = vm.flights;
  fp.configured = true;
  fp.status = DataStatus::Fresh;
  fp.index = index;
  fp.count = 2;
  fp.showFriends = true;
  fp.tail = "AS";  // Alaska tail bundled on the device (data/tails/AS.png): no Wi-Fi yet
  fp.tailReady = true;
  flights::Flight& f = fp.flight;
  if (index == 0) {  // a friend, in the air
    f.uid = "demo-friend";
    f.who = "Zay";
    f.from = "SEA";
    f.to = "JFK";
    f.number = "AS 24";
    f.depart = kDemoNow - 150 * 60;
    f.arrive = kDemoNow + 150 * 60;
    f.depOffsetS = -8 * 3600;
  } else {  // mine, in a couple of days
    f.uid = "demo-mine";
    f.from = "JFK";
    f.to = "SEA";
    f.number = "AS 25";
    f.depart = kDemoNow + 2 * 86400 + 2 * 3600;
    f.arrive = f.depart + 6 * 3600;
    f.depOffsetS = kDemoOffset;
  }
  return vm;
}

// ---------------------------------------------------------------- tour steps

enum class TourKind { Welcome, SubwayBig, SubwayRing, WxNow, WxHourly, WxDaily, FlightFriend, FlightMine, Done };
struct TourStep {
  TourKind kind;
  const char* about;  // shown first (empty: go straight to the instruction)
  const char* todo;   // what to do next
  app::Gesture want;
};
const TourStep kTour[] = {
    {TourKind::Welcome, "", "Tap to start the tour", app::Gesture::Tap},
    {TourKind::SubwayBig, "Subway: live train times", "Tap for your next favorite", app::Gesture::Tap},
    {TourKind::SubwayRing, "Each favorite has its own look", "Swipe left for the next app", app::Gesture::SwipeLeft},
    {TourKind::WxNow, "Weather, right now", "Tap for the hourly forecast", app::Gesture::Tap},
    {TourKind::WxHourly, "Hour by hour", "Tap for the next 3 days", app::Gesture::Tap},
    {TourKind::WxDaily, "3-day forecast", "Swipe left for the next app", app::Gesture::SwipeLeft},
    {TourKind::FlightFriend, "Flighty: your flights + friends'", "Tap for the next flight", app::Gesture::Tap},
    {TourKind::FlightMine, "Swipe right anytime to go back", "Hold 1 second for settings", app::Gesture::LongPress},
    {TourKind::Done, "", "Tap to connect to Wi-Fi", app::Gesture::Tap},
};
const int kTourCount = int(sizeof kTour / sizeof kTour[0]);

// ---------------------------------------------------------------- state

enum class IntroPhase { Power, PowerOn, Typing, Gift, Walk, WaitA, Jump, Party, Tour };

struct Confetti {
  lv_obj_t* o;
  float x, y, vy, amp, freq, ph;
  bool wide;
  uint32_t flipAt;
};

struct IntroState {
  IntroPhase phase = IntroPhase::Power;
  uint32_t t0 = 0, last = 0;
  app::Gesture pending = app::Gesture::None;
  uint32_t rng = 0x2A1F00D;
  // power button
  lv_obj_t *power = nullptr, *powerRing = nullptr, *powerBar = nullptr, *halo = nullptr, *powerHint = nullptr;
  // opening scene
  std::vector<lv_obj_t*> letters;
  lv_obj_t *cursor = nullptr, *lid = nullptr, *box = nullptr, *ground = nullptr, *abtn = nullptr, *iris = nullptr;
  lv_obj_t* hero[3] = {};
  std::vector<lv_obj_t*> sparks;
  // party
  lv_obj_t* lines[3] = {};
  int lineX[3] = {}, lineY[3] = {};
  lv_obj_t* tapHint = nullptr;
  std::vector<Confetti> confetti;
  // tour
  int step = 0;
  uint32_t stepT0 = 0, hintT0 = 0;
  bool todoShown = false;
  lv_obj_t *pillLabel = nullptr, *hintA = nullptr, *hintB = nullptr;
};
IntroState gIntro;

uint32_t rnd(uint32_t n) {
  gIntro.rng = gIntro.rng * 1664525u + 1013904223u;
  return (gIntro.rng >> 8) % n;
}

// Layout of the opening scene (screen pixels).
const int kTextY = 44;              // "YA HULLO!" top (scale 4: 28 tall)
const int kLidX = 148, kLidY = 96;  // 64 x 28
const int kBoxX = 152, kBoxY = 124; // 56 x 32
const int kHeroY = 198;             // top of the 48 x 64 hero; feet on the ground at 262
const int kHeroStopCx = 162;        // his raised fist lines up with the gift
const int kGroundY = 262;
const int kPowerCy = 160;               // power button center
const uint32_t kPowerGreen = 0x34D17A;

void showOnly(lv_obj_t* const* objs, int n, int which) {
  for (int i = 0; i < n; i++) {
    if (i == which) lv_obj_clear_flag(objs[i], LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(objs[i], LV_OBJ_FLAG_HIDDEN);
  }
}

void setImgOpa(lv_obj_t* o, float a) { lv_obj_set_style_img_opa(o, lv_opa_t(255 * clamp01(a)), 0); }

}  // namespace

// ---------------------------------------------------------------- Ui: intro

void Ui::buildIntro(lv_obj_t* scr) {
  gIntro = IntroState{};
  IntroState& g = gIntro;
  g.t0 = lv_tick_get();
  lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(scr, onMainEvent, LV_EVENT_ALL, this);

  const std::string hello = "YA HULLO!";
  int x0 = kSize / 2 - pixelTextW(hello, 4, false) / 2;
  for (size_t i = 0; i < hello.size(); i++) {
    lv_obj_t* l = pixelText(scr, std::string(1, hello[i]), 4, 0xFFD23F);
    lv_obj_set_pos(l, x0 + int(i) * 24, kTextY);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    g.letters.push_back(l);
  }
  g.cursor = plain(scr);
  lv_obj_set_size(g.cursor, 16, 4);
  lv_obj_set_style_bg_color(g.cursor, hex(0xFFD23F), 0);
  lv_obj_set_style_bg_opa(g.cursor, LV_OPA_COVER, 0);
  lv_obj_add_flag(g.cursor, LV_OBJ_FLAG_HIDDEN);

  // Brick ground.
  g.ground = plain(scr);
  lv_obj_set_size(g.ground, 296, 14);
  lv_obj_set_pos(g.ground, 32, kGroundY);
  lv_obj_set_style_bg_color(g.ground, hex(0xB5562B), 0);
  lv_obj_set_style_bg_opa(g.ground, LV_OPA_COVER, 0);
  lv_obj_set_style_border_side(g.ground, LV_BORDER_SIDE_TOP, 0);
  lv_obj_set_style_border_width(g.ground, 3, 0);
  lv_obj_set_style_border_color(g.ground, hex(0xE8915A), 0);
  for (int x = 20; x < 296; x += 24) {
    lv_obj_t* m = plain(g.ground);
    lv_obj_set_size(m, 2, 11);
    lv_obj_set_pos(m, x, 0);
    lv_obj_set_style_bg_color(m, hex(0x6E2E12), 0);
    lv_obj_set_style_bg_opa(m, LV_OPA_COVER, 0);
  }
  lv_obj_add_flag(g.ground, LV_OBJ_FLAG_HIDDEN);

  g.box = pixelArt(scr, rowsOf(kBox, 8), {{'R', 0x22B455}, {'r', 0x157A39}, {'Y', 0xFFD23F}, {'y', 0xD9A520}}, 4);
  g.lid = pixelArt(scr, rowsOf(kLid, 7),
                   {{'L', 0x3DD16E}, {'r', 0x157A39}, {'Y', 0xFFD23F}, {'y', 0xD9A520}}, 4);
  lv_obj_add_flag(g.box, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g.lid, LV_OBJ_FLAG_HIDDEN);

  g.hero[0] = sprite(scr, kHeroStand, 16, kHeroPal, 8, 4);
  g.hero[1] = sprite(scr, kHeroStride, 16, kHeroPal, 8, 4);
  g.hero[2] = sprite(scr, kHeroJump, 16, kHeroPal, 8, 4);
  for (auto* h : g.hero) lv_obj_add_flag(h, LV_OBJ_FLAG_HIDDEN);

  for (int i = 0; i < 8; i++) {
    lv_obj_t* s = plain(scr);
    lv_obj_set_size(s, 8, 8);
    lv_obj_set_style_bg_color(s, hex(i % 2 ? 0xFFFFFF : 0xFFD23F), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_add_flag(s, LV_OBJ_FLAG_HIDDEN);
    g.sparks.push_back(s);
  }

  // Retro "A" button: red disc, darker rim, white letter.
  g.abtn = plain(scr);
  lv_obj_set_style_radius(g.abtn, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(g.abtn, hex(0xD7263D), 0);
  lv_obj_set_style_bg_opa(g.abtn, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(g.abtn, 4, 0);
  lv_obj_set_style_border_color(g.abtn, hex(0x7E1020), 0);
  lv_obj_t* a = lv_label_create(g.abtn);
  lv_label_set_text(a, "A");
  lv_obj_set_style_text_font(a, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(a, hex(kWhite), 0);
  lv_obj_center(a);
  lv_obj_add_flag(g.abtn, LV_OBJ_FLAG_HIDDEN);

  // The iris wipe, on top of everything.
  g.iris = plain(scr);
  lv_obj_set_style_radius(g.iris, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(g.iris, hex(0x12803F), 0);
  lv_obj_set_style_bg_opa(g.iris, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(g.iris, 8, 0);
  lv_obj_set_style_border_color(g.iris, hex(0xFFD23F), 0);
  lv_obj_add_flag(g.iris, LV_OBJ_FLAG_HIDDEN);

  // Power button: a breathing halo behind the classic ring-and-bar symbol.
  g.halo = plain(scr);
  lv_obj_set_style_radius(g.halo, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(g.halo, 3, 0);
  lv_obj_set_style_border_color(g.halo, hex(kPowerGreen), 0);
  g.power = plain(scr);
  lv_obj_set_size(g.power, 120, 120);
  at(g.power, kSize / 2, kPowerCy);
  g.powerRing = plain(g.power);
  lv_obj_set_size(g.powerRing, 96, 96);
  lv_obj_center(g.powerRing);
  lv_obj_set_style_radius(g.powerRing, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(g.powerRing, 10, 0);
  lv_obj_set_style_border_color(g.powerRing, hex(kPowerGreen), 0);
  lv_obj_t* gap = plain(g.power);  // the opening at the top of the ring
  lv_obj_set_size(gap, 42, 30);
  lv_obj_align(gap, LV_ALIGN_TOP_MID, 0, 8);
  lv_obj_set_style_bg_color(gap, hex(0x000000), 0);
  lv_obj_set_style_bg_opa(gap, LV_OPA_COVER, 0);
  g.powerBar = plain(g.power);
  lv_obj_set_size(g.powerBar, 10, 54);
  lv_obj_align(g.powerBar, LV_ALIGN_TOP_MID, 0, 0);
  lv_obj_set_style_radius(g.powerBar, 5, 0);
  lv_obj_set_style_bg_color(g.powerBar, hex(kPowerGreen), 0);
  lv_obj_set_style_bg_opa(g.powerBar, LV_OPA_COVER, 0);
  g.powerHint = text(scr, "Tap to turn on", &lv_font_montserrat_16, kGray, kSize / 2, kPowerCy + 110);
}

void Ui::buildParty() {
  IntroState& g = gIntro;
  lv_obj_t* scr = lv_scr_act();
  lv_obj_clean(scr);
  g.letters.clear();
  g.sparks.clear();
  g.cursor = g.lid = g.box = g.ground = g.abtn = g.iris = nullptr;
  for (auto*& h : g.hero) h = nullptr;
  lv_obj_set_style_bg_color(scr, hex(0x12803F), 0);

  const uint32_t colors[] = {0xFF5A5A, 0xFFD23F, 0x3DD68C, 0x4DA3FF, 0xFF8AD8, 0xFFFFFF, 0xFF8A1F};
  for (int i = 0; i < 40; i++) {
    Confetti c;
    c.o = plain(scr);
    c.wide = rnd(2);
    lv_obj_set_size(c.o, c.wide ? 10 : 6, c.wide ? 6 : 10);
    lv_obj_set_style_bg_color(c.o, hex(colors[rnd(7)]), 0);
    lv_obj_set_style_bg_opa(c.o, LV_OPA_COVER, 0);
    c.x = float(rnd(360));
    c.y = -float(rnd(380)) - 10;
    c.vy = 70 + float(rnd(80));
    c.amp = 6 + float(rnd(18));
    c.freq = 1.5f + float(rnd(30)) / 10;
    c.ph = float(rnd(628)) / 100;
    c.flipAt = 0;
    lv_obj_set_pos(c.o, int(c.x), int(c.y));
    g.confetti.push_back(c);
  }

  // As big as the round screen allows.
  const char* words[3] = {"HAPPY", "BIRTHDAY", "AMAAN!"};
  const int scale[3] = {6, 6, 8}, cy[3] = {108, 176, 254};
  const uint32_t col[3] = {0xFFFFFF, 0xFFFFFF, 0xFFD23F};
  for (int i = 0; i < 3; i++) {
    g.lines[i] = pixelText(scr, words[i], scale[i], col[i], 0x06381A);
    g.lineX[i] = kSize / 2 - pixelTextW(words[i], scale[i], true) / 2;
    g.lineY[i] = cy[i] - 8 * scale[i] / 2;
    lv_obj_set_pos(g.lines[i], g.lineX[i], g.lineY[i] - 80);
    setImgOpa(g.lines[i], 0);
  }
  g.tapHint = text(scr, "tap to continue", &lv_font_montserrat_14, 0xC2F0D2, kSize / 2, 318);
  lv_obj_add_flag(g.tapHint, LV_OBJ_FLAG_HIDDEN);
}

void Ui::introStep() {
  IntroState& g = gIntro;
  uint32_t now = lv_tick_get();
  float dt = g.last ? float(now - g.last) / 1000.0f : 0;
  g.last = now;
  app::Gesture ges = g.pending;
  g.pending = app::Gesture::None;
  if (lv_disp_get_default() && lv_disp_get_default()->scr_to_load) ges = app::Gesture::None;
  bool tourWantsHold = g.phase == IntroPhase::Tour && kTour[g.step].want == app::Gesture::LongPress;
  bool onPower = g.phase == IntroPhase::Power || g.phase == IntroPhase::PowerOn;
  if (ges == app::Gesture::LongPress && !tourWantsHold && !onPower) {
    introFinish();
    return;
  }
  uint32_t t = now - g.t0;
  auto next = [&](IntroPhase p) {
    g.phase = p;
    g.t0 = now;
  };

  switch (g.phase) {
    case IntroPhase::Power: {  // breathe until any touch
      float b = 0.5f - 0.5f * cosf(float(t % 2400) / 2400.0f * 6.2832f);  // 0..1..0
      int d = 104 + int(56 * float(t % 2400) / 2400.0f);                   // halo ripples outward
      lv_obj_set_size(g.halo, d, d);
      at(g.halo, kSize / 2, kPowerCy);
      lv_obj_set_style_border_opa(g.halo, lv_opa_t(200 * (1 - float(t % 2400) / 2400.0f)), 0);
      lv_obj_set_style_opa(g.power, lv_opa_t(170 + 85 * b), 0);
      if (ges != app::Gesture::None) {
        lv_obj_add_flag(g.halo, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g.powerHint, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_opa(g.power, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(g.powerRing, hex(kWhite), 0);  // flash on press
        lv_obj_set_style_bg_color(g.powerBar, hex(kWhite), 0);
        next(IntroPhase::PowerOn);
      }
      break;
    }
    case IntroPhase::PowerOn: {  // flash, fade to black, a beat of darkness, then the show
      if (t < 350) {
        float fade = t > 120 ? clamp01(float(t - 120) / 230.0f) : 0;  // hold the flash, then fade
        lv_obj_set_style_opa(g.power, lv_opa_t(255 * (1 - fade)), 0);
      } else if (g.power) {
        lv_obj_del(g.power);
        lv_obj_del(g.halo);
        lv_obj_del(g.powerHint);
        g.power = g.powerRing = g.powerBar = g.halo = g.powerHint = nullptr;
      }
      if (t >= 800) next(IntroPhase::Typing);
      break;
    }
    case IntroPhase::Typing: {
      const uint32_t first = 300, per = 130;
      int shown = 0;
      for (size_t i = 0; i < g.letters.size(); i++) {
        bool on = t >= first + i * per;
        if (on) {
          lv_obj_clear_flag(g.letters[i], LV_OBJ_FLAG_HIDDEN);
          shown = int(i) + 1;
        }
      }
      int x0 = kSize / 2 - pixelTextW("YA HULLO!", 4, false) / 2;
      lv_obj_set_pos(g.cursor, x0 + shown * 24, kTextY + 30);
      if ((t / 260) % 2 == 0) lv_obj_clear_flag(g.cursor, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(g.cursor, LV_OBJ_FLAG_HIDDEN);
      if (t >= first + g.letters.size() * per + 700) {
        lv_obj_add_flag(g.cursor, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(g.box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(g.lid, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(g.ground, LV_OBJ_FLAG_HIDDEN);
        next(IntroPhase::Gift);
      }
      break;
    }
    case IntroPhase::Gift: {  // the gift drops in with a little bounce
      float p = clamp01(t / 480.0f);
      int dy = int(lroundf(-70 * (1 - easeOutBack(p))));
      lv_obj_set_pos(g.box, kBoxX, kBoxY + dy);
      lv_obj_set_pos(g.lid, kLidX, kLidY + dy);
      setImgOpa(g.box, p * 3);
      setImgOpa(g.lid, p * 3);
      if (t >= 900) {
        lv_obj_set_pos(g.box, kBoxX, kBoxY);
        lv_obj_set_pos(g.lid, kLidX, kLidY);
        next(IntroPhase::Walk);
      }
      break;
    }
    case IntroPhase::Walk: {
      const float dur = 2400;
      float p = clamp01(t / dur);
      int cx = int(-30 + (kHeroStopCx + 30) * p);
      int frame = p < 1 ? int((t / 150) % 2) : 0;
      showOnly(g.hero, 3, frame);
      for (auto* h : g.hero) lv_obj_set_pos(h, cx - 24, kHeroY - (frame == 1 ? 2 : 0));
      if (t >= dur + 350) {
        lv_obj_clear_flag(g.abtn, LV_OBJ_FLAG_HIDDEN);
        next(IntroPhase::WaitA);
      }
      break;
    }
    case IntroPhase::WaitA: {
      float d = t < 260 ? 46 * easeOutBack(t / 260.0f) : 46 + 3 * sinf(float(t - 260) * 6.2832f / 900);
      int di = std::max(2, int(lroundf(d)));
      lv_obj_set_size(g.abtn, di, di);
      at(g.abtn, kSize / 2, 306);
      if (ges == app::Gesture::Tap && t >= 200) {
        lv_obj_set_style_bg_color(g.abtn, hex(0x9E1A2C), 0);  // pressed
        next(IntroPhase::Jump);
      }
      break;
    }
    case IntroPhase::Jump: {
      // Hero: up (0-200 ms), bonk (200-240), down (240-520).
      float rise = t < 200 ? 44 * easeOut(t / 200.0f)
                 : t < 240 ? 44
                 : t < 520 ? 44 * (1 - easeIn((t - 240) / 280.0f))
                           : 0;
      showOnly(g.hero, 3, t < 520 ? 2 : 0);
      for (auto* h : g.hero) lv_obj_set_pos(h, kHeroStopCx - 24, kHeroY - int(rise));
      // The A button shrinks away.
      if (g.abtn) {
        float s = 1 - clamp01((t - 80) / 160.0f);
        int di = int(46 * s);
        if (di < 2) lv_obj_add_flag(g.abtn, LV_OBJ_FLAG_HIDDEN);
        else {
          lv_obj_set_size(g.abtn, di, di);
          at(g.abtn, kSize / 2, 306);
        }
      }
      // The gift bumps, then the lid flies off.
      int bump = t >= 200 && t < 350 ? -int(8 * sinf(3.1416f * (t - 200) / 150.0f)) : 0;
      lv_obj_set_pos(g.box, kBoxX, kBoxY + bump);
      if (t < 200) {
        lv_obj_set_pos(g.lid, kLidX, kLidY);
      } else {
        float lp = clamp01((t - 200) / 450.0f);
        lv_obj_set_pos(g.lid, kLidX + int(24 * lp), kLidY + bump - int(150 * easeOut(lp)));
        setImgOpa(g.lid, 1 - lp);
        for (size_t i = 0; i < g.sparks.size(); i++) {
          float ang = float(i) * 6.2832f / float(g.sparks.size()) - 1.5708f;
          float r = 80 * easeOut(clamp01((t - 220) / 500.0f));
          lv_obj_clear_flag(g.sparks[i], LV_OBJ_FLAG_HIDDEN);
          at(g.sparks[i], kSize / 2 + int(r * cosf(ang)), kBoxY + int(r * sinf(ang)));
          lv_obj_set_style_bg_opa(g.sparks[i], lv_opa_t(255 * (1 - clamp01((t - 220) / 500.0f))), 0);
        }
      }
      // Iris wipe out of the gift.
      if (t >= 450) {
        float ip = clamp01((t - 450) / 550.0f);
        int d = 16 + int(470 * easeIn(ip));
        lv_obj_clear_flag(g.iris, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(g.iris, d, d);
        at(g.iris, kSize / 2, kBoxY + 8);
      }
      if (t >= 1100) {
        buildParty();
        next(IntroPhase::Party);
      }
      break;
    }
    case IntroPhase::Party: {
      for (auto& c : g.confetti) {
        c.y += c.vy * dt;
        if (c.y > 372) {
          c.y = -12;
          c.x = float(rnd(360));
        }
        if (now >= c.flipAt) {  // flutter
          c.wide = !c.wide;
          lv_obj_set_size(c.o, c.wide ? 10 : 6, c.wide ? 6 : 10);
          c.flipAt = now + 150 + rnd(200);
        }
        float x = c.x + c.amp * sinf(c.ph + float(now) / 1000.0f * c.freq);
        lv_obj_set_pos(c.o, int(x), int(c.y));
      }
      for (int i = 0; i < 3; i++) {
        float p = clamp01((float(t) - 150 - i * 260) / 500.0f);
        lv_obj_set_pos(g.lines[i], g.lineX[i], g.lineY[i] - int(lroundf(80 * (1 - easeOutBack(p)))));
        setImgOpa(g.lines[i], p * 2);
      }
      if (t >= 3000) {
        lv_obj_clear_flag(g.tapHint, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_text_opa(g.tapHint, lv_opa_t(110 + 145 * fabsf(sinf(float(t) / 600.0f))), 0);
      }
      if (ges == app::Gesture::Tap && t >= 1500) {
        g.confetti.clear();
        g.phase = IntroPhase::Tour;
        g.step = 0;
        tourShow(LV_SCR_LOAD_ANIM_FADE_ON, 450);
      }
      break;
    }
    case IntroPhase::Tour: {
      const TourStep& st = kTour[g.step];
      uint32_t ts = now - g.stepT0;
      if (!g.todoShown && (ts >= 2400 || ges != app::Gesture::None)) {
        g.todoShown = true;
        g.hintT0 = now;
        lv_label_set_text(g.pillLabel, st.todo);
      }
      // Gesture hint animation.
      if (g.todoShown && g.hintA) {
        uint32_t h = now - g.hintT0;
        if (st.want == app::Gesture::Tap) {
          uint32_t c = h % 1300;
          if (c < 900) {
            float p = c / 900.0f;
            int d = 24 + int(64 * easeOut(p));
            lv_obj_clear_flag(g.hintA, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_size(g.hintA, d, d);
            at(g.hintA, kSize / 2, kSize / 2);
            lv_obj_set_style_border_opa(g.hintA, lv_opa_t(230 * (1 - p)), 0);
          } else {
            lv_obj_add_flag(g.hintA, LV_OBJ_FLAG_HIDDEN);
          }
        } else if (st.want == app::Gesture::SwipeLeft || st.want == app::Gesture::SwipeRight) {
          uint32_t c = h % 1500;
          if (c < 900) {
            float p = easeOut(c / 900.0f);
            bool left = st.want == app::Gesture::SwipeLeft;
            int x = left ? 250 - int(140 * p) : 110 + int(140 * p);
            lv_obj_clear_flag(g.hintA, LV_OBJ_FLAG_HIDDEN);
            at(g.hintA, x, kSize / 2);
            lv_obj_set_style_bg_opa(g.hintA, lv_opa_t(210 * sinf(3.1416f * c / 900.0f)), 0);
          } else {
            lv_obj_add_flag(g.hintA, LV_OBJ_FLAG_HIDDEN);
          }
        } else if (st.want == app::Gesture::LongPress && g.hintB) {
          uint32_t c = h % 1800;
          if (c < 1400) {
            lv_obj_clear_flag(g.hintA, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(g.hintB, LV_OBJ_FLAG_HIDDEN);
            lv_arc_set_value(g.hintB, int16_t(360 * clamp01(c / 1100.0f)));
          } else {
            lv_obj_add_flag(g.hintA, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(g.hintB, LV_OBJ_FLAG_HIDDEN);
          }
        }
      }
      if (ges != app::Gesture::None && ges == st.want) {
        if (g.step + 1 >= kTourCount) {
          introFinish();
          return;
        }
        g.step++;
        if (ges == app::Gesture::SwipeLeft) tourShow(LV_SCR_LOAD_ANIM_MOVE_LEFT, 260);
        else tourShow(LV_SCR_LOAD_ANIM_FADE_ON, ges == app::Gesture::Tap ? 160 : 300);
      }
      break;
    }
  }
}

void Ui::tourShow(int anim, int ms) {
  IntroState& g = gIntro;
  const TourStep& st = kTour[g.step];
  lv_obj_t* scr = newScreen();
  lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(scr, onMainEvent, LV_EVENT_ALL, this);
  lv_obj_t* p = plain(scr);
  lv_obj_set_size(p, kSize, kSize);

  auto subwayHeader = [&](const ViewModel& vm, int hy) {
    text(p, vm.clock + " " + vm.ampm, &lv_font_montserrat_16, kGray, kSize / 2, 30 + hy);
    text(p, vm.stationName, &lv_font_montserrat_20, kWhite, kSize / 2, 54 + hy, 230);
  };
  int dotIndex = -1;
  switch (st.kind) {
    case TourKind::Welcome:
      text(p, "Welcome to\nAmaan's Puck", &lv_font_montserrat_28, 0xFFD23F, kSize / 2, 126);
      text(p, "Here's a quick tour of your apps", &lv_font_montserrat_16, kGray, kSize / 2, 196, 260);
      break;
    case TourKind::SubwayBig: {
      ViewModel vm = demoSubway(View::BigBullet);
      subwayHeader(vm, 0);
      viewBigBullet(p, vm);
      dotIndex = 0;
      break;
    }
    case TourKind::SubwayRing: {
      ViewModel vm = demoSubway(View::CountdownRing);
      subwayHeader(vm, 12);
      viewRingDual(p, vm, kDemoNow - 40);
      dotIndex = 0;
      break;
    }
    case TourKind::WxNow:
    case TourKind::WxHourly:
    case TourKind::WxDaily: {
      app::WeatherView v = st.kind == TourKind::WxNow      ? app::WeatherView::Current
                           : st.kind == TourKind::WxHourly ? app::WeatherView::Hourly
                                                           : app::WeatherView::Daily;
      viewWeather(p, demoWeather(v), kDemoNow);
      dotIndex = 1;
      break;
    }
    case TourKind::FlightFriend:
    case TourKind::FlightMine: {
      bool mine = st.kind == TourKind::FlightMine;
      viewFlight(p, app_, demoFlight(mine ? 1 : 0), kDemoNow);
      dotIndex = 2;
      break;
    }
    case TourKind::Done:
      text(p, "You're all set!", &lv_font_montserrat_28, 0xFFD23F, kSize / 2, 96);
      text(p, "Swipe to switch apps\nTap for the next screen\nHold for settings", &lv_font_montserrat_20, kWhite,
           kSize / 2, 176, 290);
      text(p, "Customize in settings lets you\nchange everything from your phone", &lv_font_montserrat_14, kGray,
           kSize / 2, 244, 280);
      break;
  }

  // Instruction pill.
  lv_obj_t* pill = plain(scr);
  lv_obj_set_size(pill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_pad_hor(pill, 14, 0);
  lv_obj_set_style_pad_ver(pill, 7, 0);
  lv_obj_set_style_radius(pill, 16, 0);
  lv_obj_set_style_bg_color(pill, hex(0xFFD23F), 0);
  lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
  g.pillLabel = lv_label_create(pill);
  lv_obj_set_style_text_font(g.pillLabel, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(g.pillLabel, hex(0x111111), 0);
  g.todoShown = st.about[0] == 0;
  lv_label_set_text(g.pillLabel, g.todoShown ? st.todo : st.about);
  at(pill, kSize / 2, 298);

  // Gesture hint (hidden until the instruction shows).
  g.hintA = g.hintB = nullptr;
  if (st.want == app::Gesture::Tap) {
    g.hintA = plain(scr);
    lv_obj_set_style_radius(g.hintA, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(g.hintA, 3, 0);
    lv_obj_set_style_border_color(g.hintA, hex(kWhite), 0);
  } else if (st.want == app::Gesture::LongPress) {
    g.hintB = lv_arc_create(scr);
    lv_obj_set_size(g.hintB, 64, 64);
    lv_obj_remove_style(g.hintB, nullptr, LV_PART_KNOB);
    lv_obj_clear_flag(g.hintB, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_rotation(g.hintB, 270);
    lv_arc_set_bg_angles(g.hintB, 0, 360);
    lv_arc_set_range(g.hintB, 0, 360);
    lv_obj_set_style_arc_width(g.hintB, 5, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g.hintB, 5, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g.hintB, hex(0x444444), LV_PART_MAIN);
    lv_obj_set_style_arc_color(g.hintB, hex(0xFFD23F), LV_PART_INDICATOR);
    lv_obj_set_style_pad_all(g.hintB, 0, 0);
    at(g.hintB, kSize / 2, kSize / 2);
    lv_obj_add_flag(g.hintB, LV_OBJ_FLAG_HIDDEN);
  }
  if (st.want != app::Gesture::Tap) {
    g.hintA = plain(scr);
    lv_obj_set_size(g.hintA, 26, 26);
    lv_obj_set_style_radius(g.hintA, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g.hintA, hex(kWhite), 0);
    lv_obj_set_style_bg_opa(g.hintA, LV_OPA_80, 0);
    at(g.hintA, kSize / 2, kSize / 2);
  }
  if (g.hintA) lv_obj_add_flag(g.hintA, LV_OBJ_FLAG_HIDDEN);

  g.stepT0 = g.hintT0 = lv_tick_get();
  gestures_.reset();
  if (dotIndex >= 0) updateDots(3, dotIndex);
  else updateDots(0, 0);
  lv_scr_load_anim(scr, lv_scr_load_anim_t(anim), uint32_t(ms), 0, true);
}

void Ui::introGesture(app::Gesture g) { gIntro.pending = g; }

void Ui::introFinish() {
  gIntro = IntroState{};
  introActive_ = false;
  app_.platform().storage->set("intro_seen", "1");
  updateDots(0, 0);
  fadeNext_ = true;
  shownRev_ = app_.revision() - 1;  // rebuild into the Wi-Fi setup screen next update
}
