# Setting up, building, flashing and debugging

## One-time setup (fresh clone)

Needs Python 3.10+ and git. From the repo root:

```bash
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
```

That installs PlatformIO, which downloads the ESP32 toolchain on the first build (a few
minutes, ~1 GB). Libraries are vendored in `lib/` at pinned versions; don't upgrade them
(LVGL must stay 8.4.x).

Optional key for airline tails in Flighty: create `include/api_keys.local.h` (git-ignored) with
`#define LOGOSTREAM_API_KEY "..."`. Without it, the Puck keeps using the key already saved on it.

## Native tests (any OS, no hardware)

```bash
.venv/bin/pio test -e native
```

## Simulator (macOS only)

```bash
./sim --mock      # recorded/generated data, works offline
./sim             # live data
./sim --first-boot  # the birthday intro and Wi-Fi setup
```

A 360×360 round window: click = tap, drag = swipe, hold ~1 s = long press. The settings page is
served at the URL the terminal prints; open it in a browser. On Windows/Linux there's no
simulator; test on the Puck.

## Flashing the Puck (USB-C)

Plug the Puck into the computer with a USB-C **data** cable (it can stay on the Qi charger).

```bash
.venv/bin/pio run -e esp32s3 -t upload      # firmware (any change under src/ or include/)
.venv/bin/pio run -e esp32s3 -t uploadfs    # web files (any change under data/)
```

- Each takes about a minute. The Puck restarts and rejoins Wi-Fi (usually seconds, sometimes up
  to two minutes).
- Settings, Wi-Fi and saved keys survive both. **Never** run a full erase.
- If the upload can't find the port or fails partway: unplug, **hold the BOOT button while
  plugging USB-C back in**, release, and run the upload again. After a BOOT-mode flash, press
  reset or replug to start the new firmware.
- Only one program can use the serial port at a time. Stop any serial monitor before uploading.

## Watching it run (serial log)

```bash
.venv/bin/pio device monitor -e esp32s3
```

Every 10 s the Puck prints heartbeat lines:
- `[hb] up=… screen=… wifi=2 ssid=… ip=… heap=… psram=…` (`wifi=2` means connected; the IP is
  the Puck's address)
- `[cal] …` (Flighty), `[wx] …` (Weather) and `[feed] …` (one per subway feed)
- `[web] GET /path -> 200` for each phone-page request

Add your own `Serial.printf("[x] …\n", …)` lines in ESP32-only code (`src/platform/esp32/`,
`src/main_esp32.cpp`) or log through the status JSON. Things to watch after flashing a new app:
no `Guru Meditation` / `abort()` / reboot loop, `heap=` not shrinking steadily (a leak), and
your fetch succeeding.

## When things go wrong

- **Crash or reboot loop after flashing:** check the serial log for the panic line, fix, reflash.
  To get back to a known-good Puck: `git stash` (or check out the last good commit) and flash
  both firmware and web files.
- **Build error mentioning `lv_…`:** probably an LVGL 9 API; use the LVGL 8.4 equivalent.
- **Phone page says "Customize isn't open":** the session ended (Done, or 10 min idle). Long-press
  the Puck → Customize again.
- **Puck stuck on first-boot setup:** its Wi-Fi was reset. Join `Amaan's Puck Setup` from the
  phone and pick the home network again.
