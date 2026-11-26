---
name: puck-app
description: Build, change or remove apps on Amaan's Puck, the round ESP32-S3 desk display in this repo (Subway, Weather, Flighty). Use whenever the user wants a new Puck app or screen ("make my Puck show…", "add an app that…"), wants to change how an existing app looks or behaves, or needs to build, test, flash or debug the Puck firmware.
---

# Building apps for Amaan's Puck

The Puck is a 360×360 round touch display (ESP32-S3, 8 MB PSRAM, 16 MB flash) that sits on a
Qi charger and shows **apps**: full-screen pages the owner swipes between. Each app can have
several **screens** that a tap cycles through. Today's apps are Subway (live NYC trains), Weather
(Open-Meteo) and Flighty (flights from a calendar). Settings live on a phone page reached via
**Customize** in the Puck's long-press menu.

The person asking is usually Amaan, who owns the Puck. He is semi-technical: explain choices in
plain words, show what the screen will look like before writing lots of code, and do the
building, testing and flashing for him.

## Workflow

1. **Pin down the idea.** What should the app show, how often does it change, and what does a tap
   do? Find a data source. Prefer free APIs with no key. If one needs a key, follow the key rule
   below. Check the API's docs and terms; don't guess field names: fetch a real response and save
   it as a test fixture.
2. **Sketch the screens** on the round display before coding (see
   [references/screen-design.md](references/screen-design.md)): what goes where, which fonts,
   what shows while loading, offline, or with nothing to show. Agree on it with the user.
3. **Implement** with the checklist in
   [references/adding-an-app.md](references/adding-an-app.md). It lists every file and function
   that names the apps; missing one gives an app that can't be enabled, never fetches, or
   doesn't appear on the phone page.
4. **Test** the pure logic with native unit tests (`.venv/bin/pio test -e native`). All tests must
   pass, including the existing ones.
5. **Look at it**: on a Mac, run the simulator (`./sim --mock`) and check every screen. Elsewhere
   skip to flashing.
6. **Build and flash** over USB-C, then watch the serial log to confirm it fetches and doesn't
   crash ([references/build-and-flash.md](references/build-and-flash.md)).
7. **Commit** when it works, with a clear message. Log non-obvious choices in `DECISIONS.md`.

If the machine isn't set up yet (fresh clone), do the one-time setup in
[references/build-and-flash.md](references/build-and-flash.md) first.

## Rules that keep the Puck reliable

It's a gift that must keep working. These are not optional:

- **Never break the built-in apps.** Run the full native test suite before flashing. A new app
  must not slow down Subway's fetches or change the gestures.
- **Gestures are fixed:** swipe left/right = next/previous app, tap = next screen inside the
  current app, long press (~1 s) = on-device menu. A new app uses tap for its own screens only.
- **No network or slow work on the UI thread.** All HTTP happens in `App::fetchWorkerStep()`
  (a background task). The UI thread only reads the view model. Hold `App`'s mutex when touching
  shared state (every public `App` method locks it already). A 30 s hardware watchdog reboots the
  Puck if the main loop stalls.
- **Fail soft.** Cache the last good data and show "updated X min ago" instead of blanking. Have
  clear loading, offline and "nothing to show" states. Retry with backoff, never in a tight loop.
- **Be polite to APIs.** Fetch only as often as the data changes, faster only while the app is on
  screen (see Weather's visible/background intervals). Responses must stay under 4 MB. Parse
  JSON with an ArduinoJson filter so only the fields you need are kept.
- **Secrets never go in the repo** (it's public). Keys go in `include/api_keys.local.h`
  (git-ignored), and the app should save them on the Puck the way the Logostream key does
  (`App::begin`, NVS key `logo_key`), so a rebuild without the key keeps working. Never print
  keys to the serial log.
- **Don't erase the whole flash** (`pio run -t erase`, `esptool erase_flash`). Normal flashing
  keeps Wi-Fi, settings and saved keys. Erasing wipes them, and the Puck goes back to first-boot
  setup.
- **LVGL is 8.4**, not 9. Use LVGL 8 APIs (`lv_obj_create`, `lv_label_create`,
  `lv_obj_set_style_*`, `lv_scr_load_anim`). Many online examples are v9 and won't compile.
- **The microSD card is optional.** The Puck must boot and every app must work with no card or a
  bad card. Never keep settings or Wi-Fi only on the card. See
  [references/adding-an-app.md](references/adding-an-app.md#microsd-card).

## Where things are

```
src/app/        App state machine, settings, fetch scheduling, view models (no LVGL)
src/<module>/   Pure data code per source: weather/, flights/, gtfs/ (URL builders + parsers)
src/ui/         LVGL screens (ui.cpp), first-boot intro (intro.inc)
src/web/        JSON API for the phone page (shared by device and simulator)
src/platform/   esp32/ and desktop/ implementations (Wi-Fi, HTTP, storage, display)
data/           Phone page (index.html, app.js, app.css) + assets, flashed to LittleFS
test/           Native unit tests (test_core/test_main.cpp) and fixtures/
CLAUDE.md       Product brief: hardware, design rules, decisions
DECISIONS.md    Why things are the way they are
```

`CLAUDE.md` is the source of truth for product behavior; read it before changing anything
user-facing.
