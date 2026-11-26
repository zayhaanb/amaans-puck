# Adding an app: every place to touch

Apps are wired in by hand in a handful of places. **Weather is the best template**: it has a
settings section, one fetch job, three tap-cycled screens and a phone-page section. Its first
commit touched every layer (`git log --oneline -i --grep=weather`, `git show <hash> --stat`).
To see all per-app branch points at any time:

```bash
grep -rn "kAppWeather\|kAppFlighty" src data
```

Below, `X` is your app (`kAppX = "x"`). Search by function name; line numbers drift.

## 1. Settings (`src/app/settings.h`, `settings.cpp`)

- Add `constexpr const char* kAppX = "x";` next to `kAppWeather`.
- If it's configurable, add an `XSettings` struct with defaults and a field on `Settings`.
- `defaultApps()`: add `{kAppX, true}` (new apps arrive enabled on existing Puck settings;
  `fromJson` appends missing defaults).
- `isKnownApp()`: add the id, or settings JSON containing it is rejected.
- `toJson()` / `fromJson()`: serialize your settings and **validate** them (lengths, ranges, URL
  schemes). `fromJson` must leave `out` untouched on error.

## 2. Data module (`src/x/x.h`, `x.cpp`)

Pure C++ with no LVGL and no Arduino: URL builders and parsers that take a string and return a
struct (see `src/weather/weather.cpp`: `forecastUrl()`, `parseForecast()` with an ArduinoJson
filter). This is what the native tests cover.

Register the new directory in **both** builds:
- `platformio.ini` → `[env:native]` → `build_src_filter`: add `+<x/>`.
- `Makefile` → `APP_SRC`: add `src/x/*.cpp` to the wildcard list (simulator).
The ESP32 build picks it up automatically.

## 3. App logic (`src/app/app.h`, `app.cpp`)

- **State:** an `XState` struct like `WeatherState` (last data, `lastSuccess`, `lastAttempt`,
  `failures`, `error`, `inFlight`) and a member like `wx_`. If tap cycles screens, an index
  like `weatherView_`.
- **Intervals:** `kXVisibleIntervalS`, `kXIntervalS`, `kXFirstRetryS`, `kXRetryS`, `kXStaleS`
  constants on `App`, like the Weather ones.
- **Fetch:** add `FetchJob::Kind::X`. Write `xDue(now)` like `weatherDue()`. In
  `fetchWorkerStep()`: put your kind in the `order` list for when your app is visible, and add it
  to the general kinds loop; build `job.url` under the lock; then **after** the HTTP call
  (unlocked) parse, re-lock, drop the result if settings changed mid-fetch (compare URLs), and
  update state. Never hold the lock during `http->get`.
- **Screens:** `screensIn()` returns how many screens the app can show now (0 = nothing, so
  auto rotate skips it). `rotateStep()` has a position read and write per app; add yours.
- **Tap:** `onGesture()` → the `Gesture::Tap` branch cycles your screen index. The swipe branch
  resets it so the app opens on its first screen.
- **View model:** an `XPage` struct (status, age, the data the UI needs) and a field on
  `ViewModel`. Fill it in `viewModel()` when `curApp_ == kAppX`. Use `DataStatus`
  (Loading / Fresh / Stale / Unreachable) so the UI can show the right state.
- **Settings changes:** in `applySettings()`, reset state when your settings change (like the
  `wx_ = WeatherState{}` reset), keeping `inFlight` so the old result is dropped.
- **Status:** add a small object to `statusJson()` (last success, error, loading). The phone page
  shows it, and the serial heartbeat prints parts of it.

## 4. Screen (`src/ui/ui.cpp`)

- Write `void viewX(lv_obj_t* p, const ViewModel& vm, int64_t now)` near `viewWeather()`. It
  builds the whole screen from scratch into `p` every time it's called.
- In `Ui::fillMainContent()`, add a branch for `vm.app == app::kAppX`. Build a **signature
  string** of everything visible (status, screen index, the values shown, minute of the clock)
  and return early if it equals `contentSig_`. The screen is rebuilt only when the signature
  changes, so leaving something out means a stale screen, and adding a seconds counter means
  rebuilding every second.
- Layout rules, fonts, colors and helpers: [screen-design.md](screen-design.md).
- Optional: the first-boot tour (`src/ui/intro.inc`, `kTour`) demos each app with fake data.
  Adding a step is nice but not required.

## 5. Phone page (`data/index.html`, `data/app.js`, `src/web/api.cpp`)

- `app.js` → the `APP_INFO` map at the top: `x: { name: 'X', desc: 'One line about it' }`. This is
  what the Apps list (on/off, order) shows.
- `index.html`: a `<section id="xSection">` with your settings, styled like the Weather and
  Flighty sections (`.field`, `.row`, `.sub`).
- `app.js`: a `renderX()` that fills the section from `settings`, inputs that update `settings.x`
  and call `save()`, and a call in `renderAll()`. Show load status from `/api/status` in
  `refreshStatus()` if useful.
- New endpoints go in `web::handle()` in `src/web/api.cpp`, documented in the comment block in
  `src/web/api.h`. Access control is already handled before your code runs.
- The page is opened in normal Safari (home Wi-Fi) or in the iPhone's captive-portal sheet
  (hotspot fallback), where `alert`/`confirm`/`prompt` silently do nothing. Use the in-page
  `ask()` and `toast()` helpers.

## 6. Simulator mock (optional, `src/platform/desktop/desktop_platform.cpp`)

`./sim --mock` serves canned responses so the simulator works offline. Add one for your API
(see the generated Open-Meteo forecast) so every screen can be checked without the network.

## 7. Tests (`test/test_core/test_main.cpp`, `test/fixtures/`)

- Save a **real** API response as `test/fixtures/x_sample.json` (scrub anything personal).
- Test the parser (good input, missing fields, garbage) and the app page: with `FakePlatform`,
  queue the fixture in `fp.http.responses["<url substring>"]`, run `while (a.fetchWorkerStep()) {}`,
  then assert on `a.viewModel()`. `test_app_flighty_page` and the weather tests are good models.
- Register each new test with `RUN_TEST(...)` at the bottom of the file.
- Run: `.venv/bin/pio test -e native`. Everything must pass.

## 8. Docs

- `CLAUDE.md` → "Apps": one paragraph on what the app shows and its settings.
- `DECISIONS.md`: data source, refresh interval, anything surprising.

## Removing an app

Reverse the list. Leave the id in `isKnownApp()` only if you want old settings files that
mention it to still load; `fromJson` otherwise rejects them.

## microSD card

A 512 MB card is in the slot but **not used by the firmware yet**. It's meant for app assets
(images, fonts, data files), caches that survive reboots, and logs. Wiring (vendor `pincfg.h`):
SD_MMC 4-bit, D0 GPIO2, D1 GPIO1, D2 GPIO6, D3 GPIO5, CLK GPIO3, CMD GPIO4. Prefer **1-bit mode**
(D0/CLK/CMD only): GPIO1 may also be used for battery sensing on this board. Rules:

- Mount read-mostly, through a small platform interface (`platform::Files`-style) with a
  desktop implementation that reads a folder, so the simulator and tests keep working.
- Everything must work with **no card, a bad card, or a card pulled while running**. Check
  every open and read; fall back to built-in behavior.
- Never store settings, Wi-Fi or keys only on the card (they belong in NVS).
