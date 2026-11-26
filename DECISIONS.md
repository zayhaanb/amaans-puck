# Decisions

Non-obvious choices, newest last.

## 2026-10-28 — Setup

- **MTA realtime feeds need no API key.** `nyct/gtfs-jz` and `nyct/gtfs-bdfm` returned
  HTTP 200 with protobuf bodies and no `x-api-key` header.
- **Python tooling lives in a project venv (`.venv/`)** with platformio, protobuf,
  gtfs-realtime-bindings, requests, qrcode. Nothing installed globally.
- **The simulator window uses native AppKit, not SDL2.** `brew install sdl2` fails because
  the Mac's Command Line Tools are too old for macOS 26 (updating them needs the owner's
  password), and building SDL from a source tarball was blocked. AppKit ships with macOS,
  so the desktop display/mouse layer is a small Objective-C++ file behind the same platform
  interface. Behavior matches the spec: a 360×360 window, a circular mask, and mouse mapped to touch.
- **Vendor bundle is incomplete.** `lib/` only contains the ST77916 LVGL demo (pincfg.h,
  lv_conf.h, scr_st77916.h). The demo targets Arduino-ESP32 core 3.x with
  ESP32_Display_Panel 0.1.4 + ESP32_IO_Expander 0.0.2 + LVGL ≤8.4.0. Libraries are pinned
  through PlatformIO instead (`lvgl/lvgl@8.4.0`).

## 2026-10-28 — Data + shared logic

- **Hewes St labels (MTA station list):** stop `M14`, North = "Outbound", South = "Manhattan".
  "Manhattan-bound" favorites use `dir = 'S'`. Routes serving it per static GTFS: J, M (the Z skips it).
- **Feed map corrections, verified live:** the 7 is in `nyct/gtfs` (`nyct/gtfs-7` now returns
  S3 `NoSuchKey`), and the Franklin Av shuttle (FS) is in `nyct/gtfs-bdfm`, not `-ace`.
  The station table generator encodes this; the firmware never hard-codes feeds.
- **Stations are keyed by GTFS parent stop ID, not complex.** Direction labels in MTA's list are
  per stop, so a complex (e.g. Times Sq) appears as several searchable entries, one per line group.
- **Station route list = routes seen in static GTFS stop_times ∪ "Daytime Routes".** This includes
  late-night/weekend service so those lines can be picked as favorites.
- **Bullet letter color comes from GTFS `route_text_color`** (black on N/Q/R/W yellow), matching
  MTA signage, rather than always white.
- **Hand-rolled protobuf decoder instead of nanopb.** We only need ~8 fields; nanopb would need
  callbacks for every repeated/nested field plus a generator step (protoc). The decoder is
  ~150 lines, has no dependencies, skips unknown fields (incl. NYCT extensions), rejects
  truncated/garbage input, and is unit-tested against synthetic and recorded feeds.
  Arrivals at stations that aren't in any favorite are dropped at decode time to save RAM.
- **Mock feeds** (`mock_feeds/*.pb`) were recorded at 3am, when the M doesn't run. `tools/make_mock.py`
  appends synthetic M and J trips at Hewes St so every view has data. The simulator shifts
  times by (now − header timestamp) and restarts the replay when it runs out.
- **"Departed" grace:** a train stays listed (as "Now") until 20 s after its arrival time.
  With a walk time set, trains arriving in less than the walk time are hidden; a train arriving
  exactly at the walk time is shown.
- **Fetch scheduling:** visible favorite's feeds every 30 s, others every 180 s, failed visible
  feeds retried after 15 s; data older than 90 s shows "Updated X min ago". If one of two feeds
  has never loaded and is failing, the screen is marked stale rather than silently showing
  half the trains.
