# Checks assets/caves.json without starting the game: does every feature stay within the reach of its grid (D-H4)?
# Usage: python3 docs/history/caves/tools/featurereach.py   (in the repository root; exit code 1 if one is too large)
import json, re, sys
source = open("engine/world/CaveFeatures.cpp").read()
reach = {a: float(b) for a, b in re.findall(r'\{"(\w+)", T::\w+, \{[A-Z, ]+\}, ([\d.]+)f\}', source)}
bad = 0
for biome in json.load(open("assets/caves.json"))["underground"]:
    for own in [biome] + biome.get("rooms", []):
        for key in ("features", "centre"):
            for f in own.get(key, []):
                limit = 110 if key == "centre" else 56 if f.get("large") else 20
                if f.get("on") == "wall": limit -= 9 if limit == 20 else 24
                if f["size"][1] * 10 * reach[f["type"]] > limit + 1e-3:
                    bad += 1
                    print(biome["name"], own["name"], f)
print("too large:", bad)
sys.exit(bad > 0)
