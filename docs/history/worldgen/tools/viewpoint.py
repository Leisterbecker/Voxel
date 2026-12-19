# viewpoint.py x z [r]: flat, open, fairly high spot 35-100 % of r from (x, z), camera looking at (x, z)
import os, subprocess, sys, math
x0, z0 = float(sys.argv[1]), float(sys.argv[2]); R = float(sys.argv[3]) if len(sys.argv) > 3 else 900
cand = []
for i in range(-8, 9):
    for j in range(-8, 9):
        x, z = x0 + i * R / 8, z0 + j * R / 8
        d = math.hypot(x - x0, z - z0)
        if R * 0.35 <= d <= R: cand.append((x, z))
pts = []
for x, z in cand:
    pts += [(x, z), (x + 30, z), (x - 30, z), (x, z + 30), (x, z - 30)]
inp = ''.join(f's {x} {z}\n' for x, z in pts)
out = [l.split() for l in subprocess.run([os.environ.get('TOOLS', '/tmp/tools') + '/query'], input=inp, capture_output=True, text=True, cwd='/home/user/Voxel').stdout.splitlines() if l.startswith('s ')]
rows = []
for k in range(0, len(out), 5):
    g = out[k:k + 5]
    h = [float(r[3]) for r in g]; w = float(g[0][4]); b = g[0][5]
    if b in ('mountains', 'snow', 'mesa_peaks') or w > h[0] or any(r[5] in ('mountains', 'snow') for r in g): continue
    slope = max(abs(v - h[0]) for v in h[1:]) / 30
    if slope > 0.2: continue
    rows.append((h[0], float(g[0][1]), float(g[0][2]), b))
rows.sort()
h, x, z, b = rows[int(len(rows) * 0.8)]
yaw = math.degrees(math.atan2(x0 - x, -(z0 - z)))
print(f'{x:.0f} {h + 28:.1f} {z:.0f} {yaw:.0f} {b}')
