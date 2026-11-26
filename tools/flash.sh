#!/bin/bash
# Flash firmware + web assets (LittleFS) to the clock over USB-C.
# NOT yet tested on hardware. If upload fails or the port flickers, hold BOOT
# while plugging in USB-C, then run this again.
#   tools/flash.sh            build + flash firmware and web assets
#   tools/flash.sh --monitor  ...then open the serial monitor
set -e
cd "$(dirname "$0")/.."
.venv/bin/pio run -e esp32s3 -t upload
.venv/bin/pio run -e esp32s3 -t uploadfs
if [[ "$1" == "--monitor" ]]; then .venv/bin/pio device monitor -e esp32s3; fi
