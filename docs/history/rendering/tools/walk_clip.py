#!/usr/bin/env python3
"""Film a camera move frame by frame (deterministic, any speed of the machine) and encode it as MP4.

  walk_clip.py [--frames 40] [--hour 10] [--before "shrine test" ...] [--settings scenes/headless.json] [--fps 16]
               -- outdir "x,y,z,yaw,pitch" "x,y,z,yaw,pitch" ...      (the -- is needed: keys may start with a minus)

Plants, water and flakes run on the time of the wind (renderer.windSway.time), advanced by a fixed step per frame.
Run from the root of the repository; outdir must not exist yet.
"""
import argparse, json, os, shutil, subprocess

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("out")
ap.add_argument("keys", nargs="+")
ap.add_argument("--frames", type=int, default=40, help="per section between two keys")
ap.add_argument("--hour", type=float, default=10)
ap.add_argument("--before", nargs="*", default=[])
ap.add_argument("--settings", default="scenes/headless.json")
ap.add_argument("--size", default="960,540")
ap.add_argument("--fps", type=int, default=16)
a = ap.parse_args()

out = os.path.abspath(a.out)
os.makedirs(out)
keys = [[float(x) for x in k.split(",")] for k in a.keys]
cams = []
for p, q in zip(keys, keys[1:]):
    for i in range(a.frames):
        t = i / max(a.frames - 1, 1)
        t = t * t * (3 - 2 * t)
        cams.append([x + (y - x) * t for x, y in zip(p, q)])
cam = lambda c: "cam " + " ".join(f"{x:.3f}" for x in c)
cmd = a.before + [cam(keys[0]), "set renderer.windSway.time 0.01", "set renderer.windSway.timeStep 0", "waitload", "waitframes 10", "waitload",
                  f"set renderer.windSway.timeStep {1 / (3 * a.fps):.5f}"]
for i, c in enumerate(cams):
    cmd += [cam(c), "waitframes 1", f"screenshot {out}/f_{i:03}.bmp"]
scene = {"size": [int(x) for x in a.size.split(",")],
         "shots": [{"name": "end", "pos": keys[0][:3], "look": keys[0][3:], "hour": a.hour, "commands": cmd}]}
json.dump(scene, open(out + "/scene.json", "w"))
with open(out + "/log.txt", "w") as log:
    subprocess.run(["xvfb-run", "-a", "./build/voxelgame", "--settings", a.settings, "--scene", out + "/scene.json", "--out", out],
                   stdout=log, stderr=log, check=True)
if shutil.which("ffmpeg"):
    subprocess.run(["ffmpeg", "-loglevel", "error", "-framerate", str(a.fps), "-i", out + "/f_%03d.bmp", "-c:v", "libx264", "-pix_fmt", "yuv420p",
                    "-crf", "20", out + "/clip.mp4"], check=True)
print(out)