- **Night "off" mode:** the first tap only wakes the screen for 30 s (and doesn't change the view).

## 2026-10-28 — Simulator

- **`./sim` is a shell script → `make` → `build/sim/subway_sim`.** PlatformIO's native platform
  can't link Objective-C++/AppKit cleanly, so the simulator uses a small Makefile compiling the
  same `src/{app,gtfs,stations,web,ui}` + `lib/lvgl` + `src/platform/desktop`.
- **Mock feeds moved to `mock_feeds/`** so the `./sim` launcher can live at the repo root.
- **A brand-new simulator boots already "connected" to a simulated "Home WiFi"** so live trains
  show right away. `./sim --first-boot` (or key F / menu "Reset Wi-Fi") shows the first-boot flow.
  Simulated networks accept any 8+ char password except `wrongpass` (to exercise the failure screen).
- **Simulator HTTP uses NSURLSession** (no libcurl/Homebrew); the settings web server is a ~100-line
  POSIX socket server (one request at a time, `Connection: close`) calling the shared `web::handle`.
- **Big numerals:** Montserrat 48 is the largest built-in LVGL font and LVGL 8.4 didn't render
  `transform_zoom` on labels. Large text is drawn at 48 px onto a canvas and scaled as an image.
  If the device's frame rate suffers, generate real large fonts with lv_font_conv
  (blocked tonight; npx downloads were not allowed).
- **Montserrat lacks "·" and "…"**, so on-screen strings use ASCII ("-", "...").
- **Direction order:** the Manhattan-bound side is listed first/top (south for Hewes St);
  otherwise north first.
- **Countdown Ring scale:** a full ring = 20 minutes away. Dual ring: outer = first direction
  (line color), inner = other direction (light gray).
- **`--shots DIR`** runs a scripted tour that saves a PNG of every view/screen (`tools/shots.sh`
  makes a contact sheet). Used to check layouts without clicking through by hand.

## 2026-10-28 — ESP32 platform layer (compile-only)

- **Arduino core 2.x for now (`espressif32@6.9.0`).** The vendor demo targets Arduino-ESP32 3.x
  (ESP32_Display_Panel 0.1.4). Tonight only needed a compiling target with stub display/touch,
  so the standard PlatformIO platform was used. At bring-up, either port the demo's ST77916 init
  to core 2.x, or switch to the community pioarduino platform (core 3.x); the only core-specific
  code outside the display driver is the backlight LEDC calls in `esp32_platform.cpp`.
- **Wi-Fi credentials live in our NVS namespace** (`WiFi.persistent(false)`), so "forget network"
  and factory reset are one `Preferences` operation and nothing lingers in the driver's NVS.
- **Captive portal:** `DNSServer` answers every name with the AP IP; known OS probe URLs
  (`/generate_204`, `/hotspot-detect.html`, …) get a 302 to `http://192.168.4.1/`; unknown paths serve the page.
- **TLS:** `WiFiClientSecure::setInsecure()` for the MTA endpoint (TODO: pin the CA).
- **Watchdog:** task WDT, 30 s, on the UI loop and the fetch task. The fetch task runs on core 0.
- **Clock not set yet** (no NTP) → `epochNow()` returns 0 → no fetches and "Loading trains...".

## 2026-11-05 — Hardware arrived: display driver, core 3.x

- **Board identified without flashing** (esptool `flash_id` + factory boot log): ESP32-S3 rev v0.2,
  16MB QIO flash, 8MB octal PSRAM. The factory firmware (`demo_mjpeg`, ESP-IDF 5.4.1) brings up the ST77916
  with LCD RST on GPIO 47 and the CST816S touch (IC id 182) on INT 41 / RST 40. These match
  `lib/ST77916_LVGL_DEMO/pincfg.h`, so that pin map is used. Still to confirm by eye on our first flash.
- **Factory firmware backed up selectively** (`tools/backup_flash.py`; output in `backups/factory/`, gitignored).
  Reads over the board's built-in USB serial port run at ~11 KB/s with esptool 4.5, 4.8 and 5.0 alike,
  so a full 16MB dump would take ~25 min. The script saves the first 64KB, the app image at its real size
  (2.1MB, checksum and SHA-256 validated), and any non-blank 64KB blocks of data partitions
  (the 4MB `storage` partition is empty). Restore recipe: `backups/backup.log`.
- **Switched the firmware to Arduino-ESP32 core 3.0.7** via the pioarduino platform (release 51.03.07),
  because ESP32_Display_Panel 0.1.4, which DFRobot's demo uses, needs core ≥ 3.0.
- **ESP32_Display_Panel 0.1.4 and ESP32_IO_Expander 0.0.2** are vendored from esp-arduino-libs git tags.
  The PlatformIO registry only has 2023 builds without ST77916 support. Examples/docs are stripped.
- **Driver = DFRobot's demo setup:** the library's default ST77916 init (the demo's custom table is
  commented out there too), `invertColor(true)`, 50 MHz QSPI, 72-row internal-RAM buffer, and an async
  flush finished in the refresh callback. The backlight moved into the driver (`ESP_PanelBacklight`,
  13-bit LEDC), and the backlight stays off until init completes.
- **`board_upload.maximum_size`** is set to the app0 partition size (the DevKitC-1 profile assumes 8MB).
- **esptool 5.0.2** is installed in `.venv` (used by the backup script; PlatformIO uses its own bundled copy).
- **Display init = the factory firmware's own table** (`kInitFactoryV2`, recovered from the backup by
  `tools/find_factory_lcd_init.py`). The library default and DFRobot's demo table garbled the image;
  the community V2 ESPHome table drew it, but with vertical streaks. The factory firmware carries two
  tables (a tuned DFRobot-family one and the V2-family one), and the V2 one matches this board.
