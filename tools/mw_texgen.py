#!/usr/bin/env python3
# Dulcelina 3d engine (c) copyright 2026 Colombian Developers
# Licensed under the GNU General Public License, version 2 (GPL-2.0).
# See LICENSE for details.
"""
mw_texgen.py - convierte texturas de modelos (PCX/JPG/PNG/BMP) al formato
binario MWTX que usa MOTOR3D en escritorio.

Formato MWTX (little-endian, 16 bytes de cabecera):
  0  : "MWTX"
  4  : u16 version (1)
  6  : u16 flags (bit 0 = masked)
  8  : u16 width
  10 : u16 height
  12 : u32 data_size (width * height)
  16 : u8  pixels[data_size]  (indices de la paleta fija de MOTOR3D)

La imagen se reduce (box filter) y se cuantiza a la paleta del motor, de modo
que el backend software (8bpp) y el backend OpenGL muestran lo mismo.

Uso:
  python tools/mw_texgen.py imagen.jpg -o textura.mwtex --size 128
  python tools/mw_texgen.py imagen.pcx -o textura.mwtex --size 128 --preview out.ppm
  python tools/mw_texgen.py --batch assets/models/model_textures.json
"""
import argparse
import json
import os
import struct
import subprocess
import sys
import tempfile

PAL_HUES = 14
PAL_SHADES = 16
HUE_DEG = [28, 98, 135, 220, 190, 48, 210, 0, 0, 25, 275, 320, 170, 45]
HUE_SAT = [165, 150, 160, 165, 140, 170, 55, 0, 190, 195, 150, 160, 140, 40]


def _hsv_to_rgb(h, s, v):
    if s <= 0:
        return (v, v, v)
    h %= 360
    c = (v * s) // 255
    sector = h // 60
    m2 = abs((h % 120) - 60)
    x = (c * (60 - m2)) // 60
    if sector == 0:
        r, g, b = c, x, 0
    elif sector == 1:
        r, g, b = x, c, 0
    elif sector == 2:
        r, g, b = 0, c, x
    elif sector == 3:
        r, g, b = 0, x, c
    elif sector == 4:
        r, g, b = x, 0, c
    else:
        r, g, b = c, 0, x
    m = v - c
    return (max(0, min(255, r + m)), max(0, min(255, g + m)),
            max(0, min(255, b + m)))


