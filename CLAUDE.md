# Subway Clock — Project Brief

A birthday gift: a round desk display that shows live NYC subway arrival times.
It must "just work" for the recipient in NYC. He is semi-technical and can reflash
over USB-C if needed, but day-to-day use must need no help from the builder.

## Hardware

- **Board:** DFRobot DFR1221 (ESP32-S3R8, 8MB octal PSRAM, 16MB flash).
  Reportedly a rebadged Guition JC3636W518; V1 and V2 use different display/touch pins.
  **Confirm the board version on arrival before trusting any pin map.**
- **Display:** 1.85" round TFT, 360×360, ST77916 driver (QSPI)
- **Touch:** CST816 capacitive
- **Power:** Qi wireless (confirmed it runs off Qi alone), USB-C for flashing and debug
- **microSD:** a 512 MB card is installed (owner, 2026-11-06). 4-bit SD_MMC wiring per the vendor
  `pincfg.h`: D0 GPIO2, D1 GPIO1, D2 GPIO6, D3 GPIO5, CLK GPIO3, CMD GPIO4. **Not used by the
  firmware yet.** Reserved for the future app platform (see "Roadmap"). The ESPHome V2 config
  reads battery voltage on GPIO1 (= SD D1): confirm the board doesn't use GPIO1 for that before
  enabling 4-bit mode (1-bit mode needs only D0/CLK/CMD).
- **Enclosure:** custom 3D-printed MagSafe cradle (separate workstream)
- **Vendor resources:** https://wiki.dfrobot.com/DFR1221. The library bundle includes
  ESP32_Display_Panel, ESP32_IO_Expander, LVGL 8.4.0, lv_conf.h, and an ST77916 LVGL demo.
  A community ESPHome config for V2 (useful as a pin reference):
  https://github.com/AdamM68/DFR1221-esphome-HA
- **Flashing tip:** if upload fails or the port flickers, hold BOOT while plugging in USB-C.

## Toolchain

- PlatformIO (CLI), Arduino framework on espressif32
- Vendor the DFRobot library bundle into `lib/` and pin LVGL to 8.4.x to match it.
  Do not let library versions float.
- Target env settings to verify against the board: 16MB flash, octal PSRAM
  (`qio_opi`), `BOARD_HAS_PSRAM`, `ARDUINO_USB_CDC_ON_BOOT=1`,
  a 16MB partition table with one large app partition plus LittleFS (no OTA slots)
- A `native` env for unit tests of pure logic
- A desktop simulator (see "Simulator" below)
- No OTA. Keep a simple documented reflash path (prebuilt binary + one command).

## Data sources (verify current URLs and terms before relying on them)

- **Realtime:** MTA GTFS-realtime subway feeds (protobuf), split by line group, e.g.
  `nyct/gtfs-jz` (J/Z), `nyct/gtfs-bdfm` (B/D/F/M), `nyct/gtfs-ace`, `nyct/gtfs` (1–6, S),
  `nyct/gtfs-nqrw`, `nyct/gtfs-l`, `nyct/gtfs-g`, `nyct/gtfs-7`,
  under `https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/`.
  Check whether an API key is currently required.
- **Static:** MTA subway GTFS (stops.txt, routes.txt) plus MTA's station list, which
  includes per-station north/south **direction labels** (e.g. "Manhattan" vs
  "Jamaica / Middle Village"). Use these labels in the UI, never generic "Uptown/Downtown."
- **Stop IDs:** platform stop IDs carry an N/S suffix. Direction filtering = suffix match.
- **Decoding:** nanopb with gtfs-realtime.proto. The NYCT extension proto is optional;
  standard fields are enough for arrival times.

## Core concept: favorites

A favorite = **station (required) + line (optional) + direction (optional)**,
plus an optional **walk time** (minutes): trains arriving sooner than that are hidden.
Each favorite shows one of three views, chosen when it's added (owner's call, 2026-11-05):
**Big Bullet** (big line bullet + minutes to the next train), **Countdown Ring**, **Departure Board**.
Each view adapts to what the favorite covers:

| Favorite | Big Bullet | Countdown Ring | Departure Board |
|---|---|---|---|
| Station only | Next train of any line, either direction; "then" = same direction | Two rings, one per direction; rows show each direction's next line | Grouped by direction |
| Station + direction | Next train of any line | One ring in that train's line color | Next 4, mixed lines |
| Station + line | Next train of that line, either direction | Two rings, one per direction | Grouped by direction |
| Station + line + direction | Next train | One ring | Next 3 |