- **The faint vertical streaks on black are this panel's hardware.** With the factory demo restored, the
  owner saw the same streaks, so we stopped tuning registers. Development continues on this unit; the
  finished firmware goes on a second display. If the second panel is clean, no change is needed; if it
  shows the same, consider a very dark gray background instead of pure black.

## 2026-11-05 — On-device testing fixes

- **Device web server only answers requests arriving on its own hotspot** (local IP == soft-AP IP).
  On-device testing showed the settings page and API (including factory reset) were reachable from
  anyone on the home network. The spec makes the per-session hotspot password the access control.
  The simulator is exempt: it is reached over the LAN by design.
- **Core 3.x WebServer dispatches through `canHandle(WebServer&, …)`**: a catch-all handler must
  override that overload (the legacy one alone matches nothing → every page 404).
- **The fetch task is not on the task watchdog.** One HTTPS request can take ~30 s on a slow network.
  HTTP is bounded (8 s connect, 10 s I/O, 20 s body), and the loop reboots if one fetch is stuck > 120 s.
- **Wi-Fi backstop reconnect only after 60 s of continuous disconnection.** Some networks take
  30 s+ to associate; the old forced retry every 30 s kept interrupting them.
- **Known:** the Wi-Fi scan for the setup and settings pages blocks the main loop for ~3 s (screen pauses).
  Acceptable for now; make it async if it bothers anyone.

## 2026-11-05 — Design refinements (owner's notes)

- **Name: "Amaan's Puck".** Setup hotspot `Amaan's Puck Setup` (open), Customize hotspot
  `Amaan's Puck XXXX` (last 4 hex of the MAC, per-session WPA2 password), DHCP hostname `amaans-puck`.
  Defined once in `include/version.h`. Wi-Fi QR fields are escaped (`\ ; , : "`) for the apostrophe-safe join code.
- **"Phone Settings" → "Customize"** (menu button and on-device screen title). The phone page title is the device name.
- **First boot:** "Happy Birthday / Amaan", "Scan the QR Code and connect to Wi-Fi", network name, and
  "or open 192.168.4.1" (the simulator shows its LAN URL) in case the captive page doesn't pop up.
- **Feeds that have never loaded retry every 3 s** (visible or not) until they load; after that the normal
  30 s visible / 3 min background schedule applies, and a loaded feed that fails retries after 15 s.