def build_palette():
    pal = [(0, 0, 0)] * 256
    for i in range(15):
        v = 8 + i * 16
        pal[1 + i] = (v, v, v)
    for i in range(16):
        pal[16 + i] = (188 - (i * 160) // 15,
                       214 - (i * 158) // 15,
                       236 - (i * 112) // 15)
    for h in range(PAL_HUES):
        for s in range(PAL_SHADES):
            v = 22 + s * 15
            pal[32 + h * PAL_SHADES + s] = _hsv_to_rgb(HUE_DEG[h],
                                                       HUE_SAT[h], v)
    return pal


PALETTE = build_palette()


def nearest_index(r, g, b, cache):
    key = (r >> 3, g >> 3, b >> 3)
    idx = cache.get(key)
    if idx is not None:
        return idx
    best = 0
    best_d = 1 << 30
    for i, (pr, pg, pb) in enumerate(PALETTE):
        dr = r - pr
        dg = g - pg
        db = b - pb
        # Peso perceptual sencillo (verde pesa mas).
        d = dr * dr * 3 + dg * dg * 6 + db * db * 2
        if d < best_d:
            best_d = d
            best = i
            if d == 0:
                break
    cache[key] = best
    return best


# ---------------------------------------------------------------------------
# Decodificadores
# ---------------------------------------------------------------------------
def load_pcx(path):
    data = open(path, "rb").read()
    if len(data) < 128 or data[0] != 0x0A:
        raise ValueError("PCX invalido")
    version = data[1]
    encoding = data[2]
    bpp = data[3]
    xmin, ymin, xmax, ymax = struct.unpack_from("<4H", data, 4)
    nplanes = data[65]
    bytes_per_line = struct.unpack_from("<H", data, 66)[0]
    w = xmax - xmin + 1
    h = ymax - ymin + 1
    if bpp != 8:
        raise ValueError("solo PCX de 8 bpp (bpp=%d)" % bpp)
    pos = 128
    raw = bytearray()
    need = bytes_per_line * nplanes * h
    while len(raw) < need and pos < len(data):
        byte = data[pos]
        pos += 1
        if encoding == 1 and (byte & 0xC0) == 0xC0:
            count = byte & 0x3F
            if pos >= len(data):
                break
            value = data[pos]
            pos += 1
            raw.extend(bytes([value]) * count)
        else:
            raw.append(byte)
    del raw[need:]

    if nplanes == 1:
        pixels = []
        for y in range(h):
            row = raw[y * bytes_per_line:y * bytes_per_line + w]
            pixels.append(bytes(row))
        pal = None
        # La paleta VGA esta en los ultimos 769 bytes (marcador 0x0C).
        if len(data) >= 769 and data[-769] == 0x0C:
            pal = []
            base = len(data) - 768
            for i in range(256):
                r, g, b = data[base + i * 3:base + i * 3 + 3]
                pal.append((r, g, b))
        elif len(data) >= 768:
            # Variante sin marcador: 768 bytes de paleta al final.
            pal = []
            base = len(data) - 768
            for i in range(256):
                r, g, b = data[base + i * 3:base + i * 3 + 3]
                pal.append((r, g, b))
        return w, h, pixels, pal
    if nplanes == 3:
        pixels = []
        for y in range(h):
            base = y * bytes_per_line * 3
            row = []
            for x in range(w):
                r = raw[base + x]
                g = raw[base + bytes_per_line + x]
                b = raw[base + bytes_per_line * 2 + x]
                row.append((r, g, b))
            pixels.append(row)
        return w, h, pixels, None
    raise ValueError("PCX con %d planos no soportado" % nplanes)


def load_bmp(path):
    data = open(path, "rb").read()
    if data[:2] != b"BM" or len(data) < 54:
        raise ValueError("BMP invalido")
    ofs = struct.unpack_from("<I", data, 10)[0]
    hdr_size = struct.unpack_from("<I", data, 14)[0]
    w = struct.unpack_from("<i", data, 18)[0]
    h = struct.unpack_from("<i", data, 22)[0]
    bpp = struct.unpack_from("<H", data, 28)[0]
    compression = struct.unpack_from("<I", data, 30)[0]
    if compression not in (0, 3):
        raise ValueError("BMP comprimido no soportado")
    top_down = h < 0
    h = abs(h)
    rows = []
    stride = ((w * bpp + 31) // 32) * 4
    for y in range(h):
        src_y = y if top_down else (h - 1 - y)
        base = ofs + src_y * stride
        row = []
        for x in range(w):
            if bpp == 24:
                b, g, r = data[base + x * 3:base + x * 3 + 3]
                row.append((r, g, b))
            elif bpp == 32:
                b, g, r = data[base + x * 4:base + x * 4 + 3]
                row.append((r, g, b))
            else:
                raise ValueError("BMP de %d bpp no soportado" % bpp)
        rows.append(row)
    return w, h, rows, None


def load_with_system_drawing(path, width, height):
    """JPG/PNG/etc via System.Drawing (Windows), salida BMP temporal."""
    tmp = os.path.join(tempfile.gettempdir(), "mwtex_%d.bmp" %
                       (os.getpid() & 0xFFFF))
    ps = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                      "img_to_bmp.ps1")
    cmd = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
           "-File", ps, "-Source", os.path.abspath(path),
           "-Output", tmp, "-Width", str(width), "-Height", str(height)]
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)
    try:
        return load_bmp(tmp)
    finally:
        try:
            os.remove(tmp)
        except OSError:
            pass