A station-only favorite may need multiple feeds (e.g. Hewes St = J/Z feed + BDFM feed).

## Apps (owner's call, 2026-11-05)

The Puck is a set of **apps**, each a full-screen page: currently **Subway** and **Flighty**.
Which apps are on, and their order, is set on the phone page; boot opens the first app.

- **Subway:** favorites as above. Each favorite shows **one** view, picked when it's added
  (Big Bullet / Countdown Ring / Departure Board). The starred favorite is the one Subway opens to.
- **Flighty:** reads a public calendar exported by the Flighty app (Flighty's calendar sync,
  e.g. published via iCloud as a `webcal://` link). Event formats: mine `✈ BUF→EWR • UA 3715`,
  a friend's `Jordan: ✈ ORD→PHX • UA 455`, `FLIGHT CANCELED: …` (hidden). Opens on the next
  upcoming flight; settings: calendar link, "Show friends' flights".

## Interaction

- **Swipe left/right:** move between apps (slide animation, page dots = apps)
- **Tap:** next item in the current app (next favorite / next flight)
- **Long press (~1s):** open the on-device settings menu
- Boot opens the first app, on Subway's starred favorite / Flighty's next flight
- **Auto rotate** (phone toggle, off by default): advances every N seconds (5 s–5 min) through
  each app's screens, then to the next app's first screen. Per-app limit on how many screens
  rotation shows (e.g. Flighty: 3; manual taps still reach all). Apps with nothing to show are
  skipped; a touch pauses rotation for max(30 s, one interval); no rotation in menus or with the
  screen off at night.

## Wi-Fi and settings architecture

The recipient's home network is a normal WPA2 network (SSID + password). Nothing is
hosted externally.

- **First boot / no saved Wi-Fi:** "Happy birthday!" setup screen; device runs hotspot
  `Amaan's Puck Setup` with a captive portal for entering home Wi-Fi.