- **Every favorite gets Big Bullet → Countdown Ring → Departure Board** (default Big Bullet). The
  Both Directions view is removed; a saved `"view":"both"` falls back to Big Bullet. Adaptations: Big
  Bullet's "then" row lists trains in the same direction as the next train; rings take the next train's
  line color when no line is set; the two-direction ring shows each row's next line as a mini bullet.
  CLAUDE.md's favorites table was updated to match.
- **Page dots are on LVGL's top layer** so they stay fixed while favorites slide.

## 2026-11-05 — Apps: Subway + Flighty

- **Apps are pages.** Swipe = next/previous app; tap = next item inside the app. Page dots
  count apps; Subway shows "2 / 3" for the favorite, Flighty "2 / 5" for the flight. Taps
  cross-fade, app switches slide. Settings: `apps: [{id, on}]` in page order; settings saved
  before apps existed migrate with both apps on.
- **Each Subway favorite has exactly one view** (chosen on the phone; default Big Bullet).
  The starred favorite is Subway's default. **Boot always opens the defaults** (first app,
  starred favorite, next flight) rather than the last position; this replaces "persist the
  current favorite and view" from the original brief.
- **Flighty source = the published calendar.** Verified against the owner's real
  iCloud-published Flighty calendar (32 events): summaries carry `Name:` for friends,
  zero-width spaces around `→`, and `FLIGHT CANCELED:`; descriptions carry airline, cities,
  seat (own flights) and local times with zone names, using NBSP / narrow-NBSP spacing.
  Times are `TZID=` the departure airport with full VTIMEZONE definitions, so the device
  resolves them with its own small RRULE/RDATE evaluator (`src/flights/ics.cpp`); all 32
  UTC times matched Python's zoneinfo. UTC-only events display in the Puck's local time.
- **Canceled flights are hidden** (Flighty adds the replacement as its own event). Landed
  flights stay listed for 30 min ("Landed"). Friend names display capitalized.
- **"Mine" = no name prefix.** In the owner's calendar, Amaan's own flights are tagged as a friend
  (`amaan:`). If Amaan links his own Flighty calendar, his flights become "Your flight".
- **Calendar refresh:** every 5 min while Flighty is on screen, 15 min otherwise; 30 s
  retries until the first successful load, then 5 min. A response without
  `BEGIN:VCALENDAR` is reported as "not a calendar (check the link)".
- **Device HTTP now uses `writeToStream`** (de-chunks iCloud's chunked responses), follows
  redirects, and caps bodies at 4 MB / 25 s.
- **The calendar link isn't in the repo.** The test fixture (`test/fixtures/flighty_sample.ics`,
  from `tools/make_flighty_fixture.py`) copies only the real export's format and its public
  VTIMEZONE data; names, codes and IDs are synthetic.

## 2026-11-05 — Flighty tails, new Subway defaults

- **Subway defaults: Hewes St, all lines, both directions — Big Bullet, then Countdown Ring.**
  Devices still holding an earlier build's untouched seed list (2026-10-28 or 2026-11-05 seeds)
  are moved to the new defaults on boot; any customized list is left alone.
- **Tail images from Logostream**, with the owner's key built into the firmware
  (`include/api_keys.h`; the recipient needs no account). Probed live: `GET
  https://airlines-api.logostream.dev/airlines/iata/{IATA}?variant=tail&key=…` returns a
  transparent 200×155 PNG (5–21 KB); unknown airlines get a generic tail rather than an error.
  The key is passed as `key=` (the docs also mention an `x-api-key` header).
- **Fetched once per airline per boot**, kept in RAM (not flash), flight on screen first, up to
  the next 12 flights; a response that isn't a PNG is retried after 2 min × failures (max 1 h).
  About 10 requests per boot against a 20,000/month free quota.
