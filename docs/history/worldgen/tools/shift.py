import os, re, subprocess, glob
pat = re.compile(r'("pos"\s*:\s*\[\s*)(-?[\d.]+)(\s*,\s*)(-?[\d.]+)(\s*,\s*)(-?[\d.]+)(\s*\])')
files = [f for f in glob.glob('scenes/*.json')]
pts = []
for f in files:
    for m in pat.finditer(open(f).read()): pts.append((float(m.group(2)), float(m.group(6))))
pts = sorted(set(pts))
inp = ''.join(f's {x} {z}\n' for x, z in pts)
def ground(tool, cwd):
    out = subprocess.run([tool], input=inp, capture_output=True, text=True, cwd=cwd).stdout
    rows = [l.split() for l in out.splitlines() if l.startswith('s ')]
    assert len(rows) == len(pts)
    return {p: max(float(r[3]), float(r[4])) for p, r in zip(pts, rows)}  # by order: query prints rounded positions
T = os.environ.get('TOOLS', '/tmp/tools') + '/'
old = ground(T + 'query_old', '/home/user/voxel-main'); new = ground(T + 'query', '/home/user/Voxel')
n = 0
for f in files:
    s = open(f).read()
    def rep(m):
        global n
        x, y, z = float(m.group(2)), float(m.group(4)), float(m.group(6))
        d = new[(x, z)] - old[(x, z)]
        if abs(d) < 0.05: return m.group(0)
        n += 1
        print(f'{f}: {x},{z} ground {old[(x,z)]:.1f} -> {new[(x,z)]:.1f}')
        return m.group(1) + m.group(2) + m.group(3) + f'{y + d:.1f}' + m.group(5) + m.group(6) + m.group(7)
    s2 = pat.sub(rep, s)
    if s2 != s and not os.environ.get('DRY'): open(f, 'w').write(s2)
print('shifted', n)
