# Erzeugt windows/voxel.ico (Desktop-Icon fuer rebuild.bat). Aufruf: python windows/make_icon.py windows/voxel.ico
# Braucht Pillow (pip install pillow). Legt daneben eine Vorschau voxel_preview.png ab.
import math, random, sys
from PIL import Image, ImageDraw

def render(size, n):
    ss = 4; S = size * ss
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    hmax = int(round(n * 0.8))                      # tallest column in voxels
    u = S / (2 * math.cos(math.radians(30)) * n)     # voxel edge so the chunk fills the width
    u = min(u, S * 0.96 / (n + hmax))                # ...and the height (n*u from the top diamond + hmax*u)
    a = math.cos(math.radians(30)) * u; b = 0.5 * u
    total_h = n * u + hmax * u
    ox = S / 2; oy = (S - total_h) / 2 + hmax * u
    def P(x, y, z): return (ox + (x - y) * a, oy + (x + y) * b - z * u)
    rnd = random.Random(11)
    water = max(1, int(n * 0.4))
    H = {}
    for i in range(n):
        for j in range(n):
            # hill in the back corner, sloping down to a lake in the front
            t = 1 - math.hypot(i / (n - 1) - 0.1, j / (n - 1) - 0.1) / 0.95
            H[i, j] = max(water - 1, min(hmax, int(round(water - 1 + t * (hmax - water + 2) + rnd.uniform(-0.4, 0.4)))))
    grass = [(104, 168, 76), (92, 154, 70), (118, 180, 84), (84, 140, 64)]
    sand = [(214, 196, 140), (200, 182, 128)]
    stone = [(118, 124, 140), (104, 110, 128), (132, 138, 152)]
    crystal = [(186, 120, 255), (150, 96, 240)]
    waterc = (70, 140, 210)
    def sh(c, f): return tuple(min(255, int(v * f)) for v in c) + (255,)
    lw = max(1, int(u * 0.06))
    edge = (20, 22, 30, 70)
    def cube(x, y, z, top, side):
        tops = [P(x, y, z+1), P(x+1, y, z+1), P(x+1, y+1, z+1), P(x, y+1, z+1)]
        left = [P(x, y+1, z+1), P(x+1, y+1, z+1), P(x+1, y+1, z), P(x, y+1, z)]
        right = [P(x+1, y, z+1), P(x+1, y+1, z+1), P(x+1, y+1, z), P(x+1, y, z)]
        d.polygon(tops, fill=sh(top, 1.0), outline=edge, width=lw)
        d.polygon(left, fill=sh(side, 0.80), outline=edge, width=lw)
        d.polygon(right, fill=sh(side, 0.62), outline=edge, width=lw)
    for s in range(2 * n - 1):                      # painter's order: back to front, bottom to top
        for i in range(n):
            j = s - i
            if not 0 <= j < n: continue
            h = H[i, j]
            for z in range(max(h, water)):
                if z >= h:                           # water above the lake floor
                    cube(i, j, z, waterc, waterc); continue
                surface = z == h - 1
                if surface and h <= water:  top = rnd.choice(sand)
                elif surface:               top = rnd.choice(grass)
                else:                       top = rnd.choice(stone)
                side = top
                if not surface and (i == n - 1 or j == n - 1) and rnd.random() < 0.18:
                    side = rnd.choice(crystal)
                elif not surface:
                    side = rnd.choice(stone)
                cube(i, j, z, top, side)
    hull = [P(0, 0, H[0, 0]), P(n, 0, H[n-1, 0]), P(n, 0, 0), P(n, n, 0), P(0, n, 0), P(0, n, H[0, n-1])]
    d.line([P(n, 0, 0), P(n, n, 0), P(0, n, 0)], fill=(20, 22, 30, 255), width=max(ss, int(S * 0.015)), joint="curve")
    return img.resize((size, size), Image.LANCZOS)

out = sys.argv[1]
sizes = [16, 24, 32, 48, 64, 128, 256]
imgs = [render(s, 3 if s <= 16 else 4 if s <= 32 else 6 if s <= 64 else 10) for s in sizes]
imgs[-1].save(out, format="ICO", sizes=[(s, s) for s in sizes], append_images=imgs[:-1])
sheet = Image.new("RGBA", (sum(sizes) + 10 * len(sizes), 266), (60, 70, 90, 255)); x = 5
for s, im in zip(sizes, imgs): sheet.alpha_composite(im, (x, 5)); x += s + 10
sheet.save(out.replace(".ico", "_preview.png"))
