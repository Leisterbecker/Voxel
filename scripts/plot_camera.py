#!/usr/bin/env python3
"""Plots the first-person camera log (voxelgame --camera-log cam.csv) as an image, without extra packages.

    python3 scripts/plot_camera.py cam.csv kurven.ppm [--from t0] [--to t1]

One row per curve over time: eye height relative to the standing eye height (cm), roll (degrees), field of view
(degrees), landing dip (cm), crouch (0..1), stride (0..1+). Writes a binary PPM (open it or convert with ImageMagick).
"""
import csv
import sys

CURVES = [  # column, label, scale, color
    ("eyeDy", "Augenhoehe (cm)", 100.0, (220, 60, 40)),
    ("roll", "Neigung (Grad)", 1.0, (40, 110, 220)),
    ("fov", "Sichtfeld (Grad)", 1.0, (40, 160, 60)),
    ("land", "Landestoss (cm)", 100.0, (200, 120, 0)),
    ("crouch", "Ducken", 1.0, (130, 60, 180)),
    ("stride", "Schritt", 1.0, (90, 90, 90)),
]


def main():
    args = sys.argv[1:]
    if len(args) < 2:
        print(__doc__)
        return 1
    t0, t1 = -1e9, 1e9
    if "--from" in args:
        t0 = float(args[args.index("--from") + 1])
    if "--to" in args:
        t1 = float(args[args.index("--to") + 1])
    rows = [r for r in csv.DictReader(open(args[0])) if t0 <= float(r["t"]) <= t1]
    if not rows:
        print("keine Zeilen")
        return 1
    W, H, pad = 1200, 110, 8
    img = [[(255, 255, 255)] * W for _ in range(H * len(CURVES))]
    ts = [float(r["t"]) for r in rows]
    for k, (col, label, scale, color) in enumerate(CURVES):
        vals = [float(r[col]) * scale for r in rows]
        lo, hi = min(vals), max(vals)
        if hi - lo < 1e-6:
            lo, hi = lo - 1, hi + 1
        y0 = k * H
        for x in range(W):
            img[y0][x] = (200, 200, 200)
        def px(t, v):
            x = int((t - ts[0]) / max(ts[-1] - ts[0], 1e-6) * (W - 1))
            y = y0 + pad + int((hi - v) / (hi - lo) * (H - 2 * pad - 1))
            return x, y
        prev = None
        for t, v in zip(ts, vals):
            p = px(t, v)
            if prev:
                steps = max(abs(p[0] - prev[0]), abs(p[1] - prev[1]), 1)
                for i in range(steps + 1):
                    x = prev[0] + (p[0] - prev[0]) * i // steps
                    y = prev[1] + (p[1] - prev[1]) * i // steps
                    img[y][x] = color
            prev = p
        print(f"{label:<18} min {lo:8.3f}  max {hi:8.3f}")
    with open(args[1], "wb") as f:
        f.write(f"P6 {W} {H * len(CURVES)} 255\n".encode())
        for row in img:
            f.write(bytes(c for p in row for c in p))
    print(f"{len(rows)} Zeilen, {ts[0]:.2f} .. {ts[-1]:.2f} s -> {args[1]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
