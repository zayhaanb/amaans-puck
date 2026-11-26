# Amaan's Puck

A round desk display that shows live NYC subway times, the weather and your upcoming flights.
It runs on a DFRobot DFR1221 (ESP32-S3 with a 1.85" 360×360 round touchscreen) and charges on a
Qi pad. Happy birthday, Amaan!

- **Swipe** left/right to switch apps. **Tap** for the next screen in an app.
  **Press and hold** for the menu.
- **Customize** (in that menu) shows a QR code. Scan it with your phone to change favorites,
  apps, brightness, the night schedule and Wi-Fi.

## Make your own apps with Claude

This repo includes a Claude skill (`.claude/skills/puck-app`) that teaches Claude how the Puck
works, so you can just describe the app you want.

1. On a computer, install the [Claude desktop app](https://claude.ai/download) and open the
   **Code** tab (or use Claude Code in a terminal).
2. Ask Claude: *"Clone this repo and set it up for building:"* followed by this repo's URL.
   Open the cloned folder in Claude Code.
3. Plug the Puck into the computer with a USB-C data cable.
4. Describe your app, e.g. *"Make a Puck app that shows the Knicks score during games"*.
   Claude designs the screens with you, writes the code, tests it, and flashes it to the Puck.

Your settings, Wi-Fi and saved keys survive reflashing. If something goes wrong, ask Claude to
flash the last version that worked.

## For developers

```bash
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
.venv/bin/pio test -e native              # unit tests
./sim --mock                              # desktop simulator (macOS)
.venv/bin/pio run -e esp32s3 -t upload    # flash firmware over USB-C
.venv/bin/pio run -e esp32s3 -t uploadfs  # flash the phone settings page (data/)
```

- `CLAUDE.md`: the product brief (hardware, behavior, design rules)
- `DECISIONS.md`: why things are the way they are
- `.claude/skills/puck-app/`: how to add an app, design a screen, build and flash

API keys never go in this repo: see `include/api_keys.h`.

Data: [MTA GTFS-realtime](https://api.mta.info/), [Open-Meteo](https://open-meteo.com/),
your Flighty calendar, airline tails from [Logostream](https://logostream.dev/).
Libraries: LVGL 8.4, ArduinoJson, ESP32_Display_Panel (see `lib/`).