- **Customize session (from the on-device menu; owner's call 2026-11-26: home network first):**
  1. On home Wi-Fi, the display shows a QR for `http://<Puck IP>/?k=<per-session key>`. The phone
     opens it in Safari over the home network; the key is swapped for a session cookie. Requests
     from the home network without a valid key get 403 (except the public Flighty how-to).
  2. **Fallback:** tapping the QR (or a Puck that isn't on Wi-Fi) starts the hotspot
     `Amaan's Puck XXXX` with a random per-session WPA2 password (AP+STA, sharing the STA's
     channel), a Wi-Fi join QR and captive-portal redirect, for networks that block
     phone-to-device traffic. Hotspot requests are trusted (its password is the access control).
  3. Train times keep updating throughout.
  4. Session ends on **Done** (page or device) or ~10 min idle; the key stops working and the
     hotspot (if used) shuts off.
  Either way, scanning the Puck's screen (physical presence) is the access control.
- **Settings page sections:**
  - **Apps:** turn apps on/off, reorder (first = opens at boot)
  - **Auto rotate:** on/off, time per screen, screens per app (All / 1…n)
  - **Subway favorites:** add (station search → Line chips: All / lines at that station →
    Direction chips: Both / station-specific labels → View), edit, delete, drag to reorder,
    set the default (starred) favorite, walk time per favorite
  - **Flighty:** calendar link, show friends' flights, load status
  - **Display:** brightness, night schedule (start/end, dim or off), 12/24h clock
  - **Wi-Fi:** current network + signal; change network (scan + password; result shown on
    the device screen since switching may drop the hotspot); forget network (confirm →
    reboot into first-boot setup)
  - **Device:** status (firmware version, last successful update, signal, uptime, IP, MAC),
    backup/restore settings as a JSON file, restart, factory reset (confirm prompts)
- **On-device menu (long press):** Customize (starts the hotspot session),
  brightness, reset Wi-Fi, restart. Keep it minimal; the phone page is the main UI.
- **Web assets** (HTML/CSS/JS, station list JSON) live in LittleFS. Station search runs
  in the phone's browser against the served station list. Settings saved via a small JSON
  API; favorites and settings persist in NVS.

## Reliability requirements (non-negotiable for a gift)

- Auto-reconnect on Wi-Fi loss; hardware watchdog reboot on hangs
- Fetch schedule: visible favorite every 30s, others every few minutes, per feed not per favorite
- Cache last good data; show "updated X min ago" rather than blanking on fetch failure
- Clear states: no Wi-Fi, feed unreachable, no trains scheduled
- NTP time with `EST5EDT,M3.2.0,M11.1.0`; night schedule uses local time
- Before gifting: wipe the builder's Wi-Fi credentials so it boots into setup

## Simulator (temporary, until hardware arrives)

Goal: run the full product on the builder's Mac with one command.

- **Display:** LVGL desktop build (SDL2) in a 360×360 window with a circular mask
  matching the real screen. Mouse maps to touch: click = tap, drag = swipe,
  hold ~1s = long press.
- **Same code:** app logic, gtfs decode/filter, favorites, and UI are shared with the
  firmware. Only a thin platform layer differs (display/touch, HTTP client, storage,
  web server, Wi-Fi). Define these as interfaces with ESP32 and desktop implementations.
- **Data:** live MTA feeds via the desktop HTTP client by default; a `--mock` flag uses
  recorded/sample feeds so it works offline.
- **Settings page:** the simulator embeds a local web server (e.g. a header-only C++
  HTTP library) serving the **same** LittleFS web assets and the **same** JSON API as the
  device. Changes apply live in the simulator window.
  - Open it on the laptop at `http://localhost:<port>`, or from a phone on the same
    network at `http://<laptop-ip>:<port>`.
  - The "Customize" screen shows a QR code for the laptop URL instead of a Wi-Fi
    join code. Hotspot behavior itself is simulated (state + screens), not real.
- **Wi-Fi screens:** simulated states (connected, disconnected, scanning, forget network)
  so every screen and flow can be exercised.
- **Storage:** NVS emulated with a JSON file in the project directory.

## UI design reference

Round 360×360, black background, Inter-style sans with tabular numerals.
Route bullets: solid circles in official line colors with a white letter.
Views: Big Bullet, Countdown Ring, Departure Board, First-Boot Setup
("Happy Birthday / Amaan" + join `Amaan's Puck Setup`). Keep text clear of the circular edge.
The device is called **Amaan's Puck** (setup hotspot `Amaan's Puck Setup`, Customize hotspot
`Amaan's Puck XXXX`); the on-device menu's phone settings entry is **Customize**.

## Suggested module layout

```
src/
  app/        state machine, favorites -> view mapping, scheduler
  gtfs/       nanopb decode + filtering (stop, route, direction, walk time)
  stations/   generated station table (names, lines, feeds, direction labels)
  ui/         LVGL screens, gestures, settings menu, empty/error states
  web/        JSON API handlers (shared by device and simulator)
  platform/
    esp32/    display, touch, wifi (AP+STA, captive portal), http, NVS, web server
    desktop/  SDL2 display/mouse, http client, JSON-file storage, local web server
  main_esp32.cpp
  main_desktop.cpp
data/         LittleFS assets: settings page + stations.json
tools/        Python: build station table from static GTFS; prototype feed parser
test/         native unit tests
```

## Build order

1. **Repo + envs:** PlatformIO project; a blank firmware compiles for the ESP32-S3 target.
2. **Python tools:** generate the station table; prototype a feed parser that prints live
   arrivals for Hewes St in all four favorite combinations.
3. **Shared logic with native tests:** decode/filter, favorite → views, scheduler, cache.
4. **Simulator:** all views, gestures, on-device menu, settings page + API, simulated Wi-Fi.
5. **On hardware:** flash the DFRobot demo to confirm display, touch, and board version;
   then the ESP32 platform layer (display, touch, AP+STA hotspot, captive portal, fetch).
6. **Gift prep:** 48h+ soak test on Qi power, wipe credentials, final flash.

## Roadmap

- **Done (2026-11-26): a Claude skill that lets the recipient build his own apps**:
  `.claude/skills/puck-app/` in this repo, which is public on GitHub and linked from the bottom
  of the Customize page. Keep the skill's checklist (`references/adding-an-app.md`) in sync when
  app wiring changes. Keep the app structure easy to extend: each app = settings entry +
  fetch job + view model + LVGL page + phone-page section (see Subway / Weather / Flighty).
- **The microSD card is for that platform:** e.g. user-built app assets (images, fonts, data
  files), app configs, caches that survive reboots, and long-term logs. Rules when it's used:
  the card must stay **optional** (the Puck boots and every built-in app works with no card or a
  bad card), mount read-mostly, never put settings or Wi-Fi credentials only on the card, and
  handle a card that's removed while running.

## Working agreements

- Verify hardware and API details against primary sources; don't assume from memory.
- Keep the station table and feed list generated, not hand-written.
- Small, testable modules; native tests for anything that doesn't touch hardware.
- Commit after each working milestone. Log non-obvious choices in DECISIONS.md.
