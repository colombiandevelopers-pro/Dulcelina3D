# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
"""parity_check.py - compara dos capturas PPM (P6) de distintos backends.

Uso:
  python tools/parity_check.py ref.ppm otra.ppm [--diff diff.ppm]
                               [--max-mean 12.0] [--max-bad 8.0] [--bad-th 48]
                               [--mask-top 56] [--mask-bottom 10] [--blur 4]

- Si los tamanos difieren por un factor entero (p. ej. GL 960x600 frente a
  software 320x200), la imagen grande se reduce por promedio de cajas.
- mean: diferencia absoluta media por canal (0..255).
- bad:  % de pixeles cuya diferencia maxima de canal supera --bad-th.
- Sale con codigo 1 si mean > --max-mean o bad > --max-bad.
- --diff escribe una imagen de diferencias amplificada (x4) para revisar.
Solo usa la biblioteca estandar.
"""
import argparse
import sys


def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    # Cabecera: P6 <ws> W <ws> H <ws> MAX <1 ws> datos; admite comentarios.
    tokens = []
    i = 0
    n = len(data)
    while len(tokens) < 4:
        while i < n and data[i:i + 1].isspace():
            i += 1
        if data[i:i + 1] == b'#':
            while i < n and data[i:i + 1] not in (b'\n', b'\r'):
                i += 1
            continue
        j = i
        while j < n and not data[j:j + 1].isspace():
            j += 1
        tokens.append(data[i:j])
        i = j
    if tokens[0] != b'P6':
        raise ValueError('%s: no es PPM P6' % path)
    w, h, mx = int(tokens[1]), int(tokens[2]), int(tokens[3])
    if mx != 255:
        raise ValueError('%s: solo se admite maxval 255' % path)
    i += 1
    pix = data[i:i + w * h * 3]
    if len(pix) != w * h * 3:
        raise ValueError('%s: datos truncados' % path)
    return w, h, pix


def downsample(w, h, pix, f):
    """Promedio de cajas f x f. Devuelve (w/f, h/f, bytearray)."""
    ow, oh = w // f, h // f
    out = bytearray(ow * oh * 3)
    area = f * f
    row = w * 3
    for oy in range(oh):
        base_y = oy * f
        for ox in range(ow):
            r = g = b = 0
            for dy in range(f):
                p = (base_y + dy) * row + ox * f * 3
                for _ in range(f):
                    r += pix[p]
                    g += pix[p + 1]
                    b += pix[p + 2]
                    p += 3
            o = (oy * ow + ox) * 3
            out[o] = r // area
            out[o + 1] = g // area
            out[o + 2] = b // area
    return ow, oh, out


def match_size(a, b):
    (aw, ah, ap), (bw, bh, bp) = a, b
    if (aw, ah) == (bw, bh):
        return a, b
    if aw > bw:
        big, small, swap = a, b, False
    else:
        big, small, swap = b, a, True
    f = big[0] // small[0]
    if f < 1 or big[0] != small[0] * f or big[1] != small[1] * f:
        raise ValueError('tamanos incompatibles: %dx%d vs %dx%d'
                         % (aw, ah, bw, bh))
    big = downsample(big[0], big[1], big[2], f)
    return (big, small) if swap else (small, big)


def crop_rows(img, top, bottom, mult):
    """Quita filas de HUD arriba/abajo y deja una altura multiplo de mult."""
    w, h, pix = img
    h2 = h - top - bottom
    h2 -= h2 % mult
    if h2 <= 0:
        raise ValueError('mascara de HUD mayor que la imagen')
    return w, h2, pix[top * w * 3:(top + h2) * w * 3]


def compare(a, b, bad_th):
    w, h, ap = a
    bp = b[2]
    total = 0
    bad = 0
    diff = bytearray(w * h * 3)
    for i in range(0, w * h * 3, 3):
        dr = abs(ap[i] - bp[i])
        dg = abs(ap[i + 1] - bp[i + 1])
        db = abs(ap[i + 2] - bp[i + 2])
        total += dr + dg + db
        m = max(dr, dg, db)
        if m > bad_th:
            bad += 1
        diff[i] = min(255, dr * 4)
        diff[i + 1] = min(255, dg * 4)
        diff[i + 2] = min(255, db * 4)
    npx = w * h
    return total / (npx * 3.0), 100.0 * bad / npx, diff


def main(argv):
    ap = argparse.ArgumentParser(description='Paridad entre backends (PPM).')
    ap.add_argument('ref')
    ap.add_argument('other')
    ap.add_argument('--diff', default='')
    ap.add_argument('--max-mean', type=float, default=12.0)
    ap.add_argument('--max-bad', type=float, default=8.0)
    ap.add_argument('--bad-th', type=int, default=48)
    ap.add_argument('--tag', default='')
    # El HUD cambia entre backends (nombre, TRI, FPS): se excluye.
    ap.add_argument('--mask-top', type=int, default=0)
    ap.add_argument('--mask-bottom', type=int, default=0)
    # Reduccion extra comun (cajas NxN) para anular el tramado de 8 bpp.
    ap.add_argument('--blur', type=int, default=1)
    args = ap.parse_args(argv)

    try:
        a, b = match_size(read_ppm(args.ref), read_ppm(args.other))
        f = max(1, args.blur)
        a = crop_rows(a, args.mask_top, args.mask_bottom, f)
        b = crop_rows(b, args.mask_top, args.mask_bottom, f)
        if f > 1:
            if a[0] % f:
                raise ValueError('ancho %d no divisible por --blur %d'
                                 % (a[0], f))
            a = downsample(a[0], a[1], a[2], f)
            b = downsample(b[0], b[1], b[2], f)
    except (OSError, ValueError) as e:
        print('parity,%s,ERROR,%s' % (args.tag, e))
        return 2
    mean, bad, diff = compare(a, b, args.bad_th)
    ok = mean <= args.max_mean and bad <= args.max_bad
    print('parity,%s,size=%dx%d,mean=%.2f,bad=%.2f%%,max_mean=%.2f,'
          'max_bad=%.2f%%,%s' % (args.tag, a[0], a[1], mean, bad,
                                 args.max_mean, args.max_bad,
                                 'OK' if ok else 'FAIL'))
    if args.diff:
        with open(args.diff, 'wb') as f:
            f.write(b'P6\n%d %d\n255\n' % (a[0], a[1]))
            f.write(diff)
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
