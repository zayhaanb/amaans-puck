#!/bin/bash
# Run the simulator's screenshot tour and build a contact sheet.
#   tools/shots.sh [--mock] [--first-boot]   -> build/shots[_mock]/ + build/sheet*.png
cd "$(dirname "$0")/.."
make -s -j8 sim || exit 1
tag=live; [[ " $* " == *" --mock "* ]] && tag=mock; [[ " $* " == *" --first-boot "* ]] && tag="${tag}_firstboot"
dir=build/shots_$tag
rm -rf "$dir" build/shot_nvs.json
./build/sim/subway_sim "$@" --state build/shot_nvs.json --port 8091 --shots "$dir" > "build/shots_$tag.log" 2>&1 &
pid=$!
for _ in $(seq 1 80); do kill -0 $pid 2>/dev/null || break; sleep 0.5; done
kill $pid 2>/dev/null
grep -E "shots|error|Error" "build/shots_$tag.log"
.venv/bin/python tools/contact_sheet.py "$dir" "build/sheet_$tag.png" 5
