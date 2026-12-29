#!/bin/bash
# Renders a scene with a copy of the game that holds only two kinds of animals (starts sooner on lavapipe), then a contact sheet.
#   fastscene.sh <workdir> <scene.json> <settings.json> [timeout s] [W,H] [weather] [x,y,z]
# First call: makes <workdir>/fast. Settings that work here: {"world":{"levels":5,"grid":[12,10,12]},"renderer":{"brickBudgetMB":600,"vsync":false,
# "screenshotAccumulateFrames":24}}. Every shot needs its own "pos" ("defaults" does not carry it). Start it in the background: 6 to 15 minutes.
set -e
ROOT=$(cd "$(dirname "$0")/../../../.." && pwd); W=$(realpath "$1"); SCENE=$(realpath "$2"); SET=$(realpath "$3"); N=$(basename "$SCENE" .json)
mkdir -p "$W/fast/build/shaders" "$W/fast/assets"
cp "$ROOT/build/voxelgame" "$W/fast/build/"; cp "$ROOT"/build/shaders/* "$W/fast/build/shaders/"
for f in "$ROOT"/assets/*; do [ "$(basename "$f")" = creatures.json ] || ln -sfn "$f" "$W/fast/assets/$(basename "$f")"; done
[ -e "$W/fast/assets/creatures.json" ] || python3 - "$ROOT/assets/creatures.json" "$W/fast/assets/creatures.json" <<'P'
import json, sys
d = json.load(open(sys.argv[1]))
for k, v in d.items():
    if k == "species": d[k] = v[:2] if isinstance(v, list) else dict(list(v.items())[:2])
json.dump(d, open(sys.argv[2], "w"))
P
cd "$W/fast"; rm -f "$W/$N.png"
timeout "${4:-1500}" xvfb-run -a ./build/voxelgame --settings "$SET" --size "${5:-640,360}" --weather "${6:-clear}" --pos "${7:-650,362,-315}" --scene "$SCENE" --out "$W/$N" > "$W/$N.log" 2>&1
cd "$W/$N" && convert $(ls *.bmp) -append -depth 8 -define png:color-type=2 "$W/$N.png"
