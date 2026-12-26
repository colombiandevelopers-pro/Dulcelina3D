#!/usr/bin/env python3
# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
"""Convierte un PPM P6 a PNG sin dependencias externas (zlib + struct)."""
import struct
import sys
import zlib


def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    if not data.startswith(b'P6'):
        raise SystemExit('no es PPM P6')
    pos = 2
    vals = []
    while len(vals) < 3:
        while pos < len(data) and data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b'#':
            while pos < len(data) and data[pos:pos + 1] not in (b'\n', b'\r'):
                pos += 1
            continue
        start = pos
        while pos < len(data) and not data[pos:pos + 1].isspace():
            pos += 1
        vals.append(int(data[start:pos]))
    pos += 1
    w, h, maxv = vals
    if maxv != 255:
        raise SystemExit('maxval no soportado')
    pix = data[pos:pos + w * h * 3]
    if len(pix) != w * h * 3:
        raise SystemExit('datos incompletos')
    return w, h, pix


def write_png(path, w, h, pix):
    raw = bytearray()
    stride = w * 3
    for y in range(h):
        raw.append(0)
        raw.extend(pix[y * stride:(y + 1) * stride])

    def chunk(tag, payload):
        return (struct.pack('>I', len(payload)) + tag + payload +
                struct.pack('>I', zlib.crc32(tag + payload) & 0xffffffff))

    png = b'\x89PNG\r\n\x1a\n'
    png += chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
    png += chunk(b'IDAT', zlib.compress(bytes(raw), 9))
    png += chunk(b'IEND', b'')
    with open(path, 'wb') as f:
        f.write(png)


def main():
    src, dst = sys.argv[1], sys.argv[2]
    w, h, pix = read_ppm(src)
    write_png(dst, w, h, pix)


if __name__ == '__main__':
    main()
