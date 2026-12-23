#!/usr/bin/env python3
"""Compare the cost of the render passes between variants of one setting (median ms per pass).

  passes.py scene out.json "set renderer.portalVoxels 0" "set renderer.portalVoxels 1" [--before "weather clear" ...]
      [--pos=x,y,z] [--look=yaw,pitch] [--hour h]
      writes a scene that switches between the variants (4 rounds of 5 frames each, so slow drifts cancel out)
  ./build/voxelgame --settings ... --scene out.json --out dir > run.log
  passes.py read run.log
      prints the medians per pass and variant

`profile` lacks the TAA pass and looks back over old frames, `stats` prints the last frame: hence `waitframes 1; stats`.
"""
import argparse, json, re, statistics

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
sub = ap.add_subparsers(dest="mode", required=True)
s = sub.add_parser("scene")
s.add_argument("file")
s.add_argument("variants", nargs="+", help="console command of each variant")
s.add_argument("--before", nargs="*", default=[], help="commands that set the place up")
s.add_argument("--pos", default="-208.7,259.6,-1805.4")
s.add_argument("--look", default="0,2")
s.add_argument("--hour", type=float, default=10)
r = sub.add_parser("read")
r.add_argument("log")
a = ap.parse_args()

if a.mode == "scene":
    cmd = a.before + ["waitload"]
    for _ in range(4):
        for i, v in enumerate(a.variants):
            cmd += [v, "waitframes 5", "waitload", "waitframes 2", f"echo TAG {i}"] + ["waitframes 1", "stats"] * 5
    num = lambda t: [float(x) for x in t.split(",")]
    json.dump({"size": [640, 360], "shots": [{"name": "end", "pos": num(a.pos), "look": num(a.look), "hour": a.hour, "commands": cmd}]},
              open(a.file, "w"), indent=1)
else:
    tag, passes = None, {}
    for line in open(a.log, errors="replace"):
        if m := re.search(r"info  TAG (\d+)", line):
            tag = m[1]
        if tag and "TAA" in line:
            for name, ms in re.findall(r"([A-Z][A-Za-z() ]+?) ([\d.]+)  ", line):
                passes.setdefault(name.strip(), {}).setdefault(tag, []).append(float(ms))
    for name, v in passes.items():
        print(f"{name:22s}", "  ".join(f"[{t}] {statistics.median(x):7.1f} ms (n={len(x)})" for t, x in sorted(v.items())))