- **Decoded once on the device** with LVGL's bundled lodepng (`LV_USE_PNG`), area-averaged
  down to 100 px tall into LVGL true-color + alpha, and cached for the session (~40 KB each in
  PSRAM), so redraws never decode or zoom.
- **Flighty page:** friend's name on top (friends only), tail as the centerpiece (airline code
  until it downloads), route with progress line, flight number, departure → arrival times,
  countdown. Date, cities, seat, "Your flight" and the "n / m" counter are removed; a footer
  appears only for No Wi-Fi / stale data.
- **LVGL 8.4 bug worked around:** starting a screen load while another is animating crashes
  (`lv_scr_load_anim` repositions a NULL screen). The UI defers rebuilds until the current
  transition finishes (≤ 260 ms). Found when a tail arrived mid cross-fade.
- **Simulator `--mock`** still fetches tails from Logostream over the network.
- **Flighty layout v3 (owner's notes):** departure/arrival times removed; the "n / m" flight
  count is back at the bottom (a No Wi-Fi / stale warning takes its place when present); the
  flight number is the countdown's size (Montserrat 24); on my flights (no name label) the tail
  is 128 px tall instead of 100 and sits higher. Decoded tails are cached per airline *and* height.

## 2026-11-06 — Auto rotate

- **Settings:** `rotate: {on, seconds}` (5–300 s, default 10, off) and `apps[].screens`
  (0 = all; clamped 0–50). The phone page steps time through 5 s … 5 min and screens through
  1…n then "All" (n = number of favorites for Subway, 20 for Flighty).
- **Order:** the current app's screens up to its limit, then the next enabled app *that has
  something to show*, starting at its first screen (Subway favorite 1, Flighty's next flight).
  Within an app the step cross-fades; changing apps slides like a swipe.
- **The limit applies to rotation only**; tapping still reaches every favorite/flight.
- **Touch pauses rotation** for max(30 s, one interval), so it never jumps right after a tap.
  No rotation while the menu, Customize, setup or Wi-Fi screens are up, or while the night
  schedule has the screen off; returning starts a fresh interval.
- **Timing uses uptime** (monotonic), not wall-clock time, so NTP corrections can't cause a burst
  of steps.
- `/api/status` now reports the current `app` and `screen` (diagnostics).

## 2026-11-06 — Weather app

- **Open-Meteo** (no key): one forecast request (current + 96 hourly + 4 daily, `timezone=auto`,
  unix times) of ~3 KB; refreshed every 10 min while Weather is on screen, 20 min otherwise,
  30 s retries until the first load then 5 min; stale after 90 min.
- **Three views, tap cycles them:** current conditions (large drawn icon, big temperature,
  conditions, feels-like, today's high/low, rain chance or wind/humidity), hourly (next 6 hours
  from "Now", icon, temperature, rain chance ≥ 10%, temperature trend line), 3-day (today + 2:
  icon, rain chance ≥ 20%, low–high range bar on a shared scale). Auto rotate counts them as
  Weather's 3 screens.
- **Icons are drawn from LVGL shapes** (sun + rays, crescent moon, layered clouds, rain streaks,
  snow dots, lightning, fog bars) so they scale cleanly; the built-in Montserrat fonts have no
  weather glyphs and no "°", so a small drawn ring stands in for the degree sign.
- **Location is set by name on the phone** (default: Williamsburg, at Hewes St). The phone is on
  the Puck's hotspot with no internet, so the page asks the Puck (`POST /api/geocode`), which
  queries Open-Meteo's geocoding API. The search blocks the Puck's main loop for ~1 s, only
  while someone is searching. °F/°C (mph / km/h) toggle.
- **Apps new to a device now arrive turned on** (previously: off), appended to the user's order,
  so a firmware update that adds an app shows it. Default order: Subway, Weather, Flighty.
- **Fixed:** the Flighty calendar-link field was unstyled (`input[type=url]` was missing from
  the input CSS).

## 2026-11-06 — microSD card

- **A 512 MB microSD card is installed but unused.** Everything lives in internal flash (NVS for
  settings, LittleFS for web assets; ~20% of the 10 MB app slot used) or RAM (tails, calendar,
  forecast). No built-in app needs the card.
- **Reserved for the planned "build your own app" Claude skill** (user-built app assets, data,
  persistent caches, logs). Constraint: the card stays optional; the Puck must behave the same
  with no card. Wiring and a possible GPIO1 conflict are noted in CLAUDE.md → Hardware.

## Confirm prompts are in-page, never window.confirm (2026-11-24)
The settings page usually opens in iOS's captive-portal mini browser (it pops up on joining
the hotspot). That browser ignores `window.confirm()`/`alert()` and returns "no" immediately,
so Factory reset, Restart, Forget Wi-Fi and Delete favorite silently did nothing. `ask()` in
`data/app.js` shows an in-page sheet instead. Don't use native dialogs anywhere on the page.

## Setup join flow: the phone waits for the result (2026-11-24)
The setup page polls `GET /api/wifi/join` (`none|connecting|connected|failed` + SSID) after
Connect and shows a spinner. On failure it returns to the form with the error so another
network or password can be tried; on success it shows "Connected". To make that visible,
the setup hotspot stays up 5 s after the join succeeds. The device's result screen times
out on uptime, not epoch time: before the first join there is no NTP, so epoch time is 0
and the old "Couldn't join" screen never went away.

## Customize "Done" closes the iPhone's captive-portal sheet (2026-11-26)
Done used to turn the hotspot off inside the request, so the reply never reached the
phone and iOS left the captive-portal sheet open. Now Done replies, the Puck answers
captive-portal probes with the real "Success" responses for 4 s, the page loads
`captive.apple.com/hotspot-detect.html` (which our DNS points at the Puck) so iOS
sees the network as online and closes the sheet, and then the hotspot shuts off.

## Flighty how-to is the one page served on the home network (2026-11-26)
Flighty's "Add your calendar" screen shows a QR to `http://<Puck IP>/flighty`, a
self-contained how-to (Calendar app → Flighty Calendar Sync → Public Calendar link →
Customize). It opens in Safari, not the captive-portal sheet, so it can stay open while
switching between Flighty and Calendar. `web::isPublicPath` allows only `GET /flighty`
without the Customize hotspot; settings and the API still need the hotspot. Chosen over
a public web host so nothing is hosted elsewhere; the catch is that it needs the phone on the
same Wi-Fi and a network that lets devices reach each other. If Amaan's network blocks
that, host data/flighty.html publicly and point FlightPage::helpUrl at it.

## Customize opens over the home Wi-Fi, hotspot as fallback (2026-11-26)
Owner's call: no hotspot hop for everyday settings. Customize shows a QR for
`http://<Puck IP>/?k=<16-char session key>`; that request sets an HttpOnly session cookie and
redirects to `/`, and every home-network request needs the cookie (`web::handle`, tested).
The key dies on Done or 10 min idle, so access still means standing at the Puck. Tapping
the QR switches the session to the old hotspot flow, for networks that isolate clients
(common on managed/building Wi-Fi). Trade-off: the settings traffic is plain HTTP on the
home network, so anyone on that network who can sniff it could read the calendar link or
replay the cookie during an open session. That's acceptable for a desk clock; the
hotspot path is unchanged.

## Public repo + app-building skill; keys live on the Puck (2026-11-26)
Owner's call: the repo is public on GitHub so Amaan can clone it without an invite, and
the Customize page links to it. Before going public: the Logostream key moved to the git-ignored
`include/api_keys.local.h` and is saved on the Puck (NVS `logo_key`, kept through factory
reset), so builds from the public repo still load airline tails. Real first names in the
sample calendar were replaced. The public history starts from one fresh commit, so the
key in older local commits never reached GitHub. The skill (`.claude/skills/puck-app`) is
project-scoped, so any Claude Code session opened in the clone picks it up.
