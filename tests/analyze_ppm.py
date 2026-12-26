# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
import sys, collections

def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    # P6\nW H\n255\n
    parts = data.split(b'\n', 3)
    w, h = map(int, parts[1].split())
    pix = parts[3]
    return w, h, pix

def build_map():
    w, h, pix = read_ppm('build/pal.ppm')
    m = {}
    for i in range(256):
        bx = (i & 15) * 20
        by = (i >> 4) * 12
        off = (by * w + bx + 5) * 3
        rgb = pix[off:off+3]
        if rgb not in m:
            m[rgb] = i
    return m

pmap = build_map()

for path in sys.argv[1:]:
    w, h, pix = read_ppm(path)
    cnt = collections.Counter()
    for i in range(0, w*h):
        rgb = pix[i*3:i*3+3]
        cnt[pmap.get(rgb, -1)] += 1
    print(path, 'top indices:')
    for idx, n in cnt.most_common(12):
        rgb = None
        for k, v in pmap.items():
            if v == idx:
                rgb = k
                break
        print('  idx %3d  n=%6d  rgb=%s' % (idx, n, tuple(rgb) if rgb else None))

    # coarse map 40x25 most common index per block
    bw, bh = w//40, h//25
    print('  coarse index map:')
    for by in range(25):
        row = []
        for bx in range(40):
            c = collections.Counter()
            for y in range(by*bh, (by+1)*bh):
                for x in range(bx*bw, (bx+1)*bw):
                    o = (y*w+x)*3
                    c[pmap.get(pix[o:o+3], -1)] += 1
            row.append('%3d' % c.most_common(1)[0][0])
        print('   ' + ' '.join(row))
