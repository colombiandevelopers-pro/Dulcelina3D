# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
"""ppm_strip_png.py - une varias capturas PPM en una tira PNG horizontal.

Uso: python tools/ppm_strip_png.py salida.png a.ppm b.ppm [c.ppm ...]
Las imagenes de tamano multiplo entero se reducen al tamano de la menor
(misma reduccion que tools/parity_check.py). Solo biblioteca estandar.
"""
import struct
import sys
import zlib

sys.path.insert(0, __import__('os').path.dirname(__file__))
from parity_check import read_ppm, downsample  # noqa: E402


def write_png(path, w, h, rgb):
    raw = bytearray()
    row = w * 3
    for y in range(h):
        raw.append(0)
        raw += rgb[y * row:(y + 1) * row]

    def chunk(tag, data):
        c = struct.pack('>I', len(data)) + tag + data
        return c + struct.pack('>I', zlib.crc32(tag + data) & 0xFFFFFFFF)

    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n')
        f.write(chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)))
        f.write(chunk(b'IDAT', zlib.compress(bytes(raw), 9)))
        f.write(chunk(b'IEND', b''))


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    imgs = [read_ppm(p) for p in argv[1:]]
    w = min(i[0] for i in imgs)
    h = min(i[1] for i in imgs)
    norm = []
    for iw, ih, pix in imgs:
        if iw != w:
            iw, ih, pix = downsample(iw, ih, pix, iw // w)
        norm.append(pix)
    sep = 4
    tw = w * len(norm) + sep * (len(norm) - 1)
    out = bytearray(tw * h * 3)
    for k, pix in enumerate(norm):
        x0 = k * (w + sep)
        for y in range(h):
            d = (y * tw + x0) * 3
            out[d:d + w * 3] = pix[y * w * 3:(y + 1) * w * 3]
    write_png(argv[0], tw, h, out)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