def load_image(path, width, height):
    ext = os.path.splitext(path)[1].lower()
    if ext == ".pcx":
        w, h, pixels, pal = load_pcx(path)
    elif ext == ".bmp":
        w, h, pixels, pal = load_bmp(path)
    else:
        w, h, pixels, pal = load_with_system_drawing(path, width, height)
        return w, h, pixels
    # Redimensionar por box filter.
    out = []
    for y in range(height):
        y0 = y * h // height
        y1 = max(y0 + 1, (y + 1) * h // height)
        row = []
        for x in range(width):
            x0 = x * w // width
            x1 = max(x0 + 1, (x + 1) * w // width)
            sr = sg = sb = 0
            n = 0
            for yy in range(y0, y1):
                srcrow = pixels[yy]
                for xx in range(x0, x1):
                    p = srcrow[xx]
                    if pal is not None:
                        r, g, b = pal[p]
                    else:
                        r, g, b = p
                    sr += r
                    sg += g
                    sb += b
                    n += 1
            if n:
                row.append((sr // n, sg // n, sb // n))
            else:
                row.append((0, 0, 0))
        out.append(row)
    return width, height, out


# ---------------------------------------------------------------------------
# Cuantizacion y salida
# ---------------------------------------------------------------------------
def quantize(pixels):
    cache = {}
    index = []
    mask = False
    for row in pixels:
        qrow = bytearray()
        for r, g, b in row:
            idx = nearest_index(r, g, b, cache)
            qrow.append(idx)
            if idx != 0 and r + g + b < 8:
                mask = True
        index.append(qrow)
    # Si hay pixeles negros, se considera color-key (solo si son el fondo).
    # Las texturas de modelos no suelen necesitar mascara; se deja a 0.
    return index, False


def write_mwtex(path, index, masked):
    h = len(index)
    w = len(index[0]) if h else 0
    flat = b"".join(bytes(row) for row in index)
    header = b"MWTX" + struct.pack("<HHHHI", 1, 1 if masked else 0,
                                   w, h, len(flat))
    with open(path, "wb") as fh:
        fh.write(header)
        fh.write(flat)
    return w, h


def write_ppm(path, index):
    h = len(index)
    w = len(index[0]) if h else 0
    with open(path, "wb") as fh:
        fh.write(b"P6\n%d %d\n255\n" % (w, h))
        buf = bytearray()
        for row in index:
            for idx in row:
                buf.extend(PALETTE[idx])
        fh.write(buf)


def convert(input_path, output_path, size, preview=None):
    w, h, pixels = load_image(input_path, size, size)
    index, masked = quantize(pixels)
    ow, oh = write_mwtex(output_path, index, masked)
    if preview:
        write_ppm(preview, index)
    return ow, oh


def main(argv=None):
    p = argparse.ArgumentParser(description="Convierte texturas a MWTX")
    p.add_argument("input", nargs="?", help="imagen PCX/JPG/PNG/BMP")
    p.add_argument("-o", "--output", help="salida .mwtex")
    p.add_argument("--size", type=int, default=128,
                   help="tamano de salida (potencia de 2, def. 128)")
    p.add_argument("--preview", help="escribe un PPM de previsualizacion")
    p.add_argument("--batch", help="JSON [{input, output, size, preview}]")
    args = p.parse_args(argv)

    if args.batch:
        with open(args.batch, "r", encoding="utf-8") as fh:
            items = json.load(fh)
        for item in items:
            size = int(item.get("size", 128))
            out = item["output"]
            os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
            w, h = convert(item["input"], out, size, item.get("preview"))
            print("%s -> %s (%dx%d, %d colores)" %
                  (item["input"], out, w, h, len(PALETTE)))
        return 0

    if not args.input or not args.output:
        p.error("indica entrada y -o salida, o usa --batch")
    if args.size < 8 or args.size > 256 or (args.size & (args.size - 1)) != 0:
        p.error("--size debe ser potencia de 2 entre 8 y 256")
    os.makedirs(os.path.dirname(args.output) or ".", exist_ok=True)
    w, h = convert(args.input, args.output, args.size, args.preview)
    print("%s -> %s (%dx%d)" % (args.input, args.output, w, h))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        sys.stderr.write("mw_texgen: %s\n" % exc)
        sys.exit(1)
